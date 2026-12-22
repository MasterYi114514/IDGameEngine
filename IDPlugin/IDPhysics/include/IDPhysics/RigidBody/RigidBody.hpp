#pragma once

#include "IDPhysicsCore.hpp"
#include "RigidBodyDesc.hpp"

namespace ID::Physics::RigidBody
{
    class RigidBodyManager;

    // 非拥有代理：允许按值复制。可跨扩容、重排和销毁使用，不得超过管理器寿命。
    // 失效后 type() 返回 Count、值查询返回默认值、写操作返回 false。
    class ID_PHYSICS_API RigidBody
    {
    public:
        [[nodiscard]] RigidBodyHandle get_handle() const noexcept { return m_handle; }
        [[nodiscard]] bool is_alive() const noexcept;
        [[nodiscard]] RigidBodyType type() const noexcept;
        [[nodiscard]] bool is_sleeping() const noexcept;
        [[nodiscard]] RigidBodyPose get_pose() const noexcept;
        [[nodiscard]] Position get_position() const noexcept { return get_pose().position; }
        [[nodiscard]] Quat get_rotation() const noexcept { return get_pose().rotation; }
        [[nodiscard]] RigidBodyVelocity get_velocity() const noexcept;
        [[nodiscard]] Vec3 velocity_at(const Position& point) const noexcept;
        [[nodiscard]] RigidBodyForces get_forces() const noexcept;
        [[nodiscard]] Collider get_collider() const noexcept;
        [[nodiscard]] CollisionProperties get_collision() const noexcept;
        [[nodiscard]] std::uint64_t get_user_data() const noexcept;
        [[nodiscard]] bool get_dynamics(MassProperties& mass, MotionSettings& motion) const noexcept;

        bool set_pose(const RigidBodyPose& pose) noexcept;
        bool set_position(const Position& position) noexcept;
        bool set_rotation(const Quat& rotation) noexcept;
        bool set_collider(const Collider& collider) noexcept;
        bool set_collision(const CollisionProperties& collision) noexcept;
        bool set_user_data(std::uint64_t value) noexcept;
        bool set_velocity(const RigidBodyVelocity& velocity) noexcept;
        // 为下一步计算抵达目标所需的速度（最短弧）；后续步仍保留该速度。
        bool move_kinematic(const RigidBodyPose& target, float dt) noexcept;

        // 仅动态刚体。力在速度积分后清空，冲量即时生效。作用点为世界坐标。
        bool set_mass(const MassProperties& mass) noexcept;
        bool set_motion(const MotionSettings& motion) noexcept;
        bool add_force(const Vec3& force) noexcept;
        bool add_force_at(const Vec3& force, const Position& point) noexcept;
        bool add_torque(const Vec3& torque) noexcept;
        bool clear_forces() noexcept;
        bool apply_impulse(const Vec3& impulse) noexcept;
        bool apply_impulse_at(const Vec3& impulse, const Position& point) noexcept;
        bool apply_angular_impulse(const Vec3& impulse) noexcept;
        bool wake_up() noexcept;
        bool sleep() noexcept;

    private:
        friend class RigidBodyManager;
        RigidBody(RigidBodyManager& manager, RigidBodyHandle handle) noexcept
            : m_manager(&manager), m_handle(handle) {}

        RigidBodyManager* m_manager;
        RigidBodyHandle m_handle;
    };
} // namespace ID::Physics::RigidBody