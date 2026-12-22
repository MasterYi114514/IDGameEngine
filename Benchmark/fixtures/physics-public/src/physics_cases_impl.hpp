#pragma once

#include "physics_cases.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

#include "IDPhysics.hpp"
#include "world_point_cases.hpp"

/**
 *  物理公开头消费用例层实现（定义头，v2 独立自由积分器 + WorldPoint）。
 *
 *  这是**定义头**而不是独立 TU：快速夹具 `fixtures/physics-public/src/main.cpp` 与正式物理域
 *  `Benchmark/src/physics/physics_domain.hpp` 各自在自己的**唯一**注册 TU 里包含本头一次，
 *  两个可执行文件共用同一份用例算法（不复制、不改写数值判据）。同一可执行文件内只允许一个 TU 包含本头。
 *
 *  设计取舍：
 *  - 断言只依据 v2 公开契约（公开头注释与消费者 README）与独立数值 oracle（双精度递推或解析式），
 *    不读取实现私有结构、不手写上游形态宏；每个检查点自包含，失败不终止进程。
 *  - 长步用例（600 / 10,000 步）与百万次身份压力使用固定输入与固定种子（xorshift64，0x9E3779B97F4A7C15），
 *    不把全局句柄代号顺序当正确性判据，只断言句柄唯一性与不复用。
 *  - 输出全部经 `CheckSink` 交回宿主；基线计时统一产出 `BaselineSample`（无参考值、`grading=none`），
 *    宿主的 `baseline` 通道决定打印还是转成官方指标；本头不做格式化输出、不写报告。
 *  - 计时源：宿主的 `now_ns` 非空时用它（正式域传公共计时源），否则退回 `std::chrono::steady_clock`（快速夹具）。
 */

namespace rb = ID::Physics::RigidBody;

namespace
{
    constexpr float     kDt             = 1.0f / 60.0f;
    constexpr int       kMaxRounds      = 8;
    constexpr std::size_t kStressOps    = 1000000;
    constexpr std::size_t kStressScan   = 16384;

    const rb::Vec3      kZero           = rb::Vec3{ 0.0f, 0.0f, 0.0f };
    const rb::Position  kOrigin         = rb::Position{ 0.0f, 0.0f, 0.0f };

    class Reporter
    {
    public:
        explicit Reporter(PhysicsPublic::CheckSink& sink) noexcept
            : m_sink(&sink)
        {
        }

        void check(bool ok, const char* name, const std::string& detail) const
        {
            PhysicsPublic::report_check(*m_sink, ok, name, detail.c_str());
        }

        void note(const std::string& line) const
        {
            PhysicsPublic::report_note(*m_sink, line.c_str());
        }

        void baseline(const PhysicsPublic::BaselineSample& sample) const
        {
            PhysicsPublic::report_baseline(*m_sink, sample);
        }

        // 计时源由宿主注入（正式域=公共计时源）；未注入时退回 steady_clock（快速夹具）
        double now_ns() const noexcept
        {
            if (m_sink->now_ns != nullptr)
            {
                return m_sink->now_ns(m_sink->user);
            }
            return std::chrono::duration<double, std::nano>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
        }

    private:
        PhysicsPublic::CheckSink* m_sink;
    };

    std::string fmt_fixed(double value, int decimals)
    {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
        return std::string{ buffer };
    }

    std::string fmt_sci(double value)
    {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.3e", value);
        return std::string{ buffer };
    }

    double relative_error(double actual, double expected) noexcept
    {
        const double scale = std::fabs(expected) > 1e-9 ? std::fabs(expected) : 1.0;
        return std::fabs(actual - expected) / scale;
    }

    void check_within(const Reporter& report, const char* name, const char* what, double error, double tolerance)
    {
        const std::string detail = std::string{ what } + "；err=" + fmt_sci(error)
            + " tol=" + fmt_sci(tolerance);
        report.check(error <= tolerance, name, detail);
    }

    rb::Position make_pos(float x, float y, float z) noexcept
    {
        return rb::Position{ x, y, z };
    }

    // NaN 显式传播：误差比较绝不能把 NaN 吞成 0 或较小值（!(a == a) 为真即 NaN）
    double nan_aware_max(double a, double b) noexcept
    {
        if (!(a == a) || !(b == b))
        {
            return std::numeric_limits<double>::quiet_NaN();
        }
        return a > b ? a : b;
    }

    double vec_max_abs_diff(const rb::Vec3& a, const rb::Vec3& b) noexcept
    {
        double maximum = 0.0;
        for (std::size_t i = 0; i < 3; ++i)
        {
            const double difference = std::fabs(static_cast<double>(a[i]) - static_cast<double>(b[i]));
            maximum = nan_aware_max(maximum, difference);
        }
        return maximum;
    }

    double position_max_abs_diff(const rb::Position& a, const rb::Position& b) noexcept
    {
        double maximum = 0.0;
        for (std::size_t i = 0; i < 3; ++i)
        {
            const double difference = std::fabs(static_cast<double>(a[i]) - static_cast<double>(b[i]));
            maximum = nan_aware_max(maximum, difference);
        }
        return maximum;
    }

    double velocity_max_abs_diff(const rb::RigidBodyVelocity& a, const rb::RigidBodyVelocity& b) noexcept
    {
        const double linear = vec_max_abs_diff(a.linear, b.linear);
        const double angular = vec_max_abs_diff(a.angular, b.angular);
        return nan_aware_max(linear, angular);
    }

    double pose_max_abs_diff(const rb::RigidBodyPose& a, const rb::RigidBodyPose& b) noexcept
    {
        double maximum = position_max_abs_diff(a.position, b.position);
        for (std::size_t i = 0; i < 4; ++i)
        {
            const double difference = std::fabs(static_cast<double>(a.rotation[i]) - static_cast<double>(b.rotation[i]));
            maximum = nan_aware_max(maximum, difference);
        }
        return maximum;
    }

    rb::StaticBodyDesc static_desc(float x, float y, float z, std::uint64_t user_data)
    {
        rb::StaticBodyDesc desc;
        desc.pose.position = make_pos(x, y, z);
        desc.user_data = user_data;
        return desc;
    }

    rb::KinematicBodyDesc kinematic_desc(float x, float y, float z, std::uint64_t user_data)
    {
        rb::KinematicBodyDesc desc;
        desc.pose.position = make_pos(x, y, z);
        desc.user_data = user_data;
        return desc;
    }

    rb::DynamicBodyDesc dynamic_desc(const rb::Position& position, float mass, float radius, std::uint64_t user_data)
    {
        rb::DynamicBodyDesc desc;
        desc.pose.position = position;
        desc.mass = rb::MassProperties::sphere(mass, radius);
        desc.user_data = user_data;
        return desc;
    }

    template <typename Desc>
    void expect_create_rejected(const Reporter& report, rb::RigidBodyManager& mgr, const Desc& desc,
                                const char* name, const char* why)
    {
        const std::size_t before = mgr.size();
        const rb::RigidBodyHandle handle = mgr.create_rigid_body(desc);
        const bool ok = !handle.is_valid() && mgr.size() == before;
        report.check(ok, name, std::string{ why } + "；handle_valid=" + (handle.is_valid() ? "1" : "0")
            + " size_delta=" + std::to_string(mgr.size() - before));
    }

    // ------------------------------------------------------------------ 正确性套件

    void suite_header_and_values(const Reporter& report)
    {
        report.check(ID_PHYSICS_VERSION_MAJOR == 0 && ID_PHYSICS_VERSION_MINOR == 1 && ID_PHYSICS_VERSION_PATCH == 0,
                     "header.plugin_version_0_1_0", "公开头插件版本宏 0.1.0");
        report.check(ID_PHYSICS_API_VERSION == 2, "header.api_version_2", "公开头接口版本宏为 2（v2 自由积分器）");

        const rb::RigidBodyHandle invalid_handle{};
        report.check(!invalid_handle.is_valid(), "handle.default_invalid", "默认构造句柄为无效哨兵");
        report.check(!rb::RigidBodyHandle::invalid_handle().is_valid(), "handle.invalid_factory_invalid", "invalid_handle() 无效");
        report.check(sizeof(rb::RigidBodyHandle) == 8, "handle.size_8",
                     "sizeof(RigidBodyHandle)=" + std::to_string(sizeof(rb::RigidBodyHandle)));

        const rb::CollisionProperties defaults{};
        report.check(defaults.friction == 0.5f && defaults.restitution == 0.0f && defaults.layer == 1u && !defaults.sensor,
                     "collision.default_fields", "默认 friction=0.5 restitution=0 layer=1 mask=~0 sensor=false");
        report.check(defaults.interacts_with(defaults), "collision.default_interacts", "默认属性互相作用");
        rb::CollisionProperties zero_layer{};
        zero_layer.layer = 0u;
        report.check(!defaults.interacts_with(zero_layer) && !zero_layer.interacts_with(defaults),
                     "collision.layer_zero_never_interacts", "layer=0 与任何层都不作用");
        rb::CollisionProperties other_mask{};
        other_mask.mask = 2u;
        report.check(!defaults.interacts_with(other_mask), "collision.mask_mismatch_no_interact", "layer=1 与对方 mask=2 不作用");
        rb::CollisionProperties matching{};
        matching.layer = 1u;
        matching.mask = 1u;
        report.check(defaults.interacts_with(matching), "collision.mask_match_interacts", "双方 layer/mask 命中即作用");

        const rb::MassProperties sphere = rb::MassProperties::sphere(2.0f, 1.0f);
        const double sphere_expected = 0.4 * 2.0 * 1.0 * 1.0;
        const double sphere_error = std::max(
            std::fabs(static_cast<double>(sphere.inertia.x()) - sphere_expected),
            std::max(std::fabs(static_cast<double>(sphere.inertia.y()) - sphere_expected),
                     std::fabs(static_cast<double>(sphere.inertia.z()) - sphere_expected)));
        check_within(report, "value.mass_sphere_oracle", "I = 0.4·m·r²，三分量一致", sphere_error, 1e-6);

        const rb::MassProperties box = rb::MassProperties::box(3.0f, rb::Vec3{ 1.0f, 2.0f, 3.0f });
        check_within(report, "value.mass_box_oracle_ix", "Ix = m/3·(hy²+hz²) = 13",
                     std::fabs(static_cast<double>(box.inertia.x()) - 13.0), 1e-5);
        check_within(report, "value.mass_box_oracle_iy", "Iy = m/3·(hx²+hz²) = 10",
                     std::fabs(static_cast<double>(box.inertia.y()) - 10.0), 1e-5);
        check_within(report, "value.mass_box_oracle_iz", "Iz = m/3·(hx²+hy²) = 5",
                     std::fabs(static_cast<double>(box.inertia.z()) - 5.0), 1e-5);

        const rb::InverseMass inverse{ 0.5f, rb::Vec3{ 1.25f, 1.25f, 1.25f } };
        const rb::Vec3 applied = inverse.apply_inertia(rb::Quat{}, rb::Vec3{ 2.0f, 0.0f, 0.0f });
        check_within(report, "value.inverse_mass_apply_identity", "单位姿态 I⁻¹·v = 2·1.25",
                     vec_max_abs_diff(applied, rb::Vec3{ 2.5f, 0.0f, 0.0f }), 1e-6);

        const rb::Quat rotation = rb::Quat::from_axis_angle(rb::Vec3{ 0.0f, 1.0f, 0.0f }, 0.7f);
        const rb::Vec3 applied_rotated = inverse.apply_inertia(rotation, rb::Vec3{ 2.0f, 0.0f, 0.0f });
        check_within(report, "value.inverse_mass_apply_rotated_isotropic", "各向同性 I⁻¹ 与旋转可交换",
                     vec_max_abs_diff(applied_rotated, rb::Vec3{ 2.5f, 0.0f, 0.0f }), 1e-5);

        // NaN 状态粘滞：与生产循环使用同一 `nan_aware_max` 折叠；NaN 放在序列中间也必须保持（不把 NaN 移到末尾凑结果）
        const double nan_double = std::numeric_limits<double>::quiet_NaN();
        const float nan_single = std::numeric_limits<float>::quiet_NaN();
        double folded_error = 0.0;
        const double error_sequence[3] = { 1e-9, nan_double, 1e-9 };
        for (const double sample : error_sequence)
        {
            folded_error = nan_aware_max(folded_error, sample);
        }
        const rb::Vec3 nan_vector{ nan_single, 0.0f, 0.0f };
        const double nan_vec_error = vec_max_abs_diff(nan_vector, rb::Vec3{ 0.0f, 0.0f, 0.0f });
        const rb::RigidBodyVelocity nan_velocity{ nan_vector, rb::Vec3{ 0.0f, 0.0f, 0.0f } };
        const double nan_velocity_error = velocity_max_abs_diff(nan_velocity, rb::RigidBodyVelocity{});
        report.check(std::isnan(folded_error) && std::isnan(nan_vec_error) && std::isnan(nan_velocity_error),
                     "checks.nan_propagates_not_swallowed",
                     "folded=" + fmt_sci(folded_error) + " vec=" + fmt_sci(nan_vec_error)
                     + " velocity=" + fmt_sci(nan_velocity_error));
    }

    void suite_identity_and_proxy(const Reporter& report)
    {
        rb::RigidBodyManager mgr;
        mgr.reserve(4, 4, 16);

        const rb::RigidBodyHandle static_handle = mgr.create_rigid_body(static_desc(1.0f, 2.0f, 3.0f, 11));
        const rb::RigidBodyHandle kinematic_handle = mgr.create_rigid_body(kinematic_desc(4.0f, 5.0f, 6.0f, 22));
        const rb::RigidBodyHandle dynamic_handle = mgr.create_rigid_body(dynamic_desc(make_pos(7.0f, 8.0f, 9.0f), 2.0f, 0.5f, 33));

        report.check(static_handle.is_valid() && kinematic_handle.is_valid() && dynamic_handle.is_valid(),
                     "identity.create_returns_valid", "三类刚体创建返回有效句柄");
        report.check(mgr.size() == 3, "identity.size_counts_all", "size=" + std::to_string(mgr.size()));
        report.check(static_handle != kinematic_handle && kinematic_handle != dynamic_handle && static_handle != dynamic_handle,
                     "identity.handles_distinct", "同管理器内句柄互不相同");
        report.check(mgr.contains(static_handle) && mgr.contains(kinematic_handle) && mgr.contains(dynamic_handle),
                     "identity.contains_true", "已创建句柄 contained");

        rb::RigidBody static_body = mgr.get_rigid_body(static_handle);
        rb::RigidBody kinematic_body = mgr.get_rigid_body(kinematic_handle);
        rb::RigidBody dynamic_body = mgr.get_rigid_body(dynamic_handle);
        report.check(static_body.get_handle() == static_handle && kinematic_body.get_handle() == kinematic_handle
                     && dynamic_body.get_handle() == dynamic_handle,
                     "identity.proxy_keeps_handle", "按值代理的 get_handle() 等于创建句柄");
        report.check(static_body.type() == rb::RigidBodyType::Static && kinematic_body.type() == rb::RigidBodyType::Kinematic
                     && dynamic_body.type() == rb::RigidBodyType::Dynamic,
                     "identity.type_matches_desc", "代理 type() 与描述符类型一致");
        report.check(static_body.is_alive() && kinematic_body.is_alive() && dynamic_body.is_alive(),
                     "identity.alive_after_create", "创建后 is_alive() 为真");
        report.check(static_body.get_user_data() == 11 && kinematic_body.get_user_data() == 22 && dynamic_body.get_user_data() == 33,
                     "identity.user_data_roundtrip", "user_data 原样保留");
        report.check(dynamic_body.get_position()[0] == 7.0f && dynamic_body.get_pose().position[1] == 8.0f
                     && dynamic_body.get_pose().position[2] == 9.0f,
                     "identity.pose_roundtrip", "初始位姿原样保留");

        // 按值代理复制：两个副本指向同一刚体，写一处另一处可见
        rb::RigidBody copy = dynamic_body;
        report.check(copy.set_user_data(77) && dynamic_body.get_user_data() == 77 && copy.get_handle() == dynamic_handle,
                     "proxy.copy_shares_body", "代理按值复制后仍指向同一刚体");

        // 销毁与失效
        report.check(mgr.destroy_rigid_body(dynamic_handle), "identity.destroy_true", "destroy_rigid_body 返回 true");
        report.check(!mgr.contains(dynamic_handle) && mgr.size() == 2, "identity.destroy_contains_false",
                     "销毁后 contains=false size=" + std::to_string(mgr.size()));
        report.check(!mgr.destroy_rigid_body(dynamic_handle), "identity.destroy_twice_false", "重复销毁返回 false");
        report.check(!mgr.destroy_rigid_body(rb::RigidBodyHandle{}), "identity.destroy_invalid_false", "无效句柄销毁返回 false");
        report.check(mgr.size() == 2, "identity.destroy_failures_keep_size", "size=" + std::to_string(mgr.size()));

        report.check(!copy.is_alive() && !dynamic_body.is_alive(), "proxy.stale_not_alive", "销毁后已有代理 is_alive=false");
        report.check(copy.type() == rb::RigidBodyType::Count && dynamic_body.type() == rb::RigidBodyType::Count,
                     "proxy.stale_type_count", "失效代理 type()==Count");
        report.check(!copy.set_user_data(1) && !copy.set_pose(rb::RigidBodyPose{}) && !copy.set_position(kOrigin)
                     && !copy.set_rotation(rb::Quat{}) && !copy.set_velocity(rb::RigidBodyVelocity{})
                     && !copy.add_force(rb::Vec3{ 1.0f, 0.0f, 0.0f }) && !copy.apply_impulse(rb::Vec3{ 1.0f, 0.0f, 0.0f }),
                     "proxy.stale_writes_false", "失效代理的写操作全部返回 false");
        report.check(copy.get_user_data() == 0 && !copy.is_sleeping() && pose_max_abs_diff(copy.get_pose(), rb::RigidBodyPose{}) <= 0.0
                     && velocity_max_abs_diff(copy.get_velocity(), rb::RigidBodyVelocity{}) <= 0.0,
                     "proxy.stale_reads_default", "失效代理值查询返回默认值");
        rb::MassProperties stale_mass;
        rb::MotionSettings stale_motion;
        report.check(!copy.get_dynamics(stale_mass, stale_motion), "proxy.stale_dynamics_false", "失效代理 get_dynamics 返回 false");

        // 句柄不复用：256 次创建/销毁，编号不重复
        std::vector<std::uint64_t> seen_ids;
        seen_ids.reserve(512);
        bool no_revival = true;
        for (int i = 0; i < 256; ++i)
        {
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(dynamic_desc(kOrigin, 1.0f, 0.5f, static_cast<std::uint64_t>(i)));
            if (!handle.is_valid())
            {
                no_revival = false;
                break;
            }
            const std::uint64_t id = handle.get_id();
            for (const std::uint64_t previous : seen_ids)
            {
                if (previous == id)
                {
                    no_revival = false;
                }
            }
            seen_ids.push_back(id);
            if (!mgr.destroy_rigid_body(handle))
            {
                no_revival = false;
            }
        }
        report.check(no_revival, "identity.no_handle_revival", "256 轮创建/销毁后句柄编号无重复（旧句柄不复活）");

        // clear 清空全部分池
        mgr.clear();
        report.check(mgr.size() == 0 && !mgr.contains(static_handle) && !mgr.contains(kinematic_handle),
                     "identity.clear_drops_all", "clear 后 size=0 且旧句柄失效");
        report.check(mgr.view(rb::RigidBodyType::Static).handles.empty()
                     && mgr.view(rb::RigidBodyType::Kinematic).handles.empty()
                     && mgr.view(rb::RigidBodyType::Dynamic).handles.empty(),
                     "identity.clear_empties_views", "clear 后三类视图均为空");
    }

