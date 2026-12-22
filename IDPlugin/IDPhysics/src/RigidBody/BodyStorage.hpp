#pragma once

#include <array>
#include <cmath>
#include <vector>

#include "IDPhysics/RigidBody/RigidBodyManager.hpp"

namespace ID::Physics::RigidBody::Detail
{
    constexpr unsigned kIndexBits = 24;
    constexpr std::uint32_t kCapacity = 1u << kIndexBits;
    constexpr std::uint32_t kNoSlot = kCapacity;

    inline std::uint32_t slot_of(RigidBodyHandle handle) noexcept
    {
        return static_cast<std::uint32_t>(handle.get_id()) & (kCapacity - 1);
    }

    inline bool finite(const Vec3& v) noexcept
    {
        return std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z());
    }

    inline bool finite(const Position& p) noexcept
    {
        return std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z());
    }

    inline bool valid(const RigidBodyVelocity& v) noexcept { return finite(v.linear) && finite(v.angular); }
    inline bool valid_dt(float dt) noexcept { return dt > 0 && std::isfinite(dt); }
    inline bool normalize_pose(RigidBodyPose& p) noexcept { return finite(p.position) && p.rotation.try_normalize(); }
    bool valid(const Collider& collider) noexcept;
    bool valid(const CollisionProperties& collision) noexcept;
    bool valid(const MotionSettings& motion) noexcept;
    bool invert(const MassProperties& mass, InverseMass& inverse) noexcept;

    struct Slot
    {
        RigidBodyHandle handle{};
        std::uint32_t index = kNoSlot; // 空槽复用此字段串起自由链
        RigidBodyType type = RigidBodyType::Count;
    };

    // 每个类型一个紧凑池。同一池的所有非空列始终同长；积分不访问碰撞和身份列。
    struct Pool
    {
        explicit Pool(RigidBodyType kind) noexcept : type(kind) {}
        RigidBodyType type;
        std::uint32_t active = 0;
        std::size_t capacity = 0;
        std::vector<RigidBodyHandle> handles;
        std::vector<RigidBodyPose> poses;
        std::vector<Collider> colliders;
        std::vector<CollisionProperties> collisions;
        std::vector<std::uint64_t> user_data;
        std::vector<RigidBodyVelocity> velocities;
        std::vector<MassProperties> masses;
        std::vector<InverseMass> inverses;
        std::vector<MotionSettings> motions;
        std::vector<RigidBodyForces> forces;
        std::vector<float> quiet_time;

        template <typename F>
        void each_column(F f)
        {
            f(handles);
            f(poses);
            f(colliders);
            f(collisions);
            f(user_data);
            if (type != RigidBodyType::Static)
                f(velocities);
            if (type == RigidBodyType::Dynamic)
            {
                f(masses);
                f(inverses);
                f(motions);
                f(forces);
                f(quiet_time);
            }
        }

        void reserve(std::size_t count)
        {
            if (count <= capacity) return;
            each_column([count](auto& column) { column.reserve(count); });
            capacity = count; // 全部成功才发布新容量
        }
    };

    struct BodyStorage
    {
        std::array<Pool, static_cast<std::size_t>(RigidBodyType::Count)> pools{
            Pool{RigidBodyType::Static}, Pool{RigidBodyType::Kinematic}, Pool{RigidBodyType::Dynamic}
        };
        std::vector<Slot> slots;
        std::uint32_t free_head = kNoSlot;
        std::size_t count = 0;
        std::uint64_t generation = 0;
        std::uint64_t generation_end = 0;

        Pool& pool(RigidBodyType type) noexcept { return pools[static_cast<std::size_t>(type)]; }
        Pool& dynamics() noexcept { return pool(RigidBodyType::Dynamic); }

        Slot* find(RigidBodyHandle handle) noexcept
        {
            const auto id = slot_of(handle);
            if (id >= slots.size() || !handle.is_valid() || slots[id].handle != handle) return nullptr;
            return &slots[id];
        }

        Slot* dynamic_slot(RigidBodyHandle handle) noexcept
        {
            auto* s = find(handle);
            return s && s->type == RigidBodyType::Dynamic ? s : nullptr;
        }

        void swap_rows(Pool& p, std::uint32_t a, std::uint32_t b) noexcept;
        void remove_row(Slot& slot) noexcept;
        void sleep(std::uint32_t index) noexcept;
        void wake(Slot& slot) noexcept
        {
            if (slot.type != RigidBodyType::Dynamic) return;
            auto& p = dynamics();
            if (slot.index >= p.active)
            {
                swap_rows(p, slot.index, p.active);
                ++p.active;
            }
            p.quiet_time[slot.index] = 0;
        }
    };
} // namespace ID::Physics::RigidBody::Detail
