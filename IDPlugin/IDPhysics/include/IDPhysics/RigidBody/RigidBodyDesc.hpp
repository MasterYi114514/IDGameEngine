#pragma once

#include "Collider.hpp"
#include "RigidBodyHandle.hpp"

namespace ID::Physics::RigidBody
{
    using Math::Geometry3D::Position;
    using Math::Quat;
    using Math::Vec3;

    enum class RigidBodyType : std::uint8_t
    {
        Static,       // 只允许显式传送
        Kinematic,    // 由外部指定速度，不响应力
        Dynamic,      // 有限质量，可休眠
        Count
    };

    // 世界空间，原点为质心，局部坐标轴为惯性主轴。单位：m、kg、s、rad。
    struct RigidBodyPose
    {
        Position position{};
        Quat rotation{};
    };

    struct RigidBodyVelocity
    {
        Vec3 linear{};
        Vec3 angular{};
    };

    struct RigidBodyForces
    {
        Vec3 force{};
        Vec3 torque{};
    };

    struct CollisionProperties
    {
        float friction = 0.5f;
        float restitution = 0.0f;
        std::uint32_t layer = 1;
        std::uint32_t mask = ~std::uint32_t{0};
        bool sensor = false;

        [[nodiscard]] constexpr bool interacts_with(const CollisionProperties& other) const noexcept
        {
            return (layer & other.mask) != 0 && (other.layer & mask) != 0;
        }
    };

    // 几何与质量解耦：允许自定义质量分布，修改碰撞体不会隐式改变惯量。
    struct MassProperties
    {
        float mass = 1.0f;
        Vec3 inertia{0.4f, 0.4f, 0.4f};  // 默认单位实心球

        [[nodiscard]] static constexpr MassProperties sphere(float mass, float radius) noexcept
        {
            const float i = 0.4f * mass * radius * radius;
            return {mass, Vec3{i, i, i}};
        }

        [[nodiscard]] static constexpr MassProperties box(float mass, const Vec3& half_extent) noexcept
        {
            const Vec3 h = half_extent * half_extent;
            return {mass, Vec3{h.y() + h.z(), h.x() + h.z(), h.x() + h.y()} * (mass / 3.0f)};
        }
    };

    struct InverseMass
    {
        float mass;
        Vec3 inertia;

        // 世界空间的 I⁻¹ v = R diag(1/I) Rᵀ v。
        [[nodiscard]] constexpr Vec3 apply_inertia(const Quat& rotation, const Vec3& v) const noexcept
        {
            return rotation.rotate(rotation.conjugate().rotate(v) * inertia);
        }
    };

    struct MotionSettings
    {
        float gravity_scale = 1.0f;
        float linear_damping = 0.0f;
        float angular_damping = 0.0f;
        bool allow_sleep = true;
    };

    struct SleepSettings
    {
        float linear_threshold = 0.02f;
        float angular_threshold = 0.02f;
        float delay = 0.5f;
    };

    struct RigidBodyCommonDesc
    {
        RigidBodyPose pose{};
        Collider collider{};
        CollisionProperties collision{};
        std::uint64_t user_data = 0;  // 例如 ECS 的实体 ID，不持有外部对象
    };

    template <RigidBodyType Type>
    struct RigidBodyDesc;

    template <>
    struct RigidBodyDesc<RigidBodyType::Static> : RigidBodyCommonDesc
    {
        static constexpr auto kType = RigidBodyType::Static;
    };

    template <>
    struct RigidBodyDesc<RigidBodyType::Kinematic> : RigidBodyCommonDesc
    {
        static constexpr auto kType = RigidBodyType::Kinematic;
        RigidBodyVelocity velocity{};
    };

    template <>
    struct RigidBodyDesc<RigidBodyType::Dynamic> : RigidBodyCommonDesc
    {
        static constexpr auto kType = RigidBodyType::Dynamic;
        RigidBodyVelocity velocity{};
        MassProperties mass{};
        MotionSettings motion{};
        bool start_asleep = false;
    };

    using StaticBodyDesc    = RigidBodyDesc<RigidBodyType::Static>;
    using KinematicBodyDesc = RigidBodyDesc<RigidBodyType::Kinematic>;
    using DynamicBodyDesc   = RigidBodyDesc<RigidBodyType::Dynamic>;
} // namespace ID::Physics::RigidBody