    void suite_views_and_batch(const Reporter& report)
    {
        rb::RigidBodyManager mgr;
        mgr.reserve(2, 2, 4);

        const rb::RigidBodyHandle s0 = mgr.create_rigid_body(static_desc(1.0f, 0.0f, 0.0f, 10));
        const rb::RigidBodyHandle s1 = mgr.create_rigid_body(static_desc(2.0f, 0.0f, 0.0f, 11));
        rb::KinematicBodyDesc k0_desc = kinematic_desc(0.0f, 1.0f, 0.0f, 20);
        k0_desc.velocity.linear = rb::Vec3{ 0.5f, 0.0f, 0.0f };
        const rb::RigidBodyHandle k0 = mgr.create_rigid_body(k0_desc);
        const rb::RigidBodyHandle k1 = mgr.create_rigid_body(kinematic_desc(0.0f, 2.0f, 0.0f, 21));
        const rb::RigidBodyHandle d0 = mgr.create_rigid_body(dynamic_desc(make_pos(0.0f, 0.0f, 1.0f), 1.0f, 0.5f, 30));
        const rb::RigidBodyHandle d1 = mgr.create_rigid_body(dynamic_desc(make_pos(0.0f, 0.0f, 2.0f), 1.0f, 0.5f, 31));
        rb::DynamicBodyDesc sleep_desc = dynamic_desc(make_pos(0.0f, 0.0f, 3.0f), 1.0f, 0.5f, 32);
        sleep_desc.start_asleep = true;
        const rb::RigidBodyHandle d_sleep = mgr.create_rigid_body(sleep_desc);
        report.check(s0.is_valid() && s1.is_valid() && k0.is_valid() && k1.is_valid()
                     && d0.is_valid() && d1.is_valid() && d_sleep.is_valid() && mgr.size() == 7,
                     "view.setup_created", "7 个刚体 size=" + std::to_string(mgr.size()));

        const rb::RigidBodyView statics = mgr.view(rb::RigidBodyType::Static);
        report.check(statics.handles.size() == 2 && statics.poses.size() == 2 && statics.colliders.size() == 2
                     && statics.collisions.size() == 2 && statics.user_data.size() == 2 && statics.velocities.empty()
                     && statics.active_count == 0,
                     "view.static_columns", "v2：静态池无速度列且不维护活跃前缀（active_count=0）");
        const rb::RigidBodyView kinematics = mgr.view(rb::RigidBodyType::Kinematic);
        report.check(kinematics.handles.size() == 2 && kinematics.poses.size() == 2 && kinematics.velocities.size() == 2
                     && kinematics.colliders.size() == 2 && kinematics.collisions.size() == 2 && kinematics.user_data.size() == 2
                     && kinematics.active_count == 2,
                     "view.kinematic_columns", "运动学池全部在活跃前缀（active_count=2）");
        const rb::RigidBodyView dynamics = mgr.view(rb::RigidBodyType::Dynamic);
        report.check(dynamics.handles.size() == 3 && dynamics.poses.size() == 3 && dynamics.velocities.size() == 3
                     && dynamics.colliders.size() == 3 && dynamics.collisions.size() == 3 && dynamics.user_data.size() == 3
                     && dynamics.active_count == 2,
                     "view.dynamic_columns", "动态池 3 行、活跃前缀 2（1 个初休眠）");

        bool columns_match = true;
        for (std::size_t i = 0; i < dynamics.handles.size(); ++i)
        {
            const rb::RigidBody body = mgr.get_rigid_body(dynamics.handles[i]);
            columns_match = columns_match && body.is_alive()
                && position_max_abs_diff(body.get_position(), dynamics.poses[i].position) <= 0.0
                && body.get_user_data() == dynamics.user_data[i];
        }
        report.check(columns_match, "view.columns_same_order", "每行 poses/user_data 与句柄代理读到同一来源");

        const rb::RigidBodyView invalid_view = mgr.view(rb::RigidBodyType::Count);
        report.check(invalid_view.handles.empty() && invalid_view.active_count == 0, "view.invalid_type_empty",
                     "v2：type >= Count 返回空视图");

        // 批写：混合句柄（运动学 + 动态 + 无效），非单位旋转按契约单位化
        std::vector<rb::RigidBodyHandle> handles{ k0, d0, rb::RigidBodyHandle{} };
        std::vector<rb::RigidBodyPose> poses(3);
        poses[0].position = make_pos(5.0f, 6.0f, 7.0f);
        poses[0].rotation = rb::Quat{ 0.0f, 0.0f, 0.0f, 2.0f };
        poses[1].position = make_pos(9.0f, 9.0f, 9.0f);
        poses[2].position = make_pos(1.0f, 1.0f, 1.0f);
        const std::size_t written = mgr.set_kinematic_poses(std::span<const rb::RigidBodyHandle>{ handles },
                                                           std::span<const rb::RigidBodyPose>{ poses });
        report.check(written == 1, "batch.set_poses_counts_kinematic_only", "written=" + std::to_string(written));
        const rb::RigidBody k0_body = mgr.get_rigid_body(k0);
        check_within(report, "batch.set_poses_applied", "k0 位姿写入",
                     position_max_abs_diff(k0_body.get_position(), make_pos(5.0f, 6.0f, 7.0f)), 0.0);
        const rb::Quat k0_rotation = k0_body.get_rotation();
        const double rotation_error = std::max(std::fabs(static_cast<double>(k0_rotation.x())),
            std::max(std::fabs(static_cast<double>(k0_rotation.y())),
                     std::max(std::fabs(static_cast<double>(k0_rotation.z())),
                              std::fabs(std::fabs(static_cast<double>(k0_rotation.w())) - 1.0))));
        check_within(report, "batch.set_poses_normalizes_rotation", "输入 (0,0,0,2) 写入后单位化",
                     rotation_error, 1e-6);
        check_within(report, "batch.set_poses_skips_dynamic", "d0 不受运动学批写影响",
                     position_max_abs_diff(mgr.get_rigid_body(d0).get_position(), make_pos(0.0f, 0.0f, 1.0f)), 0.0);

        // 长度不匹配整批拒绝
        std::vector<rb::RigidBodyHandle> long_handles{ k0, k1 };
        std::vector<rb::RigidBodyPose> short_poses(1);
        short_poses[0].position = make_pos(8.0f, 8.0f, 8.0f);
        report.check(mgr.set_kinematic_poses(std::span<const rb::RigidBodyHandle>{ long_handles },
                                             std::span<const rb::RigidBodyPose>{ short_poses }) == 0,
                     "batch.length_mismatch_returns_zero", "句柄与位姿长度不匹配返回 0");
        check_within(report, "batch.length_mismatch_keeps_pose", "长度不匹配不改写位姿",
                     position_max_abs_diff(mgr.get_rigid_body(k0).get_position(), make_pos(5.0f, 6.0f, 7.0f)), 0.0);

        // 非有限位姿被跳过，其余项照常写入
        std::vector<rb::RigidBodyHandle> mixed_handles{ k1, k0 };
        std::vector<rb::RigidBodyPose> mixed_poses(2);
        mixed_poses[0].position = make_pos(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
        mixed_poses[1].position = make_pos(-1.0f, -2.0f, -3.0f);
        const std::size_t mixed_written = mgr.set_kinematic_poses(std::span<const rb::RigidBodyHandle>{ mixed_handles },
                                                                 std::span<const rb::RigidBodyPose>{ mixed_poses });
        report.check(mixed_written == 1, "batch.nonfinite_pose_skipped", "written=" + std::to_string(mixed_written));
        check_within(report, "batch.valid_pose_still_applied", "k0 取到合法项",
                     position_max_abs_diff(mgr.get_rigid_body(k0).get_position(), make_pos(-1.0f, -2.0f, -3.0f)), 0.0);

        // 传送保留速度
        const rb::Vec3 kept_velocity{ 1.5f, 0.0f, 0.0f };
        report.check(mgr.get_rigid_body(k1).set_velocity(rb::RigidBodyVelocity{ kept_velocity, kZero }),
                     "batch.set_kinematic_velocity", "为 k1 设置速度");
        std::vector<rb::RigidBodyHandle> teleport_handles{ k1 };
        std::vector<rb::RigidBodyPose> teleport_poses(1);
        teleport_poses[0].position = make_pos(-3.0f, -4.0f, -5.0f);
        report.check(mgr.set_kinematic_poses(std::span<const rb::RigidBodyHandle>{ teleport_handles },
                                             std::span<const rb::RigidBodyPose>{ teleport_poses }) == 1
                     && vec_max_abs_diff(mgr.get_rigid_body(k1).get_velocity().linear, kept_velocity) <= 0.0,
                     "batch.teleport_keeps_velocity", "set_kinematic_poses 是传送，保留速度");
    }

    void suite_solver_view_and_sleep(const Reporter& report)
    {
        rb::RigidBodyManager mgr;
        mgr.reserve(0, 0, 8);

        const rb::RigidBodyHandle awake_first = mgr.create_rigid_body(dynamic_desc(make_pos(0.0f, 0.0f, 0.0f), 2.0f, 0.5f, 1));
        rb::DynamicBodyDesc asleep_desc = dynamic_desc(make_pos(1.0f, 0.0f, 0.0f), 2.0f, 0.5f, 2);
        asleep_desc.start_asleep = true;
        const rb::RigidBodyHandle asleep = mgr.create_rigid_body(asleep_desc);
        const rb::RigidBodyHandle awake_second = mgr.create_rigid_body(dynamic_desc(make_pos(2.0f, 0.0f, 0.0f), 1.0f, 0.5f, 3));
        report.check(awake_first.is_valid() && asleep.is_valid() && awake_second.is_valid() && mgr.size() == 3,
                     "solver.setup_created", "size=" + std::to_string(mgr.size()));
        report.check(mgr.get_rigid_body(asleep).is_sleeping() && !mgr.get_rigid_body(awake_first).is_sleeping(),
                     "sleep.start_asleep_flag", "start_asleep=true 创建即休眠，其余清醒");

        const rb::RigidBodyView dynamic_view = mgr.view(rb::RigidBodyType::Dynamic);
        report.check(dynamic_view.handles.size() == 3 && dynamic_view.active_count == 2, "view.dynamic_active_prefix",
                     "size=" + std::to_string(dynamic_view.handles.size()) + " active=" + std::to_string(dynamic_view.active_count));
        bool dormant_outside = true;
        for (std::size_t i = 0; i < dynamic_view.active_count; ++i)
        {
            if (dynamic_view.handles[i] == asleep)
            {
                dormant_outside = false;
            }
        }
        report.check(dormant_outside, "view.dormant_outside_active_prefix", "休眠体位于活跃前缀之外");

        {
            const rb::SolverView solver = mgr.solver_view();
            report.check(solver.handles.size() == dynamic_view.active_count
                         && solver.poses.size() == dynamic_view.active_count
                         && solver.inverse_masses.size() == dynamic_view.active_count
                         && solver.velocities.size() == dynamic_view.active_count,
                         "solver_view.matches_active_prefix", "四列长度等于动态池活跃前缀数量");
            // 不依赖行序：solver_view 句柄集合必须等于动态池活跃前缀集合，且每个句柄按独立质量映射核对逆质量
            bool handles_ok = solver.handles.size() == dynamic_view.active_count;
            bool first_seen = false;
            bool second_seen = false;
            std::size_t target_index = solver.handles.size();
            for (std::size_t i = 0; handles_ok && i < solver.handles.size(); ++i)
            {
                bool in_prefix = false;
                for (std::size_t k = 0; k < dynamic_view.active_count; ++k)
                {
                    if (dynamic_view.handles[k] == solver.handles[i])
                    {
                        in_prefix = true;
                    }
                }
                if (!in_prefix)
                {
                    handles_ok = false;
                }
                if (solver.handles[i] == awake_first)
                {
                    handles_ok = handles_ok && !first_seen;
                    first_seen = true;
                    target_index = i;
                }
                else if (solver.handles[i] == awake_second)
                {
                    handles_ok = handles_ok && !second_seen;
                    second_seen = true;
                }
                else
                {
                    handles_ok = false;
                }
            }
            report.check(handles_ok && first_seen && second_seen, "solver_view.handles_match_active_set",
                         "solver_view 句柄集合等于活跃前缀（无重复、无休眠体，不依赖行序）");
            // 独立输入映射：创建时质量 2 → 1/m=0.5（awake_first），质量 1 → 1/m=1.0（awake_second）
            bool inverse_ok = solver.inverse_masses.size() == 2;
            for (std::size_t i = 0; inverse_ok && i < solver.inverse_masses.size(); ++i)
            {
                double expected = -1.0;
                if (solver.handles[i] == awake_first)
                {
                    expected = 0.5;
                }
                else if (solver.handles[i] == awake_second)
                {
                    expected = 1.0;
                }
                inverse_ok = expected > 0.0
                    && std::fabs(static_cast<double>(solver.inverse_masses[i].mass) - expected) <= 1e-6;
            }
            report.check(inverse_ok, "solver_view.inverse_mass_matches_handle",
                         "v2：InverseMass::mass 存 1/m，按句柄对应独立质量映射（0.5 与 1.0），不依赖行序");
            if (target_index < solver.velocities.size())
            {
                solver.velocities[target_index].linear = rb::Vec3{ 3.0f, 0.0f, 0.0f };
            }
            check_within(report, "solver_view.velocity_writable", "经 solver_view 原地写速度对代理可见（按句柄定位行）",
                         vec_max_abs_diff(mgr.get_rigid_body(awake_first).get_velocity().linear, rb::Vec3{ 3.0f, 0.0f, 0.0f }), 0.0);
        }

        report.check(mgr.get_rigid_body(awake_first).set_velocity(rb::RigidBodyVelocity{}), "solver.reset_velocity",
                     "复位探测写入的速度");
        report.check(mgr.get_rigid_body(asleep).wake_up() && !mgr.get_rigid_body(asleep).is_sleeping(),
                     "sleep.explicit_wake", "wake_up 唤醒休眠体");
        report.check(mgr.view(rb::RigidBodyType::Dynamic).active_count == 3 && mgr.solver_view().handles.size() == 3,
                     "sleep.wake_expands_active_prefix", "唤醒后活跃前缀扩到 3");

        rb::RigidBody second = mgr.get_rigid_body(awake_second);
        report.check(second.set_velocity(rb::RigidBodyVelocity{ rb::Vec3{ 1.0f, 0.0f, 0.0f }, kZero }), "sleep.prepare_velocity",
                     "为休眠测试写入非零速度");
        report.check(second.add_force(rb::Vec3{ 0.0f, 5.0f, 0.0f }), "sleep.prepare_force", "为休眠测试写入外力");
        report.check(second.sleep() && second.is_sleeping(), "sleep.explicit_sleep", "sleep() 使动态体休眠");
        report.check(vec_max_abs_diff(second.get_velocity().linear, kZero) <= 0.0
                     && vec_max_abs_diff(second.get_forces().force, kZero) <= 0.0,
                     "sleep.clears_velocity_and_forces", "休眠清空速度与累积力");
        report.check(mgr.view(rb::RigidBodyType::Dynamic).active_count == 2 && mgr.solver_view().handles.size() == 2,
                     "sleep.sleep_shrinks_active_prefix", "休眠后活跃前缀缩到 2");

        report.check(second.add_force(rb::Vec3{ 0.0f, 0.0f, 1.0f }) && !second.is_sleeping()
                     && mgr.view(rb::RigidBodyType::Dynamic).active_count == 3,
                     "sleep.implicit_wake_by_force", "add_force 唤醒休眠体");
        second.clear_forces();
        report.check(second.sleep() && second.is_sleeping(), "sleep.prepare_resleep", "再次休眠供位姿唤醒测试");
        const bool woken_by_pose = second.set_position(make_pos(9.0f, 0.0f, 0.0f));
        report.check(woken_by_pose && !second.is_sleeping() && mgr.view(rb::RigidBodyType::Dynamic).active_count == 3,
                     "sleep.implicit_wake_by_pose", "set_position 唤醒休眠体并回到活跃前缀");

        rb::DynamicBodyDesc no_sleep_desc = dynamic_desc(make_pos(4.0f, 0.0f, 0.0f), 1.0f, 0.5f, 4);
        no_sleep_desc.motion.allow_sleep = false;
        const rb::RigidBodyHandle no_sleep = mgr.create_rigid_body(no_sleep_desc);
        report.check(!mgr.get_rigid_body(no_sleep).sleep() && !mgr.get_rigid_body(no_sleep).is_sleeping(),
                     "sleep.allow_sleep_false_rejects", "allow_sleep=false 时 sleep() 返回 false 且不休眠");

        // update_sleep：静止计时到 delay 才休眠，运动体不累计
        rb::RigidBodyManager sleep_mgr;
        const rb::RigidBodyHandle quiet = sleep_mgr.create_rigid_body(dynamic_desc(kOrigin, 1.0f, 0.5f, 1));
        rb::DynamicBodyDesc moving_desc = dynamic_desc(make_pos(1.0f, 0.0f, 0.0f), 1.0f, 0.5f, 2);
        moving_desc.velocity.linear = rb::Vec3{ 0.5f, 0.0f, 0.0f };
        const rb::RigidBodyHandle moving = sleep_mgr.create_rigid_body(moving_desc);
        const rb::SleepSettings settings{};
        report.check(sleep_mgr.update_sleep(0.3f, settings), "sleep.update_call_true", "update_sleep 返回 true");
        report.check(!sleep_mgr.get_rigid_body(quiet).is_sleeping() && !sleep_mgr.get_rigid_body(moving).is_sleeping(),
                     "sleep.update_before_delay_stays_awake", "quiet_time=0.3 < delay=0.5 仍清醒");
        report.check(sleep_mgr.update_sleep(0.3f, settings), "sleep.update_second_call", "第二次 update_sleep");
        report.check(sleep_mgr.get_rigid_body(quiet).is_sleeping(), "sleep.update_after_delay_sleeps",
                     "quiet_time=0.6 >= delay 0.5 休眠");
        report.check(!sleep_mgr.get_rigid_body(moving).is_sleeping(), "sleep.update_moving_stays_awake",
                     "|v|=0.5 > 0.02 不累计");
        report.check(sleep_mgr.get_rigid_body(moving).set_velocity(rb::RigidBodyVelocity{}), "sleep.update_stop_moving",
                     "停下运动体");
        sleep_mgr.update_sleep(0.3f, settings);
        report.check(!sleep_mgr.get_rigid_body(moving).is_sleeping(), "sleep.update_stopped_before_delay", "停下后 0.3 < 0.5");
        sleep_mgr.update_sleep(0.3f, settings);
        report.check(sleep_mgr.get_rigid_body(moving).is_sleeping(), "sleep.update_stopped_after_delay",
                     "停下后 0.6 >= 0.5 休眠");

        rb::SleepSettings bad_settings{};
        bad_settings.linear_threshold = -1.0f;
        report.check(!sleep_mgr.update_sleep(0.1f, bad_settings), "sleep.update_negative_threshold_false", "负阈值返回 false");
        rb::SleepSettings bad_delay{};
        bad_delay.delay = -1.0f;
        report.check(!sleep_mgr.update_sleep(0.1f, bad_delay), "sleep.update_negative_delay_false", "负延迟返回 false");

        // step 不唤醒休眠体、不积分休眠体
        rb::RigidBodyManager step_mgr;
        rb::DynamicBodyDesc frozen_desc = dynamic_desc(make_pos(0.0f, 5.0f, 0.0f), 1.0f, 0.5f, 1);
        frozen_desc.start_asleep = true;
        const rb::RigidBodyHandle frozen = step_mgr.create_rigid_body(frozen_desc);
        const rb::RigidBodyPose frozen_pose = step_mgr.get_rigid_body(frozen).get_pose();
        report.check(step_mgr.step(kDt, rb::Vec3{ 0.0f, -9.81f, 0.0f }), "sleep.step_returns_true", "step 返回 true");
        report.check(step_mgr.get_rigid_body(frozen).is_sleeping()
                     && position_max_abs_diff(step_mgr.get_rigid_body(frozen).get_pose().position, frozen_pose.position) <= 0.0
                     && step_mgr.view(rb::RigidBodyType::Dynamic).active_count == 0,
                     "sleep.step_leaves_dormant_untouched", "休眠体不进积分、不自动唤醒、活跃前缀 0");
    }

    void suite_forces_and_impulses(const Reporter& report)
    {
        // 力/力矩累积与一个 tick 的积分
        {
            rb::RigidBodyManager mgr;
            rb::DynamicBodyDesc desc = dynamic_desc(make_pos(1.0f, 0.0f, 0.0f), 2.0f, 1.0f, 5);
            desc.motion.allow_sleep = false;
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(desc);
            rb::RigidBody body = mgr.get_rigid_body(handle);

            report.check(body.add_force(rb::Vec3{ 3.0f, 0.0f, 0.0f }) && body.add_force(rb::Vec3{ 0.0f, 4.0f, 0.0f }),
                         "force.accumulate_calls", "两次 add_force 均返回 true");
            check_within(report, "force.accumulated_vector", "累加结果 (3,4,0)",
                         vec_max_abs_diff(body.get_forces().force, rb::Vec3{ 3.0f, 4.0f, 0.0f }), 1e-7);
            report.check(body.add_torque(rb::Vec3{ 0.0f, 0.0f, 0.8f }), "torque.add_call", "add_torque 返回 true");
            check_within(report, "torque.accumulated_vector", "力矩 (0,0,0.8)",
                         vec_max_abs_diff(body.get_forces().torque, rb::Vec3{ 0.0f, 0.0f, 0.8f }), 1e-7);

            report.check(mgr.integrate_velocities(kDt, kZero), "force.integrate_velocities_true", "integrate_velocities 返回 true");
            const rb::RigidBodyVelocity velocity = body.get_velocity();
            const double dt = static_cast<double>(kDt);
            const rb::Vec3 expected_linear{ static_cast<float>(3.0 / 2.0 * dt), static_cast<float>(4.0 / 2.0 * dt), 0.0f };
            const double linear_error = vec_max_abs_diff(velocity.linear, expected_linear);
            const double angular_error = std::fabs(static_cast<double>(velocity.angular.z()) - (0.8 / 0.8) * dt);
            check_within(report, "force.one_tick_delta_v_1e-5", "Δv = F/m·dt", linear_error, 1e-5);
            check_within(report, "force.one_tick_delta_omega_1e-5", "Δω = I⁻¹τ·dt（球 I=0.8）", angular_error, 1e-5);
            report.check(vec_max_abs_diff(body.get_forces().force, kZero) <= 0.0
                         && vec_max_abs_diff(body.get_forces().torque, kZero) <= 0.0,
                         "force.cleared_after_integration", "速度积分后累积力与力矩清零");

            report.check(body.add_force(rb::Vec3{ 1.0f, 0.0f, 0.0f }) && body.clear_forces()
                         && vec_max_abs_diff(body.get_forces().force, kZero) <= 0.0,
                         "force.clear_forces_zeroes", "clear_forces 清零");
            const rb::RigidBodyVelocity before = body.get_velocity();
            report.check(mgr.integrate_velocities(kDt, kZero) && velocity_max_abs_diff(body.get_velocity(), before) <= 1e-7,
                         "force.cleared_force_no_velocity_change", "仅重力/力为零时速度不变");

            rb::MotionSettings half_gravity{ 0.5f, 0.0f, 0.0f, false };
            report.check(body.set_motion(half_gravity) && body.set_velocity(rb::RigidBodyVelocity{}),
                         "motion.set_gravity_scale", "gravity_scale=0.5");
            report.check(mgr.integrate_velocities(kDt, rb::Vec3{ 0.0f, -9.81f, 0.0f }), "motion.integrate_true",
                         "重力积分返回 true");
            check_within(report, "motion.gravity_scale_half_1e-5", "Δv_y = g·scale·dt = -9.81·0.5·dt",
                         std::fabs(static_cast<double>(body.get_velocity().linear.y()) - (-9.81 * 0.5 * dt)), 1e-5);

            rb::MotionSettings damped{ 0.0f, 0.5f, 0.25f, false };
            report.check(body.set_motion(damped), "motion.set_damping", "线性阻尼 0.5、角阻尼 0.25");
            report.check(body.set_velocity(rb::RigidBodyVelocity{ rb::Vec3{ 10.0f, 0.0f, 0.0f }, rb::Vec3{ 0.0f, 0.0f, 8.0f } }),
                         "motion.set_velocity_for_damping", "初速度 10 与角速度 8");
            mgr.integrate_velocities(kDt, kZero);
            mgr.integrate_velocities(kDt, kZero);
            const double linear_expected = 10.0 / ((1.0 + 0.5 * dt) * (1.0 + 0.5 * dt));
            const double angular_expected = 8.0 / ((1.0 + 0.25 * dt) * (1.0 + 0.25 * dt));
            check_within(report, "motion.linear_damping_oracle", "v /= (1+d·dt) 两步",
                         relative_error(static_cast<double>(body.get_velocity().linear.x()), linear_expected), 1e-5);
            check_within(report, "motion.angular_damping_oracle", "ω /= (1+d·dt) 两步",
                         relative_error(static_cast<double>(body.get_velocity().angular.z()), angular_expected), 1e-5);
        }

        // 冲量、角冲量与偏心冲量
        {
            rb::RigidBodyManager mgr;
            rb::DynamicBodyDesc desc = dynamic_desc(make_pos(1.0f, 0.0f, 0.0f), 2.0f, 1.0f, 6);
            desc.motion.allow_sleep = false;
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(desc);
            rb::RigidBody body = mgr.get_rigid_body(handle);
            report.check(body.apply_impulse(rb::Vec3{ 0.0f, 0.0f, 2.0f }), "impulse.apply_true", "apply_impulse 返回 true");
            check_within(report, "impulse.linear_delta_v", "Δv = J/m = (0,0,1)",
                         vec_max_abs_diff(body.get_velocity().linear, rb::Vec3{ 0.0f, 0.0f, 1.0f }), 1e-6);
            report.check(body.apply_angular_impulse(rb::Vec3{ 0.0f, 0.0f, 1.6f }), "impulse.angular_apply_true",
                         "apply_angular_impulse 返回 true");
            check_within(report, "impulse.angular_delta_omega", "Δω = I⁻¹J = (0,0,2)",
                         vec_max_abs_diff(body.get_velocity().angular, rb::Vec3{ 0.0f, 0.0f, 2.0f }), 1e-5);
            const rb::RigidBodyVelocity stable = body.get_velocity();
            report.check(body.apply_impulse(kZero) && velocity_max_abs_diff(body.get_velocity(), stable) <= 0.0,
                         "impulse.zero_is_noop", "零冲量返回 true 且不改变速度");
        }
        {
            // 偏心冲量：r=(0,1,0)、J=(0,0,1) → r×J=(1,0,0)，Δv=(0,0,0.5)、Δω=(1.25,0,0)
            rb::RigidBodyManager mgr;
            rb::DynamicBodyDesc desc = dynamic_desc(make_pos(1.0f, 0.0f, 0.0f), 2.0f, 1.0f, 7);
            desc.motion.allow_sleep = false;
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(desc);
            rb::RigidBody body = mgr.get_rigid_body(handle);
            const rb::Position point = make_pos(1.0f, 1.0f, 0.0f);
            report.check(body.apply_impulse_at(rb::Vec3{ 0.0f, 0.0f, 1.0f }, point), "impulse.lever_apply_true",
                         "apply_impulse_at 返回 true");
            check_within(report, "impulse.lever_linear_delta", "Δv = J/m = (0,0,0.5)",
                         vec_max_abs_diff(body.get_velocity().linear, rb::Vec3{ 0.0f, 0.0f, 0.5f }), 1e-6);
            check_within(report, "impulse.lever_angular_delta", "Δω = I⁻¹(r×J) = (1.25,0,0)",
                         vec_max_abs_diff(body.get_velocity().angular, rb::Vec3{ 1.25f, 0.0f, 0.0f }), 1e-5);
            check_within(report, "velocity_at.point_oracle", "v + ω×r = (0,0,1.75)",
                         vec_max_abs_diff(body.velocity_at(point), rb::Vec3{ 0.0f, 0.0f, 1.75f }), 1e-5);
        }
        {
            // add_force_at：r=(0,1,0)、F=(1,0,0) → τ=(0,0,-1)
            rb::RigidBodyManager mgr;
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(dynamic_desc(make_pos(1.0f, 0.0f, 0.0f), 2.0f, 1.0f, 8));
            rb::RigidBody body = mgr.get_rigid_body(handle);
            report.check(body.add_force_at(rb::Vec3{ 1.0f, 0.0f, 0.0f }, make_pos(1.0f, 1.0f, 0.0f)),
                         "force.at_point_call", "add_force_at 返回 true");
            const rb::RigidBodyForces forces = body.get_forces();
            check_within(report, "force.at_point_torque_oracle", "τ = (point-pos)×F = (0,0,-1)",
                         vec_max_abs_diff(forces.torque, rb::Vec3{ 0.0f, 0.0f, -1.0f }), 1e-6);
            check_within(report, "force.at_point_force_component", "力分量原样累积 (1,0,0)",
                         vec_max_abs_diff(forces.force, rb::Vec3{ 1.0f, 0.0f, 0.0f }), 1e-6);
        }

        // 质量分布读写
        {
            rb::RigidBodyManager mgr;
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(dynamic_desc(kOrigin, 2.0f, 1.0f, 9));
            rb::RigidBody body = mgr.get_rigid_body(handle);
            rb::MassProperties mass;
            rb::MotionSettings motion;
            report.check(body.get_dynamics(mass, motion), "dynamics.get_true", "get_dynamics 返回 true");
            check_within(report, "dynamics.mass_roundtrip", "质量 2", std::fabs(static_cast<double>(mass.mass) - 2.0), 1e-6);
            const rb::MassProperties box = rb::MassProperties::box(3.0f, rb::Vec3{ 1.0f, 2.0f, 3.0f });
            report.check(body.set_mass(box) && body.get_dynamics(mass, motion), "dynamics.set_mass_true", "set_mass 生效");
            check_within(report, "dynamics.box_inertia_ix", "Ix=13", std::fabs(static_cast<double>(mass.inertia.x()) - 13.0), 1e-5);
            check_within(report, "dynamics.box_inertia_iy", "Iy=10", std::fabs(static_cast<double>(mass.inertia.y()) - 10.0), 1e-5);
            check_within(report, "dynamics.box_inertia_iz", "Iz=5", std::fabs(static_cast<double>(mass.inertia.z()) - 5.0), 1e-5);
        }

        // 力与等效冲量对照：1/2/4 子步，判据 1e-5 m/s
        const float total_time = 1.0f / 30.0f;
        const rb::Vec3 force{ 30.0f, -12.0f, 6.0f };
        const int substep_counts[3] = { 1, 2, 4 };
        const char* force_names[3] = { "force.substeps_1_1e-5", "force.substeps_2_1e-5", "force.substeps_4_1e-5" };
        const char* impulse_names[3] = { "impulse.equivalent_1_substep", "impulse.equivalent_2_substeps", "impulse.equivalent_4_substeps" };
        for (int i = 0; i < 3; ++i)
        {
            const int substeps = substep_counts[i];
            rb::RigidBodyManager mgr;
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 2.0f, 0.5f, 0);
            desc.motion.allow_sleep = false;
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(desc);
            rb::RigidBody body = mgr.get_rigid_body(handle);
            const float dt = total_time / static_cast<float>(substeps);
            for (int substep = 0; substep < substeps; ++substep)
            {
                body.add_force(force);
                mgr.integrate_velocities(dt, kZero);
            }
            const double scale = static_cast<double>(total_time) / 2.0;
            const rb::Vec3 expected{ static_cast<float>(30.0 * scale), static_cast<float>(-12.0 * scale), static_cast<float>(6.0 * scale) };
            check_within(report, force_names[i], "v = F/m·T 解析 oracle", vec_max_abs_diff(body.get_velocity().linear, expected), 1e-5);

            rb::RigidBodyManager impulse_mgr;
            const rb::RigidBodyHandle impulse_handle = impulse_mgr.create_rigid_body(desc);
            rb::RigidBody impulse_body = impulse_mgr.get_rigid_body(impulse_handle);
            impulse_body.apply_impulse(force * total_time);
            check_within(report, impulse_names[i], "J=F·T 一次施加与 N 子步力的线速度差",
                         vec_max_abs_diff(impulse_body.get_velocity().linear, body.get_velocity().linear), 1e-5);
        }
    }

