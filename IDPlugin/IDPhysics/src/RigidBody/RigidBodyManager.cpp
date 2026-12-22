#include "BodyStorage.hpp"

#include <algorithm>
#include <atomic>
#include <stdexcept>

namespace ID::Physics::RigidBody
{
    namespace Detail
    {
        // 每个管理器批量领取代号。仅分块时触碰共享原子；不回绕，不复用旧世界的身份。
        static bool acquire_generation(BodyStorage& storage) noexcept
        {
            if (storage.generation < storage.generation_end) return true;
            constexpr std::uint64_t block = 1024;
            constexpr std::uint64_t limit = (std::uint64_t{1} << (64 - kIndexBits)) - 1;
            static std::atomic<std::uint64_t> next{0};
            const auto begin = next.fetch_add(block, std::memory_order_relaxed);
            if (begin >= limit) return false;
            storage.generation = begin;
            storage.generation_end = (std::min)(begin + block, limit);
            return true;
        }

        bool valid(const Collider& collider) noexcept
        {
            switch (collider.shape())
            {
            case CollisionShape::Sphere:
            {
                const auto& s = *collider.get_if<CollisionShape::Sphere>();
                return finite(s.center) && s.radius > 0 && std::isfinite(s.radius);
            }
            case CollisionShape::Box:
            {
                const auto& b = *collider.get_if<CollisionShape::Box>();
                const auto& h = b.half_extent;
                return finite(b.center) && finite(h) && h.x() >= 0 && h.y() >= 0 && h.z() >= 0
                    && std::abs(b.orientation.length_squared() - 1.0f) < 1e-4f;
            }
            case CollisionShape::Capsule:
            {
                const auto& c = *collider.get_if<CollisionShape::Capsule>();
                return finite(c.axis.start) && finite(c.axis.end) && c.radius > 0 && std::isfinite(c.radius);
            }
            case CollisionShape::ConvexHull:
                return collider.get_if<CollisionShape::ConvexHull>()->vertices.size() >= 4;
            case CollisionShape::TriangleMesh:
            {
                const auto& m = *collider.get_if<CollisionShape::TriangleMesh>();
                return m.vertices.size() >= 3 && !m.indices.empty() && m.indices.size() % 3 == 0;
            }
            case CollisionShape::Heightfield:
            {
                const auto& h = *collider.get_if<CollisionShape::Heightfield>();
                return finite(h.origin) && h.rows >= 2 && h.columns >= 2
                    && h.spacing_x > 0 && h.spacing_z > 0 && std::isfinite(h.spacing_x) && std::isfinite(h.spacing_z)
                    && h.heights.size() == std::uint64_t{h.rows} * h.columns;
            }
            default: return false;
            }
        }

        bool valid(const CollisionProperties& c) noexcept
        {
            return c.friction >= 0 && std::isfinite(c.friction) && c.restitution >= 0 && c.restitution <= 1;
        }

        bool valid(const MotionSettings& m) noexcept
        {
            return std::isfinite(m.gravity_scale) && m.linear_damping >= 0 && std::isfinite(m.linear_damping)
                && m.angular_damping >= 0 && std::isfinite(m.angular_damping);
        }

        bool invert(const MassProperties& m, InverseMass& out) noexcept
        {
            const auto& i = m.inertia;
            if (!(m.mass > 0 && i.x() > 0 && i.y() > 0 && i.z() > 0) || !std::isfinite(m.mass) || !finite(i))
                return false;
            out = {1.0f / m.mass, Vec3{1.0f / i.x(), 1.0f / i.y(), 1.0f / i.z()}};
            return std::isfinite(out.mass) && finite(out.inertia);
        }

        void BodyStorage::swap_rows(Pool& p, std::uint32_t a, std::uint32_t b) noexcept
        {
            if (a == b) return;
            p.each_column([=](auto& column) { std::swap(column[a], column[b]); });
            slots[slot_of(p.handles[a])].index = a;
            slots[slot_of(p.handles[b])].index = b;
        }

