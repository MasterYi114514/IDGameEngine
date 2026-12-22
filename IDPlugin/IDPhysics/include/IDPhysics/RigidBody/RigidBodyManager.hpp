#pragma once

#include <memory>
#include <span>

#include "RigidBody.hpp"

namespace ID::Physics::RigidBody
{
    namespace Detail { struct BodyStorage; }

    // 所有列同序；静态刚体的 velocities 为空。动态池前 active_count 项为清醒刚体。
    struct RigidBodyView
    {
        std::span<const RigidBodyHandle> handles;
        std::span<const RigidBodyPose> poses;
        std::span<const RigidBodyVelocity> velocities;
        std::span<const Collider> colliders;
        std::span<const CollisionProperties> collisions;
        std::span<const std::uint64_t> user_data;
        std::size_t active_count;
    };

    // 求解器借用的清醒动态区：可按不相交下标分发任务，提交时须保证速度有限。
    struct SolverView
    {
        std::span<const RigidBodyHandle> handles;
        std::span<const RigidBodyPose> poses;
        std::span<const InverseMass> inverse_masses;
        std::span<RigidBodyVelocity> velocities;
    };

    // 每个物理世界独立持有。单写者、无内部锁；结构变更必须在所有视图使用完毕后进行。
    class ID_PHYSICS_API RigidBodyManager
    {
    public:
        RigidBodyManager();
        ~RigidBodyManager();
        RigidBodyManager(const RigidBodyManager&) = delete;
        RigidBodyManager& operator=(const RigidBodyManager&) = delete;
        RigidBodyManager(RigidBodyManager&&) = delete;
        RigidBodyManager& operator=(RigidBodyManager&&) = delete;

        // 预留各池容量。创建/预留/跨池重配置可能抛出分配异常，已有刚体仍有效。
        void reserve(std::size_t statics, std::size_t kinematics, std::size_t dynamics);
        [[nodiscard]] RigidBodyHandle create_rigid_body(const StaticBodyDesc& desc);
        [[nodiscard]] RigidBodyHandle create_rigid_body(const KinematicBodyDesc& desc);
        [[nodiscard]] RigidBodyHandle create_rigid_body(const DynamicBodyDesc& desc);
        // 换类型或重置所有属性，保留身份；非法描述符不修改原对象。
        bool reset_rigid_body(RigidBodyHandle handle, const StaticBodyDesc& desc);
        bool reset_rigid_body(RigidBodyHandle handle, const KinematicBodyDesc& desc);
        bool reset_rigid_body(RigidBodyHandle handle, const DynamicBodyDesc& desc);
        bool destroy_rigid_body(RigidBodyHandle handle) noexcept;
        void clear() noexcept;
        [[nodiscard]] std::size_t size() const noexcept;
        [[nodiscard]] bool contains(RigidBodyHandle handle) const noexcept;
        [[nodiscard]] RigidBody get_rigid_body(RigidBodyHandle handle) & noexcept { return {*this, handle}; }

        // 扩容、增删、重配置、休眠/唤醒（含隐式唤醒）后重新获取，禁止缓存 dense 下标。
        [[nodiscard]] RigidBodyView view(RigidBodyType type) const & noexcept;
        RigidBodyView view(RigidBodyType) const && = delete;
        [[nodiscard]] SolverView solver_view() & noexcept;
        // 按调用方顺序写入，返回成功数；无效句柄跳过，长度不匹配则整批拒绝。
        std::size_t set_kinematic_poses(std::span<const RigidBodyHandle> handles,
                                        std::span<const RigidBodyPose> poses) noexcept;

        // 固定步长。分阶段使用时，在速度与位姿积分之间插入约束求解；最后统一处理休眠。
        bool integrate_velocities(float dt, const Vec3& gravity) noexcept;
        bool integrate_poses(float dt) noexcept;
        // 任务系统入口：同一阶段内可并行处理互不重叠的 [first, first + count)。
        // 索引取自对应池的活跃前缀；速度只处理动态池。每阶段结束需同步，期间禁止重排。
        bool integrate_velocities(float dt, const Vec3& gravity, std::size_t first, std::size_t count) noexcept;
        bool integrate_poses(float dt, RigidBodyType type, std::size_t first, std::size_t count) noexcept;
        bool update_sleep(float dt, const SleepSettings& settings = {}) noexcept;
        bool step(float dt, const Vec3& gravity = Vec3{0, -9.81f, 0},
                  const SleepSettings& settings = {}) noexcept;

    private:
        friend class RigidBody;
        template <RigidBodyType Type>
        RigidBodyHandle insert(const RigidBodyDesc<Type>& desc, RigidBodyHandle replacing);

        std::unique_ptr<Detail::BodyStorage> m_storage;
    };
} // namespace ID::Physics::RigidBody