    void suite_kinematic(const Reporter& report)
    {
        {
            rb::RigidBodyManager mgr;
            rb::KinematicBodyDesc desc = kinematic_desc(1.0f, 2.0f, 3.0f, 21);
            desc.velocity.linear = rb::Vec3{ 6.0f, 0.0f, 0.0f };
            desc.velocity.angular = rb::Vec3{ 0.0f, 0.0f, 2.0f };
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(desc);
            rb::RigidBody body = mgr.get_rigid_body(handle);
            report.check(mgr.integrate_poses(kDt), "kinematic.integrate_poses_true", "integrate_poses 返回 true");
            const rb::RigidBodyPose pose = body.get_pose();
            const rb::Position expected_position{ static_cast<float>(1.0 + 6.0 * static_cast<double>(kDt)), 2.0f, 3.0f };
            check_within(report, "kinematic.linear_position_oracle", "x += vx·dt",
                         position_max_abs_diff(pose.position, expected_position), 1e-5);
            const rb::Quat expected_rotation = rb::Quat::from_axis_angle(rb::Vec3{ 0.0f, 0.0f, 1.0f }, 2.0f * kDt);
            check_within(report, "kinematic.rotation_oracle_1e-4", "R = Rz(|ω|·dt)·q0",
                         static_cast<double>(rb::Quat::angle_between(pose.rotation, expected_rotation)), 1e-4);
            check_within(report, "kinematic.velocity_retained", "积分不改写速度列",
                         velocity_max_abs_diff(body.get_velocity(), desc.velocity), 0.0);
        }
        {
            rb::RigidBodyManager mgr;
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(kinematic_desc(0.0f, 0.0f, 0.0f, 22));
            rb::RigidBody body = mgr.get_rigid_body(handle);
            const rb::RigidBodyPose start = body.get_pose();
            const rb::RigidBodyPose target{ make_pos(3.0f, 4.0f, 5.0f),
                                            rb::Quat::from_axis_angle(rb::Vec3{ 0.0f, 1.0f, 0.0f }, 0.9f) };
            report.check(body.move_kinematic(target, kDt), "kinematic.move_call_true", "move_kinematic 返回 true");
            const rb::Vec3 expected_linear = (target.position - start.position) / kDt;
            check_within(report, "kinematic.move_velocity_oracle", "(target-start)/dt",
                         vec_max_abs_diff(body.get_velocity().linear, expected_linear), 1e-4);
            report.check(mgr.integrate_poses(kDt), "kinematic.move_integrate_true", "一步积分返回 true");
            const rb::RigidBodyPose reached = body.get_pose();
            check_within(report, "kinematic.move_reaches_target_position", "一步后位置落在目标",
                         position_max_abs_diff(reached.position, target.position), 1e-3);
            check_within(report, "kinematic.move_reaches_target_rotation_1e-4", "最短弧旋转到目标",
                         static_cast<double>(rb::Quat::angle_between(reached.rotation, target.rotation)), 1e-4);
            report.check(mgr.integrate_poses(kDt), "kinematic.move_second_step_true", "再积分一步返回 true");
            check_within(report, "kinematic.move_velocity_retained_after_step", "后续步保留速度继续前进到 (6,8,10)",
                         position_max_abs_diff(body.get_pose().position, make_pos(6.0f, 8.0f, 10.0f)), 1e-2);

            const rb::RigidBodyVelocity frozen = body.get_velocity();
            report.check(!body.move_kinematic(target, 0.0f) && !body.move_kinematic(target, -1.0f)
                         && velocity_max_abs_diff(body.get_velocity(), frozen) <= 0.0,
                         "kinematic.move_rejects_bad_dt", "dt<=0 拒绝且不改写速度");

            rb::RigidBodyManager dynamic_mgr;
            const rb::RigidBodyHandle dynamic_handle = dynamic_mgr.create_rigid_body(dynamic_desc(kOrigin, 1.0f, 0.5f, 0));
            report.check(!dynamic_mgr.get_rigid_body(dynamic_handle).move_kinematic(target, kDt),
                         "kinematic.move_rejects_dynamic", "动态体调用 move_kinematic 返回 false");
        }
    }

    void suite_long_run_and_numeric(const Reporter& report)
    {
        const double dt = static_cast<double>(kDt);

        // 半隐式欧拉自由落体 600 步：独立双精度 oracle
        {
            rb::RigidBodyManager mgr;
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 2.0f, 0.5f, 0);
            desc.motion.allow_sleep = false;
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(desc);
            const rb::Vec3 gravity{ 0.0f, -9.81f, 0.0f };
            double oracle_v = 0.0;
            double oracle_p = 0.0;
            bool all_true = true;
            for (int step = 0; step < 600; ++step)
            {
                all_true = all_true && mgr.step(kDt, gravity);
                oracle_v += -9.81 * dt;
                oracle_p += oracle_v * dt;
            }
            const rb::RigidBody body = mgr.get_rigid_body(handle);
            report.check(all_true, "long.ballistic_step_true", "600 步 step 均返回 true");
            report.check(!body.is_sleeping(), "long.ballistic_stays_awake", "自由落体不进入休眠");
            check_within(report, "long.ballistic_velocity_1e-3", "半隐式欧拉 v_y vs 双精度 oracle",
                         relative_error(static_cast<double>(body.get_velocity().linear.y()), oracle_v), 1e-3);
            check_within(report, "long.ballistic_position_1e-3", "半隐式欧拉 p_y vs 双精度 oracle",
                         relative_error(static_cast<double>(body.get_position().y()), oracle_p), 1e-3);
        }