        void BodyStorage::remove_row(Slot& slot) noexcept
        {
            auto& p = pool(slot.type);
            // 先把待删除行移出活跃前缀，再用整个池的尾行补洞。
            if (slot.index < p.active)
            {
                --p.active;
                if (p.active + 1 != p.handles.size())
                    swap_rows(p, slot.index, p.active);
            }
            const auto hole = slot.index;
            if (hole + 1 != p.handles.size())
            {
                p.each_column([hole](auto& column) { column[hole] = column.back(); });
                slots[slot_of(p.handles[hole])].index = hole;
            }
            p.each_column([](auto& column) { column.pop_back(); });
        }

        void BodyStorage::sleep(std::uint32_t index) noexcept
        {
            auto& p = dynamics();
            if (index >= p.active) return;
            p.velocities[index] = {};
            p.forces[index] = {};
            p.quiet_time[index] = 0;
            swap_rows(p, index, --p.active);
        }
    } // namespace Detail

    RigidBodyManager::RigidBodyManager() : m_storage(std::make_unique<Detail::BodyStorage>()) {}
    RigidBodyManager::~RigidBodyManager() = default;

    void RigidBodyManager::reserve(std::size_t statics, std::size_t kinematics, std::size_t dynamics)
    {
        if (statics > Detail::kCapacity || kinematics > Detail::kCapacity || dynamics > Detail::kCapacity
            || statics + kinematics + dynamics > Detail::kCapacity)
            throw std::length_error("RigidBodyManager: slot capacity exceeded");
        m_storage->slots.reserve(statics + kinematics + dynamics);
        m_storage->pool(RigidBodyType::Static).reserve(statics);
        m_storage->pool(RigidBodyType::Kinematic).reserve(kinematics);
        m_storage->dynamics().reserve(dynamics);
    }

    template <RigidBodyType Type>
    RigidBodyHandle RigidBodyManager::insert(const RigidBodyDesc<Type>& desc, RigidBodyHandle replacing)
    {
        auto& store = *m_storage;
        auto* old = replacing.is_valid() ? store.find(replacing) : nullptr;
        if (replacing.is_valid() && !old) return {};
        auto pose = desc.pose;
        if (!Detail::normalize_pose(pose) || !Detail::valid(desc.collider) || !Detail::valid(desc.collision)) return {};
        if constexpr (Type != RigidBodyType::Static)
            if (!Detail::valid(desc.velocity)) return {};

        InverseMass inverse{};
        if constexpr (Type == RigidBodyType::Dynamic)
        {
            if (!Detail::invert(desc.mass, inverse) || !Detail::valid(desc.motion)) return {};
            if (desc.start_asleep && (!desc.motion.allow_sleep || desc.velocity.linear != Vec3{}
                                    || desc.velocity.angular != Vec3{})) return {};
        }

        auto& p = store.pool(Type);
        if (!old && (store.count == Detail::kCapacity || !Detail::acquire_generation(store))) return {};
        if ((!old || old->type != Type) && p.handles.size() == p.capacity)
            p.reserve((std::min)(std::size_t{Detail::kCapacity}, p.capacity + p.capacity / 2 + 16));

        // 可能抛出的操作都在修改映射之前；之后各列容量充足，元素为可平凡复制的值类型。
        auto handle = replacing;
        if (old)
        {
            store.remove_row(*old);
        }
        else
        {
            auto id = store.free_head;
            if (id == Detail::kNoSlot)
            {
                id = static_cast<std::uint32_t>(store.slots.size());
                store.slots.emplace_back();
            }
            else
                store.free_head = store.slots[id].index;
            handle = RigidBodyHandle{(store.generation++ << Detail::kIndexBits) | id};
            ++store.count;
        }

        auto& slot = store.slots[Detail::slot_of(handle)];
        slot = {handle, static_cast<std::uint32_t>(p.handles.size()), Type};
        p.handles.push_back(handle);
        p.poses.push_back(pose);
        p.colliders.push_back(desc.collider);
        p.collisions.push_back(desc.collision);
        p.user_data.push_back(desc.user_data);
        if constexpr (Type != RigidBodyType::Static)
            p.velocities.push_back(desc.velocity);
        if constexpr (Type == RigidBodyType::Dynamic)
        {
            p.masses.push_back(desc.mass);
            p.inverses.push_back(inverse);
            p.motions.push_back(desc.motion);
            p.forces.emplace_back();
            p.quiet_time.push_back(0);
            if (!desc.start_asleep) store.wake(slot);
        }
        else if constexpr (Type == RigidBodyType::Kinematic)
            ++p.active;
        return handle;
    }

