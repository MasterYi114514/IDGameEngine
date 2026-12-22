#include "BodyStorage.hpp"

namespace ID::Physics::RigidBody
{
    bool RigidBody::is_alive() const noexcept { return m_manager->contains(m_handle); }

    RigidBodyType RigidBody::type() const noexcept
    {
        const auto* s = m_manager->m_storage->find(m_handle);
        return s ? s->type : RigidBodyType::Count;
    }

    bool RigidBody::is_sleeping() const noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.dynamic_slot(m_handle);
        return s && s->index >= store.dynamics().active;
    }

    RigidBodyPose RigidBody::get_pose() const noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.find(m_handle);
        return s ? store.pool(s->type).poses[s->index] : RigidBodyPose{};
    }

    RigidBodyVelocity RigidBody::get_velocity() const noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.find(m_handle);
        if (!s || s->type == RigidBodyType::Static) return {};
        return store.pool(s->type).velocities[s->index];
    }

    Vec3 RigidBody::velocity_at(const Position& point) const noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.find(m_handle);
        if (!s || s->type == RigidBodyType::Static) return {};
        const auto& p = store.pool(s->type);
        const auto& v = p.velocities[s->index];
        return v.linear + v.angular.cross(point - p.poses[s->index].position);
    }

    RigidBodyForces RigidBody::get_forces() const noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.dynamic_slot(m_handle);
        return s ? store.dynamics().forces[s->index] : RigidBodyForces{};
    }

    Collider RigidBody::get_collider() const noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.find(m_handle);
        return s ? store.pool(s->type).colliders[s->index] : Collider{};
    }

    CollisionProperties RigidBody::get_collision() const noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.find(m_handle);
        return s ? store.pool(s->type).collisions[s->index] : CollisionProperties{};
    }

    std::uint64_t RigidBody::get_user_data() const noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.find(m_handle);
        return s ? store.pool(s->type).user_data[s->index] : 0;
    }

    bool RigidBody::get_dynamics(MassProperties& mass, MotionSettings& motion) const noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.dynamic_slot(m_handle);
        if (!s) return false;
        mass = store.dynamics().masses[s->index];
        motion = store.dynamics().motions[s->index];
        return true;
    }

    bool RigidBody::set_pose(const RigidBodyPose& pose) noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.find(m_handle);
        auto value = pose;
        if (!s || !Detail::normalize_pose(value)) return false;
        store.pool(s->type).poses[s->index] = value;
        store.wake(*s);
        return true;
    }

    bool RigidBody::set_position(const Position& position) noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.find(m_handle);
        if (!s || !Detail::finite(position)) return false;
        store.pool(s->type).poses[s->index].position = position;
        store.wake(*s);
        return true;
    }

    bool RigidBody::set_rotation(const Quat& rotation) noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.find(m_handle);
        if (!s || !rotation.try_normalized(store.pool(s->type).poses[s->index].rotation)) return false;
        store.wake(*s);
        return true;
    }

    bool RigidBody::set_collider(const Collider& collider) noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.find(m_handle);
        if (!s || !Detail::valid(collider)) return false;
        store.pool(s->type).colliders[s->index] = collider;
        store.wake(*s);
        return true;
    }

    bool RigidBody::set_collision(const CollisionProperties& collision) noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.find(m_handle);
        if (!s || !Detail::valid(collision)) return false;
        store.pool(s->type).collisions[s->index] = collision;
        store.wake(*s);
        return true;
    }

    bool RigidBody::set_user_data(std::uint64_t value) noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.find(m_handle);
        if (!s) return false;
        store.pool(s->type).user_data[s->index] = value;
        return true;
    }

    bool RigidBody::set_velocity(const RigidBodyVelocity& velocity) noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.find(m_handle);
        if (!s || s->type == RigidBodyType::Static || !Detail::valid(velocity)) return false;
        store.pool(s->type).velocities[s->index] = velocity;
        store.wake(*s);
        return true;
    }

    bool RigidBody::move_kinematic(const RigidBodyPose& target, float dt) noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.find(m_handle);
        auto end = target;
        if (!s || s->type != RigidBodyType::Kinematic || !Detail::valid_dt(dt) || !Detail::normalize_pose(end))
            return false;
        auto& p = store.pool(s->type);
        const auto& start = p.poses[s->index];
        auto delta = end.rotation * start.rotation.conjugate();
        if (delta.w() < 0) delta = -delta;
        const auto axis = delta.imaginary();
        const float sine = std::sqrt(axis.length_squared());
        const float scale = sine > 1e-6f ? 2.0f * std::atan2(sine, delta.w()) / sine : 2.0f;
        const RigidBodyVelocity v{(end.position - start.position) / dt, axis * (scale / dt)};
        if (!Detail::valid(v)) return false;
        p.velocities[s->index] = v;
        return true;
    }

    bool RigidBody::set_mass(const MassProperties& mass) noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.dynamic_slot(m_handle);
        InverseMass inverse;
        if (!s || !Detail::invert(mass, inverse)) return false;
        store.dynamics().masses[s->index] = mass;
        store.dynamics().inverses[s->index] = inverse;
        store.wake(*s);
        return true;
    }

    bool RigidBody::set_motion(const MotionSettings& motion) noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.dynamic_slot(m_handle);
        if (!s || !Detail::valid(motion)) return false;
        store.dynamics().motions[s->index] = motion;
        store.wake(*s);
        return true;
    }

    namespace
    {
        // 力与冲量共用力臂计算。先完成校验再提交，唤醒可能交换两行，必须最后执行。
        enum class Load { Force, Impulse };

        template <Load Kind>
        bool apply(Detail::BodyStorage& store, RigidBodyHandle handle, const Vec3& linear,
                   const Vec3& angular, const Position* point = nullptr) noexcept
        {
            auto* s = store.dynamic_slot(handle);
            if (!s) return false;
            auto& p = store.dynamics();
            const auto i = s->index;
            const auto spin = point ? (*point - p.poses[i].position).cross(linear) : angular;
            if (linear == Vec3{} && spin == Vec3{}) return true;
            if constexpr (Kind == Load::Force)
            {
                const auto& f = p.forces[i];
                RigidBodyForces sum{f.force + linear, f.torque + spin};
                if (!Detail::finite(sum.force) || !Detail::finite(sum.torque)) return false;
                p.forces[i] = sum;
            }
            else
            {
                const auto& inv = p.inverses[i];
                auto v = p.velocities[i];
                v.linear += linear * inv.mass;
                if (spin != Vec3{}) v.angular += inv.apply_inertia(p.poses[i].rotation, spin);
                if (!Detail::valid(v)) return false;
                p.velocities[i] = v;
            }
            store.wake(*s);
            return true;
        }
    } // namespace

    bool RigidBody::add_force(const Vec3& force) noexcept
    {
        return apply<Load::Force>(*m_manager->m_storage, m_handle, force, {});
    }
    bool RigidBody::add_force_at(const Vec3& force, const Position& point) noexcept
    {
        return apply<Load::Force>(*m_manager->m_storage, m_handle, force, {}, &point);
    }
    bool RigidBody::add_torque(const Vec3& torque) noexcept
    {
        return apply<Load::Force>(*m_manager->m_storage, m_handle, {}, torque);
    }
    bool RigidBody::apply_impulse(const Vec3& impulse) noexcept
    {
        return apply<Load::Impulse>(*m_manager->m_storage, m_handle, impulse, {});
    }
    bool RigidBody::apply_impulse_at(const Vec3& impulse, const Position& point) noexcept
    {
        return apply<Load::Impulse>(*m_manager->m_storage, m_handle, impulse, {}, &point);
    }
    bool RigidBody::apply_angular_impulse(const Vec3& impulse) noexcept
    {
        return apply<Load::Impulse>(*m_manager->m_storage, m_handle, {}, impulse);
    }

    bool RigidBody::clear_forces() noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.dynamic_slot(m_handle);
        if (!s) return false;
        store.dynamics().forces[s->index] = {};
        return true;
    }

    bool RigidBody::wake_up() noexcept
    {
        auto& store = *m_manager->m_storage;
        auto* s = store.dynamic_slot(m_handle);
        if (!s) return false;
        store.wake(*s);
        return true;
    }

    bool RigidBody::sleep() noexcept
    {
        auto& store = *m_manager->m_storage;
        const auto* s = store.dynamic_slot(m_handle);
        if (!s || !store.dynamics().motions[s->index].allow_sleep) return false;
        store.sleep(s->index);
        return true;
    }
} // namespace ID::Physics::RigidBody