        // 10,000 步自由旋转（各向同性）
        {
            rb::RigidBodyManager mgr;
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 2.0f, 0.5f, 0);
            desc.motion.allow_sleep = false;
            desc.velocity.angular = rb::Vec3{ 0.0f, 1.0f, 2.0f };
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(desc);
            double max_norm_error = 0.0;
            bool all_true = true;
            for (int step = 0; step < 10000; ++step)
            {
                all_true = all_true && mgr.step(kDt, kZero);
                const double error = std::fabs(static_cast<double>(mgr.get_rigid_body(handle).get_rotation().length()) - 1.0);
                max_norm_error = nan_aware_max(max_norm_error, error);   // 与自测同一粘滞折叠：NaN 一旦进入即保持
            }
            report.check(all_true, "long.free_spin_step_true", "10,000 步 step 均返回 true");
            check_within(report, "long.free_spin_norm_1e-5", "10,000 步四元数模长最大误差", max_norm_error, 1e-5);
            check_within(report, "long.free_spin_omega_conserved", "各向同性无力矩角速度不变",
                         vec_max_abs_diff(mgr.get_rigid_body(handle).get_velocity().angular, desc.velocity.angular), 1e-4);
            const rb::RigidBody spin_body = mgr.get_rigid_body(handle);
            const rb::Quat spin_rotation = spin_body.get_rotation();
            const rb::Vec3 spin_omega = spin_body.get_velocity().angular;
            bool spin_components_finite = true;
            for (std::size_t i = 0; i < 4; ++i)
            {
                spin_components_finite = spin_components_finite && std::isfinite(static_cast<double>(spin_rotation[i]));
            }
            for (std::size_t i = 0; i < 3; ++i)
            {
                spin_components_finite = spin_components_finite && std::isfinite(static_cast<double>(spin_omega[i]));
            }
            report.check(spin_components_finite, "long.free_spin_components_finite",
                         "终态四元数与角速度逐分量有限（不经 helper 聚合，避免 NaN 被吞）");
        }

        // 10,000 步自由旋转（非球惯量）：角动量相对漂移 1e-3
        {
            rb::RigidBodyManager mgr;
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 2.0f, 0.5f, 0);
            const rb::Vec3 inertia{ 0.2f, 0.35f, 0.6f };
            desc.mass = rb::MassProperties{ 2.0f, inertia };
            desc.motion.allow_sleep = false;
            desc.velocity.angular = rb::Vec3{ 0.6f, 1.2f, 0.9f };
            const rb::RigidBodyHandle handle = mgr.create_rigid_body(desc);
            const auto momentum_of = [&inertia](const rb::RigidBody& body) -> rb::Vec3
            {
                const rb::Quat rotation = body.get_rotation();
                const rb::Vec3 local = rotation.conjugate().rotate(body.get_velocity().angular);
                return rotation.rotate(local * inertia);
            };
            const rb::Vec3 momentum_start = momentum_of(mgr.get_rigid_body(handle));
            const double momentum_norm = static_cast<double>(momentum_start.length());
            double max_norm_error = 0.0;
            double max_drift = 0.0;
            int peak_tick = 0;
            bool all_true = true;
            for (int step = 0; step < 10000; ++step)
            {
                all_true = all_true && mgr.step(kDt, kZero);
                const rb::RigidBody stepped = mgr.get_rigid_body(handle);
                const double error = std::fabs(static_cast<double>(stepped.get_rotation().length()) - 1.0);
                max_norm_error = nan_aware_max(max_norm_error, error);
                const double step_drift = vec_max_abs_diff(momentum_of(stepped), momentum_start) / momentum_norm;
                if (step_drift == step_drift)
                {
                    if (step_drift > max_drift)
                    {
                        max_drift = step_drift;
                        peak_tick = step + 1;
                    }
                }
                else
                {
                    if (peak_tick == 0)
                    {
                        peak_tick = step + 1;   // 首个 NaN tick 作为峰值位置，供 detail 定位
                    }
                    max_drift = nan_aware_max(max_drift, step_drift);   // NaN 粘滞，不被后续有限值覆盖
                }
            }
            const rb::RigidBody body = mgr.get_rigid_body(handle);
            const rb::Vec3 momentum_end = momentum_of(body);
            const double drift = vec_max_abs_diff(momentum_end, momentum_start) / momentum_norm;
            report.check(all_true, "long.anisotropic_step_true", "10,000 步 step 均返回 true");
            check_within(report, "long.anisotropic_norm_1e-5", "10,000 步四元数模长最大误差", max_norm_error, 1e-5);
            check_within(report, "long.angular_momentum_drift_1e-3", "终态（第 10,000 步）世界角动量相对漂移", drift, 1e-3);
            // 逐步最大值与峰值 tick：阈值不放大（仍 1e-3），detail 如实给出与终态的关系，不偷换口径
            const std::string peak_detail = std::string{ "全程逐步最大世界角动量相对漂移；峰值 tick=" }
                + std::to_string(peak_tick) + "；终态漂移=" + fmt_sci(drift) + "；全程最大=" + fmt_sci(max_drift)
                + "；冻结要求（设计 §17.1）原文只写漂移目标未区分终态/全程，本行按全程最大判定";
            report.check(max_drift <= 1e-3, "long.angular_momentum_full_max_1e-3", peak_detail);
            // 角动量与角速度逐分量有限 + 起始模长有限为正：不使用聚合 helper 掩盖 NaN
            bool momentum_components_finite = std::isfinite(momentum_norm) && momentum_norm > 0.0;
            const rb::Quat final_rotation = body.get_rotation();
            const rb::Vec3 final_omega = body.get_velocity().angular;
            for (std::size_t i = 0; i < 3; ++i)
            {
                momentum_components_finite = momentum_components_finite
                    && std::isfinite(momentum_start[i]) && std::isfinite(momentum_end[i]) && std::isfinite(final_omega[i]);
            }
            for (std::size_t i = 0; i < 4; ++i)
            {
                momentum_components_finite = momentum_components_finite && std::isfinite(final_rotation[i]);
            }
            report.check(momentum_components_finite, "long.angular_momentum_components_finite",
                         "起始/终态角动量每个分量、终态角速度与四元数每个分量均有限，起始模长有限为正");
            const double turned = static_cast<double>(rb::Quat::angle_between(body.get_rotation(), rb::Quat{}));
            report.check(turned > 0.1, "long.anisotropic_rotation_advanced",
                         "10,000 步后姿态角=" + fmt_fixed(turned, 3) + " rad");
        }
    }

    void suite_invalid_inputs(const Reporter& report)
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        rb::RigidBodyManager mgr;
        mgr.reserve(4, 4, 8);

        const rb::RigidBodyHandle valid_static = mgr.create_rigid_body(static_desc(0.0f, 0.0f, 0.0f, 1));
        const rb::RigidBodyHandle valid_kinematic = mgr.create_rigid_body(kinematic_desc(0.0f, 0.0f, 0.0f, 2));
        const rb::RigidBodyHandle valid_dynamic = mgr.create_rigid_body(dynamic_desc(kOrigin, 2.0f, 2.0f, 3));
        rb::DynamicBodyDesc asleep_desc = dynamic_desc(kOrigin, 2.0f, 2.0f, 4);
        asleep_desc.start_asleep = true;
        const rb::RigidBodyHandle valid_asleep = mgr.create_rigid_body(asleep_desc);
        report.check(valid_static.is_valid() && valid_kinematic.is_valid() && valid_dynamic.is_valid()
                     && valid_asleep.is_valid() && mgr.get_rigid_body(valid_asleep).is_sleeping(),
                     "invalid.setup_created", "4 个合法刚体（含 1 个初休眠）");

        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.pose.position = make_pos(nan_value, 0.0f, 0.0f);
            expect_create_rejected(report, mgr, desc, "invalid.create_nonfinite_position", "非有限位置");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.pose.rotation = rb::Quat{ 0.0f, 0.0f, 0.0f, 0.0f };
            expect_create_rejected(report, mgr, desc, "invalid.create_zero_rotation", "零四元数不能单位化");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collider = rb::Collider{ rb::SpherePayload{ { rb::Position{}, 0.0f } } };
            expect_create_rejected(report, mgr, desc, "invalid.create_sphere_zero_radius", "球半径 0");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collider = rb::Collider{ rb::SpherePayload{ { rb::Position{}, nan_value } } };
            expect_create_rejected(report, mgr, desc, "invalid.create_sphere_nan_radius", "球半径 NaN");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collider = rb::Collider{ rb::SpherePayload{ { make_pos(nan_value, 0.0f, 0.0f), 1.0f } } };
            expect_create_rejected(report, mgr, desc, "invalid.create_sphere_nan_center", "球心 NaN");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collider = rb::Collider{ rb::BoxPayload{ { rb::Position{}, rb::Quat{}, rb::Vec3{ -1.0f, 1.0f, 1.0f } } } };
            expect_create_rejected(report, mgr, desc, "invalid.create_box_negative_half_extent", "盒半尺寸含负值");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collider = rb::Collider{ rb::BoxPayload{ { rb::Position{}, rb::Quat{ 0.0f, 0.0f, 0.0f, 2.0f },
                                                            rb::Vec3{ 1.0f, 2.0f, 3.0f } } } };
            expect_create_rejected(report, mgr, desc, "invalid.create_box_nonunit_orientation", "盒朝向非单位（|len²-1| >= 1e-4）");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collider = rb::Collider{ rb::CapsulePayload{ { rb::Position{}, make_pos(0.0f, 1.0f, 0.0f) }, 0.0f } };
            expect_create_rejected(report, mgr, desc, "invalid.create_capsule_zero_radius", "胶囊半径 0");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collider = rb::Collider{ rb::ConvexHullPayload{ std::span<const rb::Position>{} } };
            expect_create_rejected(report, mgr, desc, "invalid.create_hull_too_few_vertices", "凸包顶点 < 4");
        }
        {
            const rb::Position vertices[3] = { rb::Position{ 0.0f, 0.0f, 0.0f }, rb::Position{ 1.0f, 0.0f, 0.0f },
                                               rb::Position{ 0.0f, 1.0f, 0.0f } };
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collider = rb::Collider{ rb::TriangleMeshPayload{ std::span<const rb::Position>{ vertices, 3 },
                                                                   std::span<const std::uint32_t>{} } };
            expect_create_rejected(report, mgr, desc, "invalid.create_mesh_empty_indices", "三角网格索引为空");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collider = rb::Collider{ rb::HeightfieldPayload{ rb::Position{}, 1u, 4u, 1.0f, 1.0f,
                                                                  std::span<const float>{} } };
            expect_create_rejected(report, mgr, desc, "invalid.create_heightfield_rows_lt_2", "高度场 rows < 2");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collision.restitution = 1.5f;
            expect_create_rejected(report, mgr, desc, "invalid.create_restitution_gt_one", "恢复系数 > 1");
        }
        {
            rb::StaticBodyDesc desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            desc.collision.friction = -1.0f;
            expect_create_rejected(report, mgr, desc, "invalid.create_negative_friction", "摩擦系数为负");
        }
        {
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 0.0f, 2.0f, 0);
            expect_create_rejected(report, mgr, desc, "invalid.create_zero_mass", "质量为 0");
        }
        {
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, nan_value, 2.0f, 0);
            expect_create_rejected(report, mgr, desc, "invalid.create_nan_mass", "质量 NaN");
        }
        {
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 2.0f, 2.0f, 0);
            desc.mass.inertia = rb::Vec3{ 0.0f, 0.5f, 0.5f };
            expect_create_rejected(report, mgr, desc, "invalid.create_zero_inertia_axis", "主惯量含 0");
        }
        {
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 2.0f, 2.0f, 0);
            desc.motion.gravity_scale = nan_value;
            expect_create_rejected(report, mgr, desc, "invalid.create_nan_gravity_scale", "重力系数 NaN");
        }
        {
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 2.0f, 2.0f, 0);
            desc.motion.linear_damping = -1.0f;
            expect_create_rejected(report, mgr, desc, "invalid.create_negative_linear_damping", "线性阻尼为负");
        }
        {
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 2.0f, 2.0f, 0);
            desc.start_asleep = true;
            desc.motion.allow_sleep = false;
            expect_create_rejected(report, mgr, desc, "invalid.create_asleep_without_allow_sleep", "初始休眠但 allow_sleep=false");
        }
        {
            rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 2.0f, 2.0f, 0);
            desc.start_asleep = true;
            desc.velocity.linear = rb::Vec3{ 0.1f, 0.0f, 0.0f };
            expect_create_rejected(report, mgr, desc, "invalid.create_asleep_with_velocity", "初始休眠但速度非零");
        }
        {
            rb::KinematicBodyDesc desc = kinematic_desc(0.0f, 0.0f, 0.0f, 0);
            desc.velocity.linear = rb::Vec3{ nan_value, 0.0f, 0.0f };
            expect_create_rejected(report, mgr, desc, "invalid.create_kinematic_nan_velocity", "运动学速度 NaN");
        }
        report.check(mgr.size() == 4, "invalid.create_rejections_keep_size", "size=" + std::to_string(mgr.size()));
        const rb::RigidBodyHandle after_valid = mgr.create_rigid_body(static_desc(1.0f, 1.0f, 1.0f, 99));
        report.check(after_valid.is_valid() && mgr.size() == 5, "invalid.manager_still_usable",
                     "拒绝非法输入后管理器仍可创建合法刚体");
        mgr.destroy_rigid_body(after_valid);

        // 已存在刚体的非法写入：保持原状态
        {
            rb::RigidBody dynamic_body = mgr.get_rigid_body(valid_dynamic);
            report.check(dynamic_body.set_velocity(rb::RigidBodyVelocity{ rb::Vec3{ 1.0f, 0.0f, 0.0f }, rb::Vec3{ 0.0f, 1.0f, 0.0f } }),
                         "invalid.setup_velocity", "为非法写入测试设置初速度");
            const rb::RigidBodyPose pose_before = dynamic_body.get_pose();
            const rb::RigidBodyVelocity velocity_before = dynamic_body.get_velocity();
            rb::MassProperties mass_before;
            rb::MotionSettings motion_before;
            report.check(dynamic_body.get_dynamics(mass_before, motion_before), "invalid.setup_dynamics_snapshot",
                         "非法写入测试前取质量/运动快照成功");
            const rb::Collider collider_before = dynamic_body.get_collider();
            const rb::CollisionProperties collision_before = dynamic_body.get_collision();

            rb::RigidBodyVelocity bad_velocity = velocity_before;
            bad_velocity.linear = rb::Vec3{ nan_value, 0.0f, 0.0f };
            report.check(!dynamic_body.set_velocity(bad_velocity)
                         && velocity_max_abs_diff(dynamic_body.get_velocity(), velocity_before) <= 0.0,
                         "invalid.set_velocity_nan_keeps_state", "非有限速度被拒绝且速度不变");
            rb::RigidBodyPose bad_pose = pose_before;
            bad_pose.position = make_pos(0.0f, nan_value, 0.0f);
            report.check(!dynamic_body.set_pose(bad_pose) && pose_max_abs_diff(dynamic_body.get_pose(), pose_before) <= 0.0,
                         "invalid.set_pose_nan_keeps_state", "非有限位姿被拒绝且位姿不变");
            bad_pose = pose_before;
            bad_pose.rotation = rb::Quat{ 0.0f, 0.0f, 0.0f, 0.0f };
            report.check(!dynamic_body.set_pose(bad_pose) && pose_max_abs_diff(dynamic_body.get_pose(), pose_before) <= 0.0,
                         "invalid.set_pose_zero_rotation_keeps_state", "零旋转被拒绝且位姿不变");
            report.check(!dynamic_body.set_position(make_pos(nan_value, 0.0f, 0.0f))
                         && !dynamic_body.set_rotation(rb::Quat{ 0.0f, 0.0f, 0.0f, 0.0f })
                         && pose_max_abs_diff(dynamic_body.get_pose(), pose_before) <= 0.0,
                         "invalid.set_position_rotation_rejected", "单字段非法写入被拒绝且位姿不变");

            const rb::MassProperties bad_mass{ 0.0f, rb::Vec3{ 0.5f, 0.5f, 0.5f } };
            rb::MassProperties mass_after;
            rb::MotionSettings motion_after;
            report.check(!dynamic_body.set_mass(bad_mass) && dynamic_body.get_dynamics(mass_after, motion_after)
                         && std::fabs(static_cast<double>(mass_after.mass) - static_cast<double>(mass_before.mass)) <= 0.0,
                         "invalid.set_mass_zero_keeps_state", "零质量被拒绝且质量不变");
            rb::MotionSettings bad_motion = motion_before;
            bad_motion.linear_damping = -1.0f;
            report.check(!dynamic_body.set_motion(bad_motion) && dynamic_body.get_dynamics(mass_after, motion_after)
                         && std::fabs(static_cast<double>(motion_after.linear_damping) - static_cast<double>(motion_before.linear_damping)) <= 0.0,
                         "invalid.set_motion_keeps_state", "负阻尼被拒绝且运动参数不变");

            report.check(!dynamic_body.set_collider(rb::Collider{ rb::SpherePayload{ { rb::Position{}, 0.0f } } }),
                         "invalid.set_collider_rejected", "零半径球被拒绝");
            const rb::Collider collider_after = dynamic_body.get_collider();
            const bool collider_kept = collider_after.shape() == collider_before.shape()
                && collider_after.get_if<rb::CollisionShape::Sphere>() != nullptr
                && collider_before.get_if<rb::CollisionShape::Sphere>() != nullptr
                && collider_after.get_if<rb::CollisionShape::Sphere>()->radius
                    == collider_before.get_if<rb::CollisionShape::Sphere>()->radius;
            report.check(collider_kept, "invalid.set_collider_keeps_state", "碰撞体保持原形状与半径");
            rb::CollisionProperties bad_collision = collision_before;
            bad_collision.restitution = 2.0f;
            report.check(!dynamic_body.set_collision(bad_collision), "invalid.set_collision_rejected",
                         "恢复系数 2 被拒绝");

            report.check(!dynamic_body.add_force(rb::Vec3{ nan_value, 0.0f, 0.0f })
                         && vec_max_abs_diff(dynamic_body.get_forces().force, kZero) <= 0.0,
                         "invalid.add_force_nan_keeps_state", "非有限外力被拒绝且累积力不变");
            report.check(!dynamic_body.add_torque(rb::Vec3{ 0.0f, nan_value, 0.0f }), "invalid.add_torque_nan_rejected",
                         "非有限力矩被拒绝");
            report.check(!dynamic_body.add_force_at(rb::Vec3{ 1.0f, 0.0f, 0.0f }, make_pos(nan_value, 0.0f, 0.0f)),
                         "invalid.add_force_at_nan_point_rejected", "非有限作用点被拒绝");
            report.check(!dynamic_body.apply_impulse(rb::Vec3{ nan_value, 0.0f, 0.0f })
                         && velocity_max_abs_diff(dynamic_body.get_velocity(), velocity_before) <= 0.0,
                         "invalid.apply_impulse_nan_keeps_state", "非有限冲量被拒绝且速度不变");
            report.check(!dynamic_body.apply_impulse_at(rb::Vec3{ nan_value, 0.0f, 0.0f }, make_pos(0.0f, 1.0f, 0.0f))
                         && !dynamic_body.apply_angular_impulse(rb::Vec3{ 0.0f, 0.0f, nan_value }),
                         "invalid.impulse_at_and_angular_nan_rejected", "非有限偏心/角冲量被拒绝");
        }

        // 静态与运动学刚体拒绝动态专属操作
        {
            rb::RigidBody static_body = mgr.get_rigid_body(valid_static);
            rb::MassProperties tmp_mass;
            rb::MotionSettings tmp_motion;
            report.check(!static_body.set_velocity(rb::RigidBodyVelocity{}) && !static_body.add_force(rb::Vec3{ 1.0f, 0.0f, 0.0f })
                         && !static_body.apply_impulse(rb::Vec3{ 1.0f, 0.0f, 0.0f }) && !static_body.clear_forces()
                         && !static_body.wake_up() && !static_body.sleep() && !static_body.get_dynamics(tmp_mass, tmp_motion)
                         && !static_body.set_mass(rb::MassProperties{}) && !static_body.set_motion(rb::MotionSettings{}),
                         "invalid.static_rejects_dynamic_only_ops", "静态刚体拒绝全部动态专属操作");

            rb::RigidBody kinematic_body = mgr.get_rigid_body(valid_kinematic);
            report.check(!kinematic_body.get_dynamics(tmp_mass, tmp_motion) && !kinematic_body.add_force(rb::Vec3{ 1.0f, 0.0f, 0.0f })
                         && !kinematic_body.apply_impulse(rb::Vec3{ 1.0f, 0.0f, 0.0f })
                         && !kinematic_body.apply_angular_impulse(rb::Vec3{ 0.0f, 1.0f, 0.0f })
                         && !kinematic_body.set_mass(rb::MassProperties{}),
                         "invalid.kinematic_rejects_dynamic_only_ops", "运动学刚体拒绝动态专属操作");
        }

        // 阶段调用的非法参数：不改状态
        {
            rb::RigidBodyManager phase_mgr;
            rb::DynamicBodyDesc phase_desc = dynamic_desc(kOrigin, 2.0f, 0.5f, 0);
            phase_desc.motion.allow_sleep = false;
            phase_desc.velocity.linear = rb::Vec3{ 1.0f, 0.0f, 0.0f };
            const rb::RigidBodyHandle phase_handle = phase_mgr.create_rigid_body(phase_desc);
            const rb::RigidBody phase_body = phase_mgr.get_rigid_body(phase_handle);
            const rb::RigidBodyPose phase_pose_before = phase_body.get_pose();
            const rb::RigidBodyVelocity phase_velocity_before = phase_body.get_velocity();
            const bool rejected = !phase_mgr.integrate_velocities(0.0f, kZero)
                && !phase_mgr.integrate_velocities(-1.0f, kZero)
                && !phase_mgr.integrate_velocities(nan_value, kZero)
                && !phase_mgr.integrate_velocities(kDt, rb::Vec3{ nan_value, 0.0f, 0.0f })
                && !phase_mgr.integrate_velocities(kDt, kZero, 1, 1)
                && !phase_mgr.integrate_velocities(kDt, kZero, 2, 0)
                && !phase_mgr.integrate_poses(0.0f)
                && !phase_mgr.integrate_poses(nan_value)
                && !phase_mgr.integrate_poses(kDt, rb::RigidBodyType::Static, 0, 1)
                && !phase_mgr.integrate_poses(kDt, rb::RigidBodyType::Dynamic, 0, 2)
                && !phase_mgr.update_sleep(-1.0f);
            report.check(rejected && velocity_max_abs_diff(phase_body.get_velocity(), phase_velocity_before) <= 0.0
                         && pose_max_abs_diff(phase_body.get_pose(), phase_pose_before) <= 0.0,
                         "invalid.phase_calls_rejected_unchanged", "非法 dt/重力/范围/类型全部返回 false 且状态不变");
        }

        // reset 非法输入与无效句柄
        {
            rb::StaticBodyDesc bad_reset_desc = static_desc(0.0f, 0.0f, 0.0f, 0);
            bad_reset_desc.collider = rb::Collider{ rb::SpherePayload{ { rb::Position{}, 0.0f } } };
            const rb::RigidBody dynamic_body = mgr.get_rigid_body(valid_dynamic);
            const rb::RigidBodyType type_before = dynamic_body.type();
            const std::uint64_t data_before = dynamic_body.get_user_data();
            report.check(!mgr.reset_rigid_body(valid_dynamic, bad_reset_desc) && mgr.contains(valid_dynamic)
                         && dynamic_body.type() == type_before && dynamic_body.get_user_data() == data_before,
                         "invalid.reset_rejected_keeps_body", "非法描述符 reset 被拒绝且刚体保持原状态");
            report.check(!mgr.reset_rigid_body(rb::RigidBodyHandle{}, static_desc(0.0f, 0.0f, 0.0f, 0)),
                         "invalid.reset_invalid_handle_false", "无效句柄 reset 返回 false");
            report.check(!mgr.destroy_rigid_body(rb::RigidBodyHandle{}), "invalid.destroy_invalid_handle_false",
                         "无效句柄 destroy 返回 false");
        }

        // 跨池 reset 保留句柄（独立管理器，避免影响上面的快照检查）
        {
            rb::RigidBodyManager exchange;
            exchange.reserve(2, 2, 2);
            const rb::RigidBodyHandle handle = exchange.create_rigid_body(dynamic_desc(kOrigin, 1.0f, 0.5f, 55));
            const rb::RigidBodyHandle copy_of_handle = handle;
            report.check(exchange.reset_rigid_body(handle, static_desc(1.0f, 0.0f, 0.0f, 66)) && exchange.contains(copy_of_handle)
                         && exchange.get_rigid_body(handle).type() == rb::RigidBodyType::Static
                         && exchange.get_rigid_body(handle).get_user_data() == 66
                         && exchange.size() == 1 && exchange.view(rb::RigidBodyType::Dynamic).handles.empty()
                         && exchange.view(rb::RigidBodyType::Static).handles.size() == 1,
                         "reset.dynamic_to_static_keeps_handle", "跨池 reset 保留句柄并把行移出动态池");
            report.check(!exchange.get_rigid_body(handle).add_force(rb::Vec3{ 1.0f, 0.0f, 0.0f })
                         && !exchange.get_rigid_body(handle).set_velocity(rb::RigidBodyVelocity{}),
                         "reset.static_after_reset_rejects_dynamic_ops", "转静态后不再接受动态操作");
            report.check(exchange.reset_rigid_body(handle, kinematic_desc(0.0f, 1.0f, 0.0f, 77))
                         && exchange.get_rigid_body(handle).type() == rb::RigidBodyType::Kinematic
                         && exchange.view(rb::RigidBodyType::Static).handles.empty()
                         && exchange.view(rb::RigidBodyType::Kinematic).handles.size() == 1,
                         "reset.static_to_kinematic", "静态 → 运动学");
            report.check(exchange.reset_rigid_body(copy_of_handle, dynamic_desc(kOrigin, 3.0f, 0.25f, 88))
                         && exchange.get_rigid_body(handle).type() == rb::RigidBodyType::Dynamic
                         && exchange.view(rb::RigidBodyType::Dynamic).active_count == 1
                         && !exchange.contains(rb::RigidBodyHandle{}) ,
                         "reset.kinematic_to_dynamic_awake", "运动学 → 动态（清醒进入活跃前缀）");
        }
    }

    void suite_two_managers(const Reporter& report)
    {
        rb::RigidBodyManager first;
        rb::RigidBodyManager second;
        first.reserve(4, 4, 4);
        second.reserve(4, 4, 4);

        std::vector<std::uint64_t> ids;
        ids.reserve(16);
        std::vector<rb::RigidBodyHandle> first_handles;
        first_handles.reserve(8);
        for (int i = 0; i < 8; ++i)
        {
            const rb::RigidBodyHandle handle = first.create_rigid_body(
                dynamic_desc(make_pos(static_cast<float>(i), 0.0f, 0.0f), 1.0f, 0.5f, static_cast<std::uint64_t>(i)));
            first_handles.push_back(handle);
            ids.push_back(handle.get_id());
        }
        for (int i = 0; i < 8; ++i)
        {
            const rb::RigidBodyHandle handle = second.create_rigid_body(
                dynamic_desc(make_pos(static_cast<float>(i), 0.0f, 0.0f), 1.0f, 0.5f, static_cast<std::uint64_t>(100 + i)));
            ids.push_back(handle.get_id());
        }
        std::sort(ids.begin(), ids.end());
        bool all_unique = true;
        for (std::size_t i = 1; i < ids.size(); ++i)
        {
            all_unique = all_unique && ids[i] != ids[i - 1];
        }
        report.check(all_unique, "managers.handles_distinct_across", "16 个句柄编号互不相同（代号跨管理器分配）");

        const rb::RigidBodyHandle foreign = first_handles[0];
        report.check(!second.contains(foreign) && second.size() == 8, "managers.foreign_handle_not_contained",
                     "B 不认 A 的句柄");
        report.check(!first.contains(rb::RigidBodyHandle{}), "managers.invalid_handle_not_contained", "无效句柄不在任何管理器");
        rb::RigidBody foreign_proxy = second.get_rigid_body(foreign);
        report.check(!foreign_proxy.is_alive() && foreign_proxy.type() == rb::RigidBodyType::Count
                     && !foreign_proxy.set_user_data(123) && !second.destroy_rigid_body(foreign)
                     && !second.reset_rigid_body(foreign, static_desc(0.0f, 0.0f, 0.0f, 0)),
                     "managers.foreign_handle_ops_rejected", "跨管理器句柄读写、销毁与 reset 全部失败");
        report.check(second.size() == 8 && first.size() == 8 && first.get_rigid_body(foreign).get_user_data() == 0
                     && first.contains(foreign),
                     "managers.foreign_ops_leave_both_untouched", "两侧尺寸与数据不变");
        second.clear();
        report.check(second.size() == 0 && first.size() == 8 && first.contains(foreign), "managers.clear_isolated",
                     "B.clear() 不影响 A");
        first.clear();
        report.check(first.size() == 0 && !first.contains(foreign), "managers.clear_drops_own", "A.clear() 后旧句柄失效");
    }

    // ---- P00 补充回归：交换行同步所有列、跨管理器批量写入 ----
    // 已有套件已覆盖的项（不同管理器的活句柄逐操作拒绝、1/2/4 子步等价力消费、跨池 reset 类型迁移）不重复。

    struct ColumnSnapshot
    {
        rb::RigidBodyPose          pose{};
        rb::RigidBodyVelocity      velocity{};
        rb::CollisionProperties    collision{};
        float                      radius    = -1.0f;
        std::uint64_t              user_data = 0;
    };

    ColumnSnapshot snapshot_from_body(const rb::RigidBody& body)
    {
        ColumnSnapshot snapshot;
        snapshot.pose = body.get_pose();
        snapshot.velocity = body.get_velocity();
        snapshot.collision = body.get_collision();
        const rb::Collider collider = body.get_collider();
        const rb::SpherePayload* sphere = collider.get_if<rb::CollisionShape::Sphere>();
        snapshot.radius = sphere != nullptr ? sphere->radius : -1.0f;
        snapshot.user_data = body.get_user_data();
        return snapshot;
    }

    ColumnSnapshot snapshot_from_dynamic_desc(const rb::DynamicBodyDesc& desc)
    {
        ColumnSnapshot snapshot;
        snapshot.pose = desc.pose;
        snapshot.velocity = desc.velocity;
        snapshot.collision = desc.collision;
        const rb::SpherePayload* sphere = desc.collider.get_if<rb::CollisionShape::Sphere>();
        snapshot.radius = sphere != nullptr ? sphere->radius : -1.0f;
        snapshot.user_data = desc.user_data;
        return snapshot;
    }

    bool collision_equal(const rb::CollisionProperties& actual, const rb::CollisionProperties& expected) noexcept
    {
        return actual.friction == expected.friction && actual.restitution == expected.restitution
            && actual.layer == expected.layer && actual.mask == expected.mask && actual.sensor == expected.sensor;
    }

    rb::DynamicBodyDesc rich_dynamic_desc(float px, float py, float pz, const rb::Quat& rotation,
                                          const rb::Vec3& linear, const rb::Vec3& angular, float mass, float radius,
                                          float friction, float restitution, std::uint32_t layer, std::uint32_t mask,
                                          std::uint64_t user_data)
    {
        rb::DynamicBodyDesc desc;
        desc.pose.position = make_pos(px, py, pz);
        desc.pose.rotation = rotation;
        desc.velocity.linear = linear;
        desc.velocity.angular = angular;
        desc.collider = rb::Collider{ rb::SpherePayload{ { rb::Position{}, radius } } };
        desc.collision.friction = friction;
        desc.collision.restitution = restitution;
        desc.collision.layer = layer;
        desc.collision.mask = mask;
        desc.mass = rb::MassProperties::sphere(mass, radius);
        desc.user_data = user_data;
        return desc;
    }

    // 位置按位相等；旋转由实现单位化（`try_normalize`）可能改末位，用独立角度差 1e-5 比对，
    // 不同轴的 0.35/0.70/1.05 rad 旋转差远大于该容差，列错位仍可判别
    bool pose_match(const rb::RigidBodyPose& actual, const rb::RigidBodyPose& expected) noexcept
    {
        return position_max_abs_diff(actual.position, expected.position) <= 0.0
            && std::fabs(static_cast<double>(rb::Quat::angle_between(actual.rotation, expected.rotation))) <= 1e-5;
    }

    std::string describe_columns(const ColumnSnapshot& s)
    {
        return "ud=" + std::to_string(s.user_data)
            + " p=(" + fmt_fixed(static_cast<double>(s.pose.position[0]), 3) + ","
            + fmt_fixed(static_cast<double>(s.pose.position[1]), 3) + ","
            + fmt_fixed(static_cast<double>(s.pose.position[2]), 3) + ")"
            + " v=(" + fmt_fixed(static_cast<double>(s.velocity.linear[0]), 3) + ","
            + fmt_fixed(static_cast<double>(s.velocity.linear[1]), 3) + ","
            + fmt_fixed(static_cast<double>(s.velocity.linear[2]), 3) + ")"
            + " r=" + fmt_fixed(static_cast<double>(s.radius), 3)
            + " f=" + fmt_fixed(static_cast<double>(s.collision.friction), 3)
            + " e=" + fmt_fixed(static_cast<double>(s.collision.restitution), 3)
            + " l=" + std::to_string(s.collision.layer)
            + " m=" + std::to_string(s.collision.mask);
    }

    void suite_p00_gaps(const Reporter& report)
    {
        const rb::Quat rot_y = rb::Quat::from_axis_angle(rb::Vec3{ 0.0f, 1.0f, 0.0f }, 0.35f);
        const rb::Quat rot_x = rb::Quat::from_axis_angle(rb::Vec3{ 1.0f, 0.0f, 0.0f }, 0.70f);
        const rb::Quat rot_z = rb::Quat::from_axis_angle(rb::Vec3{ 0.0f, 0.0f, 1.0f }, 1.05f);

        // 1) 动态池销毁首行：末行交换进空位，视图列与按值代理都必须仍是各自句柄的数据
        {
            rb::RigidBodyManager mgr;
            mgr.reserve(0, 0, 4);
            const rb::DynamicBodyDesc desc_a = rich_dynamic_desc(
                1.0f, 2.0f, 3.0f, rot_y, rb::Vec3{ 1.0f, -2.0f, 3.0f }, rb::Vec3{ 0.5f, -0.25f, 0.125f },
                2.0f, 0.11f, 0.10f, 0.20f, 2u, 0xFFu, 0x1111ull);
            const rb::DynamicBodyDesc desc_b = rich_dynamic_desc(
                -4.0f, 5.0f, 6.0f, rot_x, rb::Vec3{ -0.5f, 0.25f, 1.5f }, rb::Vec3{ 0.75f, 0.125f, -0.5f },
                2.0f, 0.22f, 0.30f, 0.40f, 3u, 0x7Fu, 0x2222ull);
            const rb::DynamicBodyDesc desc_c = rich_dynamic_desc(
                7.0f, -8.0f, -9.0f, rot_z, rb::Vec3{ 2.5f, 1.25f, -0.75f }, rb::Vec3{ -0.125f, 0.5f, 1.0f },
                4.0f, 0.33f, 0.50f, 0.60f, 4u, 0x3Fu, 0x3333ull);
            const rb::RigidBodyHandle a = mgr.create_rigid_body(desc_a);
            const rb::RigidBodyHandle b = mgr.create_rigid_body(desc_b);
            const rb::RigidBodyHandle c = mgr.create_rigid_body(desc_c);
            const ColumnSnapshot expected_b = snapshot_from_dynamic_desc(desc_b);
            const ColumnSnapshot expected_c = snapshot_from_dynamic_desc(desc_c);

            const bool setup_ok = a.is_valid() && b.is_valid() && c.is_valid() && mgr.size() == 3
                && mgr.destroy_rigid_body(a) && mgr.size() == 2 && !mgr.contains(a)
                && mgr.contains(b) && mgr.contains(c);
            const rb::RigidBodyView view = mgr.view(rb::RigidBodyType::Dynamic);
            bool handles_ok = setup_ok && view.handles.size() == 2 && view.poses.size() == 2
                && view.velocities.size() == 2 && view.colliders.size() == 2 && view.collisions.size() == 2
                && view.user_data.size() == 2 && view.active_count == 2 && view.handles[0] != view.handles[1];
            for (std::size_t i = 0; handles_ok && i < view.handles.size(); ++i)
            {
                handles_ok = view.handles[i] == b || view.handles[i] == c;
            }
            report.check(handles_ok, "p00.columns.swap_destroy_view_handles",
                         "销毁首行动态体后：size=2、视图两行句柄集合={B,C} 且列长度一致、活跃前缀=2");

            bool pose_ok = handles_ok;
            bool velocity_ok = handles_ok;
            bool collider_ok = handles_ok;
            bool user_ok = handles_ok;
            std::string pose_detail;
            std::string velocity_detail;
            std::string collider_detail;
            std::string user_detail;
            for (std::size_t i = 0; handles_ok && i < view.handles.size(); ++i)
            {
                const rb::RigidBodyHandle handle = view.handles[i];
                const ColumnSnapshot expected = handle == b ? expected_b : expected_c;
                const ColumnSnapshot proxy = snapshot_from_body(mgr.get_rigid_body(handle));
                const rb::SpherePayload* sphere = view.colliders[i].get_if<rb::CollisionShape::Sphere>();

                const bool row_pose = pose_match(view.poses[i], expected.pose)
                    && pose_match(proxy.pose, expected.pose);
                const bool row_velocity = velocity_max_abs_diff(view.velocities[i], expected.velocity) <= 0.0
                    && velocity_max_abs_diff(proxy.velocity, expected.velocity) <= 0.0;
                const bool row_collider = sphere != nullptr && sphere->radius == expected.radius
                    && collision_equal(view.collisions[i], expected.collision)
                    && proxy.radius == expected.radius && collision_equal(proxy.collision, expected.collision);
                const bool row_user = view.user_data[i] == expected.user_data && proxy.user_data == expected.user_data;

                pose_ok = pose_ok && row_pose;
                velocity_ok = velocity_ok && row_velocity;
                collider_ok = collider_ok && row_collider;
                user_ok = user_ok && row_user;
                if (!row_pose) pose_detail = "row=" + std::to_string(i) + " " + describe_columns(proxy) + " vs " + describe_columns(expected);
                if (!row_velocity) velocity_detail = "row=" + std::to_string(i) + " " + describe_columns(proxy) + " vs " + describe_columns(expected);
                if (!row_collider) collider_detail = "row=" + std::to_string(i) + " " + describe_columns(proxy) + " vs " + describe_columns(expected);
                if (!row_user) user_detail = "row=" + std::to_string(i) + " " + describe_columns(proxy) + " vs " + describe_columns(expected);
            }
            report.check(pose_ok, "p00.columns.swap_destroy_pose_rotation",
                         "交换后两行的视图 poses 列与代理位姿/旋转各自等于创建值" + (pose_ok ? std::string{} : "；" + pose_detail));
            report.check(velocity_ok, "p00.columns.swap_destroy_velocity",
                         "交换后两行的视图 velocities 列与代理速度各自等于创建值" + (velocity_ok ? std::string{} : "；" + velocity_detail));
            report.check(collider_ok, "p00.columns.swap_destroy_collider_collision",
                         "交换后两行的碰撞体半径与碰撞属性（摩擦/恢复/层/掩码/传感器）各自等于创建值" + (collider_ok ? std::string{} : "；" + collider_detail));
            report.check(user_ok, "p00.columns.swap_destroy_user_data",
                         "交换后两行的 user_data 列与代理各自等于创建值" + (user_ok ? std::string{} : "；" + user_detail));

            // solver_view 的行序不是契约：按句柄定位行，核对每行的姿态/速度/逆质量（质量 2→0.5、4→0.25）
            const rb::SolverView solver = mgr.solver_view();
            bool solver_ok = solver.handles.size() == 2 && solver.poses.size() == 2
                && solver.inverse_masses.size() == 2 && solver.velocities.size() == 2;
            std::string solver_detail;
            for (std::size_t i = 0; solver_ok && i < solver.handles.size(); ++i)
            {
                const rb::RigidBodyHandle handle = solver.handles[i];
                if (handle != b && handle != c)
                {
                    solver_ok = false;
                    solver_detail = "未知句柄";
                    break;
                }
                const ColumnSnapshot expected = handle == b ? expected_b : expected_c;
                const double expected_inverse_mass = handle == b ? 0.5 : 0.25;
                const bool row_ok = pose_match(solver.poses[i], expected.pose)
                    && velocity_max_abs_diff(solver.velocities[i], expected.velocity) <= 0.0
                    && std::fabs(static_cast<double>(solver.inverse_masses[i].mass) - expected_inverse_mass) <= 1e-6;
                if (!row_ok)
                {
                    solver_ok = false;
                    solver_detail = "row=" + std::to_string(i) + " inv_m="
                        + fmt_sci(static_cast<double>(solver.inverse_masses[i].mass))
                        + " expected_inv_m=" + fmt_sci(expected_inverse_mass);
                }
            }
            report.check(solver_ok, "p00.columns.solver_view_rows_after_swap",
                         "交换后 solver_view 每行按句柄对应姿态/速度/逆质量（1/2 与 1/4），不依赖行序"
                             + (solver_ok ? std::string{} : "；" + solver_detail));
        }

        // 2) 跨池 reset：源动态池末行交换进槽 0，两池幸存行与目标行全部列同步
        {
            rb::RigidBodyManager mgr;
            mgr.reserve(0, 0, 4);
            const rb::DynamicBodyDesc desc_0 = rich_dynamic_desc(
                -1.0f, 0.5f, 2.0f, rot_y, rb::Vec3{ 0.25f, 0.0f, -0.5f }, rb::Vec3{ 0.1f, 0.2f, 0.3f },
                2.0f, 0.15f, 0.20f, 0.10f, 1u, 0x0Fu, 101ull);
            const rb::DynamicBodyDesc desc_1 = rich_dynamic_desc(
                2.0f, -1.5f, 0.25f, rot_x, rb::Vec3{ -1.0f, 0.5f, 0.75f }, rb::Vec3{ -0.4f, 0.05f, 0.6f },
                3.0f, 0.25f, 0.35f, 0.30f, 2u, 0x1Fu, 102ull);
            const rb::DynamicBodyDesc desc_2 = rich_dynamic_desc(
                4.0f, 3.0f, -2.5f, rot_z, rb::Vec3{ 1.5f, -0.25f, 0.5f }, rb::Vec3{ 0.9f, -0.1f, 0.2f },
                4.0f, 0.35f, 0.45f, 0.50f, 3u, 0x3Fu, 103ull);
            const rb::RigidBodyHandle h0 = mgr.create_rigid_body(desc_0);
            const rb::RigidBodyHandle h1 = mgr.create_rigid_body(desc_1);
            const rb::RigidBodyHandle h2 = mgr.create_rigid_body(desc_2);
            const ColumnSnapshot expected_1 = snapshot_from_dynamic_desc(desc_1);
            const ColumnSnapshot expected_2 = snapshot_from_dynamic_desc(desc_2);

            rb::StaticBodyDesc replacement;
            replacement.pose.position = make_pos(9.0f, 8.0f, 7.0f);
            replacement.pose.rotation = rb::Quat::from_axis_angle(rb::Vec3{ 0.0f, 1.0f, 0.0f }, 1.25f);
            replacement.collider = rb::Collider{ rb::SpherePayload{ { rb::Position{}, 0.44f } } };
            replacement.collision.friction = 0.70f;
            replacement.collision.restitution = 0.15f;
            replacement.collision.layer = 5u;
            replacement.collision.mask = 0x01u;
            replacement.user_data = 201ull;

            const bool reset_ok = h0.is_valid() && h1.is_valid() && h2.is_valid() && mgr.size() == 3
                && mgr.reset_rigid_body(h0, replacement) && mgr.size() == 3 && mgr.contains(h0)
                && mgr.get_rigid_body(h0).type() == rb::RigidBodyType::Static;
            const rb::RigidBodyView dynamics = mgr.view(rb::RigidBodyType::Dynamic);
            const rb::RigidBodyView statics = mgr.view(rb::RigidBodyType::Static);

            bool source_ok = reset_ok && dynamics.handles.size() == 2 && dynamics.poses.size() == 2
                && dynamics.velocities.size() == 2 && dynamics.colliders.size() == 2 && dynamics.collisions.size() == 2
                && dynamics.user_data.size() == 2 && dynamics.active_count == 2
                && statics.handles.size() == 1 && statics.poses.size() == 1 && statics.colliders.size() == 1
                && statics.collisions.size() == 1 && statics.user_data.size() == 1 && statics.velocities.empty();
            std::string source_detail;
            for (std::size_t i = 0; source_ok && i < dynamics.handles.size(); ++i)
            {
                const rb::RigidBodyHandle handle = dynamics.handles[i];
                if (handle != h1 && handle != h2)
                {
                    source_ok = false;
                    source_detail = "幸存池出现意外句柄";
                    break;
                }
                const ColumnSnapshot expected = handle == h1 ? expected_1 : expected_2;
                const ColumnSnapshot proxy = snapshot_from_body(mgr.get_rigid_body(handle));
                const rb::SpherePayload* sphere = dynamics.colliders[i].get_if<rb::CollisionShape::Sphere>();
                const bool row_ok = pose_match(dynamics.poses[i], expected.pose)
                    && velocity_max_abs_diff(dynamics.velocities[i], expected.velocity) <= 0.0
                    && sphere != nullptr && sphere->radius == expected.radius
                    && collision_equal(dynamics.collisions[i], expected.collision)
                    && dynamics.user_data[i] == expected.user_data
                    && pose_match(proxy.pose, expected.pose)
                    && velocity_max_abs_diff(proxy.velocity, expected.velocity) <= 0.0
                    && proxy.radius == expected.radius && collision_equal(proxy.collision, expected.collision)
                    && proxy.user_data == expected.user_data;
                if (!row_ok)
                {
                    source_ok = false;
                    source_detail = "row=" + std::to_string(i) + " " + describe_columns(proxy)
                        + " vs " + describe_columns(expected);
                }
            }
            report.check(source_ok, "p00.columns.reset_swap_source_survivors",
                         "跨池 reset 后源动态池两行={h1,h2}，全部列与代理仍各自等于原创建值（末行交换进槽 0）"
                             + (source_ok ? std::string{} : "；" + source_detail));

            const rb::RigidBody target_proxy = mgr.get_rigid_body(h0);
            const rb::Collider target_collider = target_proxy.get_collider();
            const rb::SpherePayload* target_sphere = target_collider.get_if<rb::CollisionShape::Sphere>();
            const rb::SpherePayload* view_sphere = statics.colliders[0].get_if<rb::CollisionShape::Sphere>();
            const bool target_ok = reset_ok && statics.handles.size() == 1 && statics.handles[0] == h0
                && view_sphere != nullptr && view_sphere->radius == 0.44f
                && target_sphere != nullptr && target_sphere->radius == 0.44f
                && pose_match(statics.poses[0], replacement.pose)
                && pose_match(target_proxy.get_pose(), replacement.pose)
                && collision_equal(statics.collisions[0], replacement.collision)
                && collision_equal(target_proxy.get_collision(), replacement.collision)
                && statics.user_data[0] == 201ull && target_proxy.get_user_data() == 201ull;
            report.check(target_ok, "p00.columns.reset_target_new_columns",
                         "重置后的 h0 在静态池：位姿/旋转、碰撞体半径、碰撞属性与 user_data 全部等于替换描述符（视图与代理同源）");
        }

        // 3) 休眠/唤醒的活跃前缀交换：活跃行、休眠行各自带齐自己的全部列
        {
            rb::RigidBodyManager mgr;
            mgr.reserve(0, 0, 4);
            const rb::DynamicBodyDesc desc_0 = rich_dynamic_desc(
                0.5f, 0.0f, 0.0f, rot_y, rb::Vec3{ 1.0f, 2.0f, 3.0f }, rb::Vec3{ 0.2f, 0.4f, 0.6f },
                2.0f, 0.10f, 0.15f, 0.25f, 1u, 0xFFu, 301ull);
            const rb::DynamicBodyDesc desc_1 = rich_dynamic_desc(
                1.5f, 0.0f, 0.0f, rot_x, rb::Vec3{ -3.0f, 0.5f, 1.0f }, rb::Vec3{ -0.3f, 0.1f, 0.9f },
                3.0f, 0.20f, 0.30f, 0.35f, 2u, 0x7Fu, 302ull);
            const rb::DynamicBodyDesc desc_2 = rich_dynamic_desc(
                2.5f, 0.0f, 0.0f, rot_z, rb::Vec3{ 0.5f, -1.5f, 2.5f }, rb::Vec3{ 0.7f, -0.2f, 0.3f },
                4.0f, 0.30f, 0.45f, 0.55f, 3u, 0x3Fu, 303ull);
            const rb::RigidBodyHandle h0 = mgr.create_rigid_body(desc_0);
            const rb::RigidBodyHandle h1 = mgr.create_rigid_body(desc_1);
            const rb::RigidBodyHandle h2 = mgr.create_rigid_body(desc_2);
            const ColumnSnapshot expected_0 = snapshot_from_dynamic_desc(desc_0);
            const ColumnSnapshot expected_1 = snapshot_from_dynamic_desc(desc_1);
            const ColumnSnapshot expected_2 = snapshot_from_dynamic_desc(desc_2);

            const bool slept = h0.is_valid() && h1.is_valid() && h2.is_valid()
                && mgr.get_rigid_body(h0).sleep() && mgr.get_rigid_body(h0).is_sleeping();
            const rb::RigidBodyView view = mgr.view(rb::RigidBodyType::Dynamic);
            bool active_ok = slept && view.handles.size() == 3 && view.active_count == 2;
            std::string active_detail;
            for (std::size_t i = 0; active_ok && i < view.active_count; ++i)
            {
                const rb::RigidBodyHandle handle = view.handles[i];
                if (handle != h1 && handle != h2)
                {
                    active_ok = false;
                    active_detail = "活跃前缀出现休眠句柄 h0";
                    break;
                }
                const ColumnSnapshot expected = handle == h1 ? expected_1 : expected_2;
                const ColumnSnapshot proxy = snapshot_from_body(mgr.get_rigid_body(handle));
                const rb::SpherePayload* sphere = view.colliders[i].get_if<rb::CollisionShape::Sphere>();
                const bool row_ok = pose_match(view.poses[i], expected.pose)
                    && velocity_max_abs_diff(view.velocities[i], expected.velocity) <= 0.0
                    && sphere != nullptr && sphere->radius == expected.radius
                    && collision_equal(view.collisions[i], expected.collision)
                    && view.user_data[i] == expected.user_data
                    && pose_match(proxy.pose, expected.pose)
                    && velocity_max_abs_diff(proxy.velocity, expected.velocity) <= 0.0
                    && proxy.radius == expected.radius && collision_equal(proxy.collision, expected.collision)
                    && proxy.user_data == expected.user_data;
                if (!row_ok)
                {
                    active_ok = false;
                    active_detail = "row=" + std::to_string(i) + " " + describe_columns(proxy)
                        + " vs " + describe_columns(expected);
                }
            }
            report.check(active_ok, "p00.columns.sleep_swap_active_rows_keep_columns",
                         "休眠首行后活跃前缀 2 行={h1,h2}，两行的位姿/旋转/速度/碰撞体/碰撞属性/user_data 各自保持"
                             + (active_ok ? std::string{} : "；" + active_detail));

            bool dormant_ok = slept && view.handles.size() == 3;
            std::string dormant_detail;
            for (std::size_t i = view.active_count; dormant_ok && i < view.handles.size(); ++i)
            {
                const rb::RigidBodyHandle handle = view.handles[i];
                const ColumnSnapshot proxy = snapshot_from_body(mgr.get_rigid_body(handle));
                const rb::SpherePayload* sphere = view.colliders[i].get_if<rb::CollisionShape::Sphere>();
                dormant_ok = handle == h0
                    && pose_max_abs_diff(view.poses[i], expected_0.pose) <= 0.0
                    && pose_max_abs_diff(proxy.pose, expected_0.pose) <= 0.0
                    && velocity_max_abs_diff(view.velocities[i], rb::RigidBodyVelocity{}) <= 0.0
                    && velocity_max_abs_diff(proxy.velocity, rb::RigidBodyVelocity{}) <= 0.0
                    && sphere != nullptr && sphere->radius == expected_0.radius
                    && collision_equal(view.collisions[i], expected_0.collision)
                    && view.user_data[i] == expected_0.user_data && proxy.user_data == expected_0.user_data
                    && proxy.radius == expected_0.radius && collision_equal(proxy.collision, expected_0.collision);
                if (!dormant_ok)
                {
                    dormant_detail = "row=" + std::to_string(i) + " " + describe_columns(proxy);
                }
            }
            report.check(dormant_ok, "p00.columns.sleep_dormant_row_columns",
                         "休眠行位于活跃前缀之外且是 h0：位姿/碰撞体/碰撞属性/user_data 保留、速度与累积力清零"
                             + (dormant_ok ? std::string{} : "；" + dormant_detail));

            const bool woken = mgr.get_rigid_body(h0).wake_up() && !mgr.get_rigid_body(h0).is_sleeping();
            const rb::RigidBodyView awake_view = mgr.view(rb::RigidBodyType::Dynamic);
            bool wake_ok = woken && awake_view.handles.size() == 3 && awake_view.active_count == 3
                && awake_view.poses.size() == 3 && awake_view.velocities.size() == 3
                && awake_view.colliders.size() == 3 && awake_view.collisions.size() == 3
                && awake_view.user_data.size() == 3;
            std::string wake_detail;
            for (std::size_t i = 0; wake_ok && i < awake_view.handles.size(); ++i)
            {
                const rb::RigidBodyHandle handle = awake_view.handles[i];
                if (handle != h0 && handle != h1 && handle != h2)
                {
                    wake_ok = false;
                    wake_detail = "出现意外句柄";
                    break;
                }
                const ColumnSnapshot expected = handle == h0 ? expected_0 : (handle == h1 ? expected_1 : expected_2);
                const rb::RigidBodyVelocity expected_velocity = handle == h0 ? rb::RigidBodyVelocity{} : expected.velocity;
                const ColumnSnapshot proxy = snapshot_from_body(mgr.get_rigid_body(handle));
                const rb::SpherePayload* sphere = awake_view.colliders[i].get_if<rb::CollisionShape::Sphere>();
                const bool row_ok = pose_match(awake_view.poses[i], expected.pose)
                    && velocity_max_abs_diff(awake_view.velocities[i], expected_velocity) <= 0.0
                    && sphere != nullptr && sphere->radius == expected.radius
                    && collision_equal(awake_view.collisions[i], expected.collision)
                    && awake_view.user_data[i] == expected.user_data
                    && pose_match(proxy.pose, expected.pose)
                    && velocity_max_abs_diff(proxy.velocity, expected_velocity) <= 0.0
                    && proxy.radius == expected.radius && collision_equal(proxy.collision, expected.collision)
                    && proxy.user_data == expected.user_data;
                if (!row_ok)
                {
                    wake_ok = false;
                    wake_detail = "row=" + std::to_string(i) + " " + describe_columns(proxy)
                        + " vs " + describe_columns(expected);
                }
            }
            report.check(wake_ok, "p00.columns.wake_swap_restores_columns",
                         "唤醒 h0 后活跃前缀=3，三行的位姿/速度/碰撞体/碰撞属性/user_data 各自保持（h0 速度为 0）"
                             + (wake_ok ? std::string{} : "；" + wake_detail));
        }

        // 4) 跨管理器：A 的活运动学句柄交给 B 的批量写入口，被跳过的同时不污染任一管理器
        {
            rb::RigidBodyManager first;
            rb::RigidBodyManager second;
            rb::KinematicBodyDesc foreign_desc = kinematic_desc(1.0f, 2.0f, 3.0f, 41);
            foreign_desc.velocity.linear = rb::Vec3{ 2.0f, 0.0f, 0.0f };
            const rb::RigidBodyHandle foreign_kinematic = first.create_rigid_body(foreign_desc);
            rb::KinematicBodyDesc own_desc = kinematic_desc(4.0f, 5.0f, 6.0f, 42);
            own_desc.velocity.linear = rb::Vec3{ 0.0f, 1.0f, 0.0f };
            const rb::RigidBodyHandle own_kinematic = second.create_rigid_body(own_desc);

            rb::RigidBodyPose foreign_target{};
            foreign_target.position = make_pos(9.0f, 9.0f, 9.0f);
            rb::RigidBodyPose own_target{};
            own_target.position = make_pos(-7.0f, -8.0f, -9.0f);
            const rb::RigidBodyHandle foreign_batch[1] = { foreign_kinematic };
            const rb::RigidBodyPose foreign_poses[1] = { foreign_target };
            const std::size_t foreign_written = second.set_kinematic_poses(
                std::span<const rb::RigidBodyHandle>{ foreign_batch, 1 },
                std::span<const rb::RigidBodyPose>{ foreign_poses, 1 });
            const rb::RigidBody foreign_proxy = first.get_rigid_body(foreign_kinematic);
            report.check(foreign_written == 0 && second.size() == 1
                         && position_max_abs_diff(foreign_proxy.get_position(), make_pos(1.0f, 2.0f, 3.0f)) <= 0.0
                         && velocity_max_abs_diff(foreign_proxy.get_velocity(), foreign_desc.velocity) <= 0.0
                         && first.contains(foreign_kinematic),
                         "p00.managers.foreign_kinematic_batch_rejected",
                         "A 的活运动学句柄交给 B.set_kinematic_poses：written=" + std::to_string(foreign_written)
                             + "，A 的位姿与速度不变、B 的 size 不变");

            const rb::RigidBodyHandle mixed_handles[2] = { foreign_kinematic, own_kinematic };
            const rb::RigidBodyPose mixed_poses[2] = { foreign_target, own_target };
            const std::size_t mixed_written = second.set_kinematic_poses(
                std::span<const rb::RigidBodyHandle>{ mixed_handles, 2 },
                std::span<const rb::RigidBodyPose>{ mixed_poses, 2 });
            const rb::RigidBody own_proxy = second.get_rigid_body(own_kinematic);
            report.check(mixed_written == 1
                         && position_max_abs_diff(own_proxy.get_position(), own_target.position) <= 0.0
                         && position_max_abs_diff(foreign_proxy.get_position(), make_pos(1.0f, 2.0f, 3.0f)) <= 0.0,
                         "p00.managers.foreign_handle_skipped_own_written",
                         "混合批 [A 的活句柄, B 自己的句柄]：written=" + std::to_string(mixed_written)
                             + "，只写入 B 自己的行，A 的行不变");
        }
    }

    struct ModelBody
    {
        rb::RigidBodyHandle      handle{};
        rb::RigidBodyType        type    = rb::RigidBodyType::Count;
        std::uint64_t            user_data = 0;
        bool                     sleeping = false;
    };

    struct XorShift64
    {
        std::uint64_t m_state;

        explicit XorShift64(std::uint64_t seed) noexcept
            : m_state(seed)
        {
        }

        std::uint64_t next() noexcept
        {
            std::uint64_t x = m_state;
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            m_state = x;
            return x;
        }
    };

    rb::RigidBodyType type_for(unsigned index) noexcept
    {
        switch (index)
        {
            case 0u: return rb::RigidBodyType::Static;
            case 1u: return rb::RigidBodyType::Kinematic;
            default: return rb::RigidBodyType::Dynamic;
        }
    }

    unsigned type_index_of(rb::RigidBodyType type) noexcept
    {
        switch (type)
        {
            case rb::RigidBodyType::Static: return 0u;
            case rb::RigidBodyType::Kinematic: return 1u;
            default: return 2u;
        }
    }

    bool check_manager_invariants(rb::RigidBodyManager& mgr, const std::vector<ModelBody>& live, std::string& reason)
    {
        const rb::RigidBodyType types[3] = { rb::RigidBodyType::Static, rb::RigidBodyType::Kinematic, rb::RigidBodyType::Dynamic };
        std::size_t total = 0;
        for (std::size_t t = 0; t < 3; ++t)
        {
            const rb::RigidBodyView view = mgr.view(types[t]);
            const std::size_t rows = view.handles.size();
            total += rows;
            if (view.poses.size() != rows || view.colliders.size() != rows || view.collisions.size() != rows
                || view.user_data.size() != rows || view.active_count > rows)
            {
                reason = "列长度不一致 type=" + std::to_string(t);
                return false;
            }
            if (types[t] == rb::RigidBodyType::Static)
            {
                if (!view.velocities.empty())
                {
                    reason = "静态池 velocities 非空";
                    return false;
                }
                if (view.active_count != 0)
                {
                    reason = "静态池 active_count 非 0";
                    return false;
                }
            }
            else if (view.velocities.size() != rows)
            {
                reason = "velocities 列长度不一致 type=" + std::to_string(t);
                return false;
            }
            if (types[t] == rb::RigidBodyType::Kinematic && view.active_count != rows)
            {
                reason = "运动学池 active_count != size";
                return false;
            }
            std::size_t dormant = 0;
            for (std::size_t i = 0; i < rows; ++i)
            {
                const rb::RigidBody body = mgr.get_rigid_body(view.handles[i]);
                if (!body.is_alive() || body.type() != types[t])
                {
                    reason = "视图句柄不可用或类型不符 type=" + std::to_string(t);
                    return false;
                }
                if (body.get_pose().position[0] != view.poses[i].position[0])
                {
                    reason = "视图 poses 与代理不同源 type=" + std::to_string(t);
                    return false;
                }
                if (types[t] == rb::RigidBodyType::Dynamic)
                {
                    const bool sleeping = body.is_sleeping();
                    if (i < view.active_count)
                    {
                        if (sleeping)
                        {
                            reason = "活跃前缀内含休眠体";
                            return false;
                        }
                    }
                    else
                    {
                        if (!sleeping)
                        {
                            reason = "休眠区含清醒体";
                            return false;
                        }
                        ++dormant;
                    }
                }
            }
            if (types[t] == rb::RigidBodyType::Dynamic)
            {
                std::size_t modelled_sleeping = 0;
                for (const ModelBody& model : live)
                {
                    if (model.type == rb::RigidBodyType::Dynamic && model.sleeping)
                    {
                        ++modelled_sleeping;
                    }
                }
                if (modelled_sleeping != dormant)
                {
                    reason = "休眠计数与参考模型不符";
                    return false;
                }
            }
            std::vector<std::uint64_t> view_ids;
            view_ids.reserve(rows);
            for (std::size_t i = 0; i < rows; ++i)
            {
                view_ids.push_back(view.handles[i].get_id());
            }
            std::vector<std::uint64_t> model_ids;
            for (const ModelBody& model : live)
            {
                if (model.type == types[t])
                {
                    model_ids.push_back(model.handle.get_id());
                }
            }
            std::sort(view_ids.begin(), view_ids.end());
            std::sort(model_ids.begin(), model_ids.end());
            if (view_ids != model_ids)
            {
                reason = "视图句柄集合与参考模型不符 type=" + std::to_string(t);
                return false;
            }
        }
        if (total != mgr.size() || total != live.size())
        {
            reason = "总计数不一致 mgr=" + std::to_string(mgr.size()) + " model=" + std::to_string(live.size());
            return false;
        }
        const rb::RigidBodyView dynamic_view = mgr.view(rb::RigidBodyType::Dynamic);
        const rb::SolverView solver = mgr.solver_view();
        if (solver.handles.size() != dynamic_view.active_count || solver.poses.size() != dynamic_view.active_count
            || solver.inverse_masses.size() != dynamic_view.active_count
            || solver.velocities.size() != dynamic_view.active_count)
        {
            reason = "solver_view 长度不等于动态活跃前缀";
            return false;
        }
        // 行序不属 v2 合同：只要求 solver_view 句柄集合等于动态活跃前缀集合（排序比较，O(n log n)）
        std::vector<std::uint64_t> solver_ids;
        solver_ids.reserve(solver.handles.size());
        for (std::size_t i = 0; i < solver.handles.size(); ++i)
        {
            solver_ids.push_back(solver.handles[i].get_id());
        }
        std::vector<std::uint64_t> active_ids;
        active_ids.reserve(dynamic_view.active_count);
        for (std::size_t i = 0; i < dynamic_view.active_count; ++i)
        {
            active_ids.push_back(dynamic_view.handles[i].get_id());
        }
        std::sort(solver_ids.begin(), solver_ids.end());
        std::sort(active_ids.begin(), active_ids.end());
        if (solver_ids != active_ids)
        {
            reason = "solver_view 句柄集合与动态活跃前缀不一致";
            return false;
        }
        return true;
    }
    struct StressCounters
    {
        std::size_t     ops                 = 0;
        std::size_t     creates             = 0;
        std::size_t     destroys            = 0;
        std::size_t     resets              = 0;
        std::size_t     sleeps              = 0;
        std::size_t     wakes               = 0;
        std::size_t     touches             = 0;
        std::size_t     stale_probes        = 0;
        std::size_t     scans               = 0;
        std::size_t     failures            = 0;
        std::size_t     invariant_failures  = 0;
        std::size_t     handle_reuse        = 0;
        std::string     first_failure;
        std::string     first_invariant;
        std::uint64_t   digest              = 1469598103934665603ull;
    };

    void suite_identity_stress(const Reporter& report)
    {
        rb::RigidBodyManager mgr;
        mgr.reserve(512, 512, 512);

        XorShift64 rng{ 0x9E3779B97F4A7C15ull };
        std::vector<ModelBody> live;
        live.reserve(512);
        std::unordered_set<std::uint64_t> seen;
        seen.reserve(kStressOps + 1024);
        StressCounters counters;

        const auto start = std::chrono::steady_clock::now();
        for (std::size_t op = 0; op < kStressOps; ++op)
        {
            const std::uint64_t r = rng.next();
            unsigned kind = static_cast<unsigned>(r % 100u);
            if (live.empty())
            {
                kind = 0u;
            }
            else if (live.size() >= 400u && kind >= 33u)
            {
                kind = 33u;
            }

            bool ok = true;
            if (kind < 33u)
            {
                const unsigned type_index = static_cast<unsigned>((r >> 8) % 3u);
                const std::uint64_t user_data = rng.next();
                rb::RigidBodyHandle handle;
                bool expected_sleeping = false;
                if (type_index == 0u)
                {
                    handle = mgr.create_rigid_body(static_desc(0.0f, 0.0f, 0.0f, user_data));
                }
                else if (type_index == 1u)
                {
                    handle = mgr.create_rigid_body(kinematic_desc(0.0f, 0.0f, 0.0f, user_data));
                }
                else
                {
                    rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 1.0f, 0.5f, user_data);
                    expected_sleeping = ((r >> 16) & 1u) != 0u;
                    desc.start_asleep = expected_sleeping;
                    handle = mgr.create_rigid_body(desc);
                }
                ++counters.creates;
                ok = handle.is_valid();
                if (ok)
                {
                    const rb::RigidBody body = mgr.get_rigid_body(handle);
                    ok = mgr.contains(handle) && body.is_alive() && body.type() == type_for(type_index)
                        && body.get_user_data() == user_data && body.is_sleeping() == expected_sleeping
                        && mgr.size() == live.size() + 1;
                    if (!seen.insert(handle.get_id()).second)
                    {
                        ++counters.handle_reuse;
                        ok = false;
                    }
                    live.push_back(ModelBody{ handle, type_for(type_index), user_data, expected_sleeping });
                    if (!ok && counters.first_failure.empty())
                    {
                        counters.first_failure = "create op=" + std::to_string(op);
                    }
                }
                else if (counters.first_failure.empty())
                {
                    counters.first_failure = "create_invalid op=" + std::to_string(op);
                }
            }
            else if (kind < 58u || kind >= 96u)
            {
                const std::size_t index = static_cast<std::size_t>(rng.next() % live.size());
                const ModelBody model = live[index];
                rb::RigidBody body = mgr.get_rigid_body(model.handle);
                const std::size_t size_before = mgr.size();
                ok = mgr.destroy_rigid_body(model.handle) && !mgr.contains(model.handle)
                    && mgr.size() + 1 == size_before && !mgr.destroy_rigid_body(model.handle)
                    && !body.is_alive() && body.type() == rb::RigidBodyType::Count && !body.set_user_data(7);
                if (kind >= 96u)
                {
                    ++counters.stale_probes;
                    ok = ok && pose_max_abs_diff(body.get_pose(), rb::RigidBodyPose{}) <= 0.0
                        && velocity_max_abs_diff(body.get_velocity(), rb::RigidBodyVelocity{}) <= 0.0;
                }
                else
                {
                    ++counters.destroys;
                }
                live[index] = live.back();
                live.pop_back();
                if (!ok && counters.first_failure.empty())
                {
                    counters.first_failure = "destroy op=" + std::to_string(op);
                }
            }
            else if (kind < 74u)
            {
                const std::size_t index = static_cast<std::size_t>(rng.next() % live.size());
                const ModelBody model = live[index];
                const unsigned new_index = (type_index_of(model.type) + 1u + static_cast<unsigned>(rng.next() % 2u)) % 3u;
                const std::uint64_t user_data = rng.next();
                bool expected_sleeping = false;
                if (new_index == 0u)
                {
                    ok = mgr.reset_rigid_body(model.handle, static_desc(0.0f, 0.0f, 0.0f, user_data));
                }
                else if (new_index == 1u)
                {
                    ok = mgr.reset_rigid_body(model.handle, kinematic_desc(0.0f, 0.0f, 0.0f, user_data));
                }
                else
                {
                    rb::DynamicBodyDesc desc = dynamic_desc(kOrigin, 1.0f, 0.5f, user_data);
                    expected_sleeping = ((rng.next() >> 3) & 1u) != 0u;
                    desc.start_asleep = expected_sleeping;
                    ok = mgr.reset_rigid_body(model.handle, desc);
                }
                const rb::RigidBody body = mgr.get_rigid_body(model.handle);
                ok = ok && mgr.contains(model.handle) && mgr.size() == live.size()
                    && body.type() == type_for(new_index) && body.get_user_data() == user_data
                    && body.is_sleeping() == expected_sleeping;
                live[index] = ModelBody{ model.handle, type_for(new_index), user_data, expected_sleeping };
                ++counters.resets;
                if (!ok && counters.first_failure.empty())
                {
                    counters.first_failure = "reset op=" + std::to_string(op);
                }
            }
            else if (kind < 82u)
            {
                const std::size_t index = static_cast<std::size_t>(rng.next() % live.size());
                ModelBody& model = live[index];
                rb::RigidBody body = mgr.get_rigid_body(model.handle);
                if (model.type == rb::RigidBodyType::Dynamic)
                {
                    ok = body.sleep() && body.is_sleeping();
                    model.sleeping = true;
                }
                else
                {
                    ok = !body.sleep() && !body.is_sleeping();
                }
                ++counters.sleeps;
                if (!ok && counters.first_failure.empty())
                {
                    counters.first_failure = "sleep op=" + std::to_string(op);
                }
            }
            else if (kind < 90u)
            {
                const std::size_t index = static_cast<std::size_t>(rng.next() % live.size());
                ModelBody& model = live[index];
                rb::RigidBody body = mgr.get_rigid_body(model.handle);
                if (model.type == rb::RigidBodyType::Dynamic)
                {
                    ok = body.wake_up() && !body.is_sleeping();
                    model.sleeping = false;
                }
                else
                {
                    ok = !body.wake_up() && !body.is_sleeping();
                }
                ++counters.wakes;
                if (!ok && counters.first_failure.empty())
                {
                    counters.first_failure = "wake op=" + std::to_string(op);
                }
            }
            else
            {
                const std::size_t index = static_cast<std::size_t>(rng.next() % live.size());
                ModelBody& model = live[index];
                const std::uint64_t user_data = rng.next();
                rb::RigidBody body = mgr.get_rigid_body(model.handle);
                ok = body.set_user_data(user_data) && body.get_user_data() == user_data && mgr.contains(model.handle);
                model.user_data = user_data;
                ++counters.touches;
                if (!ok && counters.first_failure.empty())
                {
                    counters.first_failure = "touch op=" + std::to_string(op);
                }
            }

            counters.ops = op + 1;
            if (!ok)
            {
                ++counters.failures;
            }
            counters.digest = (counters.digest ^ (static_cast<std::uint64_t>(kind) + static_cast<std::uint64_t>(mgr.size())
                             + 0x9E3779B97F4A7C15ull)) * 1099511628211ull;

            if (counters.ops % kStressScan == 0 || counters.ops == kStressOps)
            {
                ++counters.scans;
                std::string reason;
                if (!check_manager_invariants(mgr, live, reason))
                {
                    ++counters.invariant_failures;
                    if (counters.first_invariant.empty())
                    {
                        counters.first_invariant = "op=" + std::to_string(counters.ops) + " " + reason;
                    }
                }
            }
        }
        const auto stop = std::chrono::steady_clock::now();
        const double elapsed_ns = std::chrono::duration<double, std::nano>(stop - start).count();

        report.check(counters.failures == 0, "stress.reference_model_1e6",
                     "ops=" + std::to_string(counters.ops) + " failures=" + std::to_string(counters.failures)
                     + (counters.first_failure.empty() ? std::string{} : " first=" + counters.first_failure));
        report.check(counters.handle_reuse == 0, "stress.no_handle_reuse",
                     "reuse_failures=" + std::to_string(counters.handle_reuse));
        report.check(counters.invariant_failures == 0, "stress.view_invariants_every_16384",
                     "scans=" + std::to_string(counters.scans) + " failures=" + std::to_string(counters.invariant_failures)
                     + (counters.first_invariant.empty() ? std::string{} : " first=" + counters.first_invariant));
        // 触发条件实读：`counters.ops % kStressScan == 0 || counters.ops == kStressOps`，ops 取 1..kStressOps
        // → 每 16384 次的倍数共 floor(kStressOps/kStressScan) 次；余数非 0 时末次 ops==kStressOps 再触发 1 次（首个与末次不遗漏、不重复）
        const std::size_t expected_scans = kStressOps / kStressScan + ((kStressOps % kStressScan) != 0 ? 1u : 0u);
        report.check(counters.scans == expected_scans, "stress.scan_count_accumulated",
                     "实际累计扫描次数=" + std::to_string(counters.scans) + "，按触发条件独立期望=" + std::to_string(expected_scans));

        char digest_buffer[32];
        std::snprintf(digest_buffer, sizeof(digest_buffer), "%llx", static_cast<unsigned long long>(counters.digest));
        report.note(std::string{"stress workload: seed=0x9E3779B97F4A7C15 ops="} + std::to_string(counters.ops)
            + " creates=" + std::to_string(counters.creates) + " destroys=" + std::to_string(counters.destroys)
            + " resets=" + std::to_string(counters.resets) + " sleeps=" + std::to_string(counters.sleeps)
            + " wakes=" + std::to_string(counters.wakes) + " touches=" + std::to_string(counters.touches)
            + " stale_probes=" + std::to_string(counters.stale_probes)
            + " digest=0x" + digest_buffer
            + " elapsed_ms=" + fmt_fixed(elapsed_ns / 1.0e6, 1)
            + " ns_per_op=" + fmt_fixed(elapsed_ns / static_cast<double>(counters.ops), 1));
    }

    // ------------------------------------------------------------------ 基线套件

    std::string build_environment_line()
    {
        std::string line = "env: public=IDPhysics.hpp sizeof(Collider)=" + std::to_string(sizeof(rb::Collider))
            + " sizeof(RigidBodyPose)=" + std::to_string(sizeof(rb::RigidBodyPose))
            + " sizeof(RigidBodyHandle)=" + std::to_string(sizeof(rb::RigidBodyHandle))
            + " sizeof(RigidBody)=" + std::to_string(sizeof(rb::RigidBody))
            + " pointer_bytes=" + std::to_string(sizeof(void*))
            + " cxx=" + std::to_string(static_cast<long>(__cplusplus));
        // 形态宏由被测目标（CMake）向消费者传递：静态形态定义 ID_PHYSICS_STATIC；未定义即非静态（SHARED 形态不带宏）
#if defined(ID_PHYSICS_STATIC)
        line += " idphysics_form=STATIC(ID_PHYSICS_STATIC)";
#else
        line += " idphysics_form=NON_STATIC(ID_PHYSICS_STATIC 未定义，SHARED 形态由构建命令确认)";
#endif
#if defined(__clang__)
        line += " compiler=clang ";
        line += __VERSION__;
#elif defined(__GNUC__)
        line += " compiler=gcc ";
        line += __VERSION__;
#elif defined(_MSC_VER)
        line += " compiler=msvc ";
        line += std::to_string(static_cast<long>(_MSC_VER));
#else
        line += " compiler=unknown";
#endif
        return line;
    }

    template <typename ResetFn, typename RoundFn>
    void measure_item(const Reporter& report, const char* name, const std::string& workload,
                      const char* unit_name, double unit_count, int warmup, int rounds,
                      ResetFn&& reset_fn, RoundFn&& round_fn)
    {
        for (int i = 0; i < warmup; ++i)
        {
            reset_fn();
            round_fn();
        }
        double samples[kMaxRounds] = {};
        double checksum = 0.0;
        for (int r = 0; r < rounds; ++r)
        {
            reset_fn();
            const double start_ns = report.now_ns();
            const double round_checksum = round_fn();
            const double stop_ns = report.now_ns();
            checksum += round_checksum;
            samples[r] = stop_ns - start_ns;
        }
        double sorted[kMaxRounds] = {};
        for (int r = 0; r < rounds; ++r)
        {
            sorted[r] = samples[r];
        }
        std::sort(sorted, sorted + rounds);
        // 结构化样本交宿主：快速夹具打印 `timing:` 行，正式域转成官方指标（basis 留空 → ungraded）
        PhysicsPublic::BaselineSample sample;
        sample.name = name;
        sample.workload = workload.c_str();
        sample.unit = unit_name;
        sample.rounds = rounds;
        sample.unit_count = unit_count;
        sample.median_ns = sorted[rounds / 2];
        sample.minimum_ns = sorted[0];
        sample.maximum_ns = sorted[rounds - 1];
        sample.checksum = checksum;
        report.baseline(sample);
    }
} // namespace