    RigidBodyHandle RigidBodyManager::create_rigid_body(const StaticBodyDesc& d) { return insert(d, {}); }
    RigidBodyHandle RigidBodyManager::create_rigid_body(const KinematicBodyDesc& d) { return insert(d, {}); }
    RigidBodyHandle RigidBodyManager::create_rigid_body(const DynamicBodyDesc& d) { return insert(d, {}); }

    bool RigidBodyManager::reset_rigid_body(RigidBodyHandle h, const StaticBodyDesc& d)
    {
        return h.is_valid() && insert(d, h).is_valid();
    }
    bool RigidBodyManager::reset_rigid_body(RigidBodyHandle h, const KinematicBodyDesc& d)
    {
        return h.is_valid() && insert(d, h).is_valid();
    }
    bool RigidBodyManager::reset_rigid_body(RigidBodyHandle h, const DynamicBodyDesc& d)
    {
        return h.is_valid() && insert(d, h).is_valid();
    }

    bool RigidBodyManager::destroy_rigid_body(RigidBodyHandle handle) noexcept
    {
        auto* slot = m_storage->find(handle);
        if (!slot) return false;
        m_storage->remove_row(*slot);
        *slot = {{}, m_storage->free_head, RigidBodyType::Count};
        m_storage->free_head = Detail::slot_of(handle);
        --m_storage->count;
        return true;
    }

    void RigidBodyManager::clear() noexcept
    {
        for (auto& p : m_storage->pools)
        {
            p.each_column([](auto& column) { column.clear(); });
            p.active = 0;
        }
        m_storage->slots.clear();
        m_storage->free_head = Detail::kNoSlot;
        m_storage->count = 0;
    }

    std::size_t RigidBodyManager::size() const noexcept { return m_storage->count; }
    bool RigidBodyManager::contains(RigidBodyHandle h) const noexcept { return m_storage->find(h) != nullptr; }

    RigidBodyView RigidBodyManager::view(RigidBodyType type) const & noexcept
    {
        if (type >= RigidBodyType::Count) return {};
        const auto& p = m_storage->pool(type);
        return {p.handles, p.poses, p.velocities, p.colliders, p.collisions, p.user_data, p.active};
    }

    SolverView RigidBodyManager::solver_view() & noexcept
    {
        auto& p = m_storage->dynamics();
        return {std::span{p.handles}.first(p.active), std::span{p.poses}.first(p.active),
                std::span{p.inverses}.first(p.active), std::span{p.velocities}.first(p.active)};
    }

    std::size_t RigidBodyManager::set_kinematic_poses(std::span<const RigidBodyHandle> handles,
                                                     std::span<const RigidBodyPose> poses) noexcept
    {
        if (handles.size() != poses.size()) return 0;
        auto& pool = m_storage->pool(RigidBodyType::Kinematic);
        std::size_t written = 0;
        for (std::size_t i = 0; i < handles.size(); ++i)
        {
            const auto* slot = m_storage->find(handles[i]);
            if (!slot || slot->type != RigidBodyType::Kinematic) continue;
            auto pose = poses[i];
            if (!Detail::normalize_pose(pose)) continue;
            pool.poses[slot->index] = pose;
            ++written;
        }
        return written;
    }
} // namespace ID::Physics::RigidBody