namespace PhysicsPublic
{
    void report_check(CheckSink& sink, bool ok, const char* name, const char* detail) noexcept
    {
        if (sink.report != nullptr)
        {
            sink.report(sink.user, ok, name, detail);
        }
    }

    void report_note(CheckSink& sink, const char* line) noexcept
    {
        if (sink.note != nullptr)
        {
            sink.note(sink.user, line);
        }
    }

    void report_baseline(CheckSink& sink, const BaselineSample& sample) noexcept
    {
        if (sink.baseline != nullptr)
        {
            sink.baseline(sink.user, sample);
            return;
        }
        // 宿主未接结构化通道时退回规范文本行，不静默丢弃样本
        if (sink.note != nullptr)
        {
            const std::string line = format_baseline_line(sample);
            sink.note(sink.user, line.c_str());
        }
    }

    std::string format_baseline_line(const BaselineSample& sample)
    {
        const char* name = sample.name != nullptr ? sample.name : "";
        const char* workload = sample.workload != nullptr ? sample.workload : "";
        const char* unit = sample.unit != nullptr ? sample.unit : "";
        return std::string{"timing: "} + name + " | workload=" + workload
            + " | rounds=" + std::to_string(sample.rounds)
            + " median_ns=" + fmt_fixed(sample.median_ns, 0)
            + " min_ns=" + fmt_fixed(sample.minimum_ns, 0)
            + " max_ns=" + fmt_fixed(sample.maximum_ns, 0)
            + " per_" + unit + "=" + fmt_fixed(sample.unit_count > 0.0 ? sample.median_ns / sample.unit_count : 0.0, 3)
            + " checksum=" + fmt_sci(sample.checksum)
            + " | grading=none";
    }

    void run_correctness(CheckSink& sink)
    {
        const Reporter report{ sink };
        run_world_point_cases(sink);
        suite_header_and_values(report);
        suite_identity_and_proxy(report);
        suite_views_and_batch(report);
        suite_solver_view_and_sleep(report);
        suite_forces_and_impulses(report);
        suite_kinematic(report);
        suite_long_run_and_numeric(report);
        suite_invalid_inputs(report);
        suite_two_managers(report);
        suite_identity_stress(report);
        suite_p00_gaps(report);
    }

    void run_baseline(CheckSink& sink)
    {
        const Reporter report{ sink };
        report.note(build_environment_line());

        const rb::Vec3 gravity{ 0.0f, -9.81f, 0.0f };
        constexpr int kRounds = 5;
        constexpr int kWarmupRounds = 1;
        constexpr std::size_t kBodyCount = 10000;
        constexpr int kStepsPerRound = 200;
        const auto no_reset = []() { };

        // 1) 自由积分器单步入口
        {
            rb::RigidBodyManager mgr;
            mgr.reserve(0, 0, kBodyCount);
            std::size_t created = 0;
            for (std::size_t i = 0; i < kBodyCount; ++i)
            {
                rb::DynamicBodyDesc desc = dynamic_desc(
                    make_pos(static_cast<float>(i % 100u), 1.0f, static_cast<float>(i / 100u)), 1.0f, 0.5f, i);
                desc.motion.allow_sleep = false;
                desc.velocity.linear = rb::Vec3{ 0.25f, 0.0f, -0.125f };
                created += mgr.create_rigid_body(desc).is_valid() ? 1u : 0u;
            }
            report.check(created == kBodyCount && mgr.size() == kBodyCount
                         && mgr.view(rb::RigidBodyType::Dynamic).active_count == kBodyCount,
                         "baseline.step_setup", "created=" + std::to_string(created) + " bodies=" + std::to_string(mgr.size()));
            auto round_fn = [&mgr, &gravity]() -> double
            {
                for (int step = 0; step < kStepsPerRound; ++step)
                {
                    mgr.step(kDt, gravity);
                }
                const rb::RigidBodyView view = mgr.view(rb::RigidBodyType::Dynamic);
                return view.poses.empty() ? 0.0 : static_cast<double>(view.poses.back().position.y());
            };
            measure_item(report, "physics.free_integrator.step",
                         "bodies=10000,steps=200,dt=1/60,gravity=(0,-9.81,0),allow_sleep=false,contacts=0",
                         "body-step", static_cast<double>(kBodyCount) * kStepsPerRound,
                         kWarmupRounds, kRounds, no_reset, round_fn);
        }

        // 2) 分段阶段入口（速度 / 位姿 / 休眠三次调用）
        {
            rb::RigidBodyManager mgr;
            mgr.reserve(0, 0, kBodyCount);
            std::size_t created = 0;
            for (std::size_t i = 0; i < kBodyCount; ++i)
            {
                rb::DynamicBodyDesc desc = dynamic_desc(
                    make_pos(static_cast<float>(i % 100u), 1.0f, static_cast<float>(i / 100u)), 1.0f, 0.5f, i);
                desc.motion.allow_sleep = false;
                desc.velocity.linear = rb::Vec3{ 0.25f, 0.0f, -0.125f };
                created += mgr.create_rigid_body(desc).is_valid() ? 1u : 0u;
            }
            report.check(created == kBodyCount && mgr.size() == kBodyCount,
                         "baseline.staged_setup", "created=" + std::to_string(created) + " bodies=" + std::to_string(mgr.size()));
            const rb::SleepSettings settings{};
            auto round_fn = [&mgr, &gravity, &settings]() -> double
            {
                for (int step = 0; step < kStepsPerRound; ++step)
                {
                    mgr.integrate_velocities(kDt, gravity);
                    mgr.integrate_poses(kDt);
                    mgr.update_sleep(kDt, settings);
                }
                const rb::RigidBodyView view = mgr.view(rb::RigidBodyType::Dynamic);
                return view.poses.empty() ? 0.0 : static_cast<double>(view.poses.back().position.y());
            };
            measure_item(report, "physics.free_integrator.staged",
                         "bodies=10000,steps=200,dt=1/60,gravity=(0,-9.81,0),allow_sleep=false,stages=3",
                         "body-step", static_cast<double>(kBodyCount) * kStepsPerRound,
                         kWarmupRounds, kRounds, no_reset, round_fn);
        }

        // 3) 创建与销毁
        {
            constexpr std::size_t kBatch = 20000;
            rb::RigidBodyManager mgr;
            mgr.reserve(0, 0, kBatch);
            std::vector<rb::RigidBodyHandle> handles;
            handles.reserve(kBatch);
            const auto clear_batch = [&mgr, &handles]()
            {
                for (const rb::RigidBodyHandle handle : handles)
                {
                    mgr.destroy_rigid_body(handle);
                }
                handles.clear();
            };
            const auto fill_batch = [&mgr, &handles]()
            {
                handles.clear();
                for (std::size_t i = 0; i < kBatch; ++i)
                {
                    handles.push_back(mgr.create_rigid_body(dynamic_desc(kOrigin, 1.0f, 0.5f, i)));
                }
            };
            auto create_fn = [&mgr, &handles]() -> double
            {
                std::uint64_t created = 0;
                for (std::size_t i = 0; i < kBatch; ++i)
                {
                    const rb::RigidBodyHandle handle = mgr.create_rigid_body(dynamic_desc(kOrigin, 1.0f, 0.5f, i));
                    created += handle.is_valid() ? 1u : 0u;
                    handles.push_back(handle);
                }
                return static_cast<double>(created);
            };
            measure_item(report, "physics.identity.create", "bodies=20000,reserve=20000,kind=dynamic",
                         "body", static_cast<double>(kBatch), kWarmupRounds, kRounds, clear_batch, create_fn);
            report.check(handles.size() == kBatch && mgr.size() == kBatch, "baseline.create_setup",
                         "create 后 size=" + std::to_string(mgr.size()));
            clear_batch();
            report.check(mgr.size() == 0, "baseline.create_cleanup", "退出 create 计时后清空批次，size=" + std::to_string(mgr.size()));
            auto destroy_fn = [&mgr, &handles]() -> double
            {
                std::uint64_t destroyed = 0;
                for (const rb::RigidBodyHandle handle : handles)
                {
                    destroyed += mgr.destroy_rigid_body(handle) ? 1u : 0u;
                }
                handles.clear();
                return static_cast<double>(destroyed);
            };
            measure_item(report, "physics.identity.destroy", "bodies=20000,kind=dynamic,precreated=20000",
                         "body", static_cast<double>(kBatch), kWarmupRounds, kRounds, fill_batch, destroy_fn);
            report.check(mgr.size() == 0, "baseline.destroy_setup", "destroy 后 size=" + std::to_string(mgr.size()));
        }

        // 4) 休眠与唤醒（活跃前缀交换，经公开代理路径）
        {
            constexpr std::size_t kBatch = 10000;
            rb::RigidBodyManager mgr;
            mgr.reserve(0, 0, kBatch);
            std::vector<rb::RigidBodyHandle> handles;
            handles.reserve(kBatch);
            for (std::size_t i = 0; i < kBatch; ++i)
            {
                handles.push_back(mgr.create_rigid_body(dynamic_desc(kOrigin, 1.0f, 0.5f, i)));
            }
            report.check(mgr.size() == kBatch, "baseline.sleep_setup", "bodies=" + std::to_string(mgr.size()));
            const auto wake_all = [&mgr, &handles]()
            {
                for (const rb::RigidBodyHandle handle : handles)
                {
                    mgr.get_rigid_body(handle).wake_up();
                }
            };
            const auto sleep_all = [&mgr, &handles]() -> double
            {
                std::uint64_t slept = 0;
                for (const rb::RigidBodyHandle handle : handles)
                {
                    slept += mgr.get_rigid_body(handle).sleep() ? 1u : 0u;
                }
                return static_cast<double>(slept);
            };
            measure_item(report, "physics.sleep.batch", "bodies=10000,path=proxy.sleep,allow_sleep=true",
                         "body", static_cast<double>(kBatch), kWarmupRounds, kRounds, wake_all, sleep_all);
            const auto wake_round = [&mgr, &handles]() -> double
            {
                std::uint64_t woken = 0;
                for (const rb::RigidBodyHandle handle : handles)
                {
                    woken += mgr.get_rigid_body(handle).wake_up() ? 1u : 0u;
                }
                return static_cast<double>(woken);
            };
            measure_item(report, "physics.wake.batch", "bodies=10000,path=proxy.wake_up",
                         "body", static_cast<double>(kBatch), kWarmupRounds, kRounds, sleep_all, wake_round);
            report.check(mgr.view(rb::RigidBodyType::Dynamic).active_count == kBatch, "baseline.wake_setup",
                         "active=" + std::to_string(mgr.view(rb::RigidBodyType::Dynamic).active_count));
        }

        // 5) 视图扫描
        {
            rb::RigidBodyManager mgr;
            mgr.reserve(0, 0, kBodyCount);
            std::size_t created = 0;
            for (std::size_t i = 0; i < kBodyCount; ++i)
            {
                rb::DynamicBodyDesc desc = dynamic_desc(
                    make_pos(static_cast<float>(i % 100u), 1.0f, static_cast<float>(i / 100u)), 1.0f, 0.5f, i);
                desc.motion.allow_sleep = false;
                desc.velocity.linear = rb::Vec3{ 0.25f, 0.0f, -0.125f };
                created += mgr.create_rigid_body(desc).is_valid() ? 1u : 0u;
            }
            report.check(created == kBodyCount && mgr.size() == kBodyCount,
                         "baseline.view_setup", "created=" + std::to_string(created) + " bodies=" + std::to_string(mgr.size()));
            auto view_round = [&mgr]() -> double
            {
                const rb::RigidBodyView view = mgr.view(rb::RigidBodyType::Dynamic);
                double sum = 0.0;
                for (std::size_t i = 0; i < view.active_count; ++i)
                {
                    sum += static_cast<double>(view.poses[i].position.y());
                }
                return sum;
            };
            measure_item(report, "physics.view.scan_active", "bodies=10000,span=view(Dynamic).poses[0..active_count)",
                         "body", static_cast<double>(kBodyCount), kWarmupRounds, kRounds, no_reset, view_round);
            auto solver_round = [&mgr]() -> double
            {
                const rb::SolverView solver = mgr.solver_view();
                double sum = 0.0;
                for (std::size_t i = 0; i < solver.velocities.size(); ++i)
                {
                    sum += static_cast<double>(solver.velocities[i].linear.x());
                }
                return sum;
            };
            measure_item(report, "physics.solver_view.scan", "bodies=10000,span=solver_view().velocities",
                         "body", static_cast<double>(kBodyCount), kWarmupRounds, kRounds, no_reset, solver_round);
        }

        // 6) 运动学批写与 move_kinematic
        {
            constexpr std::size_t kBatch = 10000;
            rb::RigidBodyManager mgr;
            mgr.reserve(0, kBatch, 0);
            std::vector<rb::RigidBodyHandle> handles;
            handles.reserve(kBatch);
            std::vector<rb::RigidBodyPose> poses(kBatch);
            std::vector<rb::RigidBodyPose> targets(kBatch);
            for (std::size_t i = 0; i < kBatch; ++i)
            {
                handles.push_back(mgr.create_rigid_body(
                    kinematic_desc(static_cast<float>(i % 100u), 0.0f, static_cast<float>(i / 100u), i)));
                poses[i].position = make_pos(static_cast<float>(i % 100u) + 0.5f, 0.0f, static_cast<float>(i / 100u));
                targets[i].position = make_pos(static_cast<float>(i % 100u) + 1.5f, 0.0f, static_cast<float>(i / 100u) + 0.5f);
            }
            report.check(mgr.size() == kBatch, "baseline.kinematic_setup", "bodies=" + std::to_string(mgr.size()));
            auto set_poses_round = [&mgr, &handles, &poses]() -> double
            {
                const std::size_t written = mgr.set_kinematic_poses(
                    std::span<const rb::RigidBodyHandle>{ handles }, std::span<const rb::RigidBodyPose>{ poses });
                return static_cast<double>(written);
            };
            measure_item(report, "physics.kinematic.set_poses", "bodies=10000,batch=10000",
                         "body", static_cast<double>(kBatch), kWarmupRounds, kRounds, no_reset, set_poses_round);
            auto move_round = [&mgr, &handles, &targets]() -> double
            {
                std::uint64_t moved = 0;
                for (std::size_t i = 0; i < handles.size(); ++i)
                {
                    moved += mgr.get_rigid_body(handles[i]).move_kinematic(targets[i], kDt) ? 1u : 0u;
                }
                return static_cast<double>(moved);
            };
            measure_item(report, "physics.kinematic.move", "bodies=10000,dt=1/60,path=proxy.move_kinematic",
                         "body", static_cast<double>(kBatch), kWarmupRounds, kRounds, no_reset, move_round);
        }

        // 7) 句柄随机访问
        {
            rb::RigidBodyManager mgr;
            mgr.reserve(0, 0, kBodyCount);
            std::vector<rb::RigidBodyHandle> handles;
            handles.reserve(kBodyCount);
            for (std::size_t i = 0; i < kBodyCount; ++i)
            {
                rb::DynamicBodyDesc desc = dynamic_desc(
                    make_pos(static_cast<float>(i % 100u), 0.0f, static_cast<float>(i / 100u)), 1.0f, 0.5f, i);
                desc.motion.allow_sleep = false;
                handles.push_back(mgr.create_rigid_body(desc));
            }
            report.check(mgr.size() == kBodyCount, "baseline.lookup_setup", "bodies=" + std::to_string(mgr.size()));
            auto lookup_round = [&mgr, &handles]() -> double
            {
                double sum = 0.0;
                for (std::size_t i = 0; i < 40000u; ++i)
                {
                    const std::size_t index = (i * 7919u) % handles.size();
                    sum += static_cast<double>(mgr.get_rigid_body(handles[index]).get_pose().position.y());
                }
                return sum;
            };
            measure_item(report, "physics.body.get_pose", "lookups=40000,bodies=10000,stride=7919",
                         "lookup", 40000.0, kWarmupRounds, kRounds, no_reset, lookup_round);
        }

        report.note("baseline measurement: clock=std::chrono::steady_clock; 每组 1 轮预热（不计时）+ 5 轮计时样本，"
                    "报 5 轮样本的中位数与 min/max；每组 workload 与 per_* 见对应行；"
                    "编译器/链接形态之外的构建身份（LTO、优化级别、运行库、指令集等）只能由 CMake 命令与构建日志核实，归档时另注明");
        report.note("baseline note: 只给原始工作量与耗时；无参考值、不评级（grading=none）；"
                    "v2 独立自由积分器无接触基线，不代表世界步进、接入成本或游戏性能");
    }
} // namespace PhysicsPublic
