#include "BodyStorage.hpp"

namespace ID::Physics::RigidBody
{
    namespace
    {
        bool valid_sleep(const SleepSettings& settings) noexcept
        {
            return settings.linear_threshold >= 0 && std::isfinite(settings.linear_threshold)
                && settings.angular_threshold >= 0 && std::isfinite(settings.angular_threshold)
                && settings.delay >= 0 && std::isfinite(settings.delay);
        }

        // 速度平方在 double 中求和：分量都是有限 float，平方与两项和都不溢出也不下溢（阈值比较用）。
        double squared_length(const Vec3& v) noexcept
        {
            const double x = static_cast<double>(v.x());
            const double y = static_cast<double>(v.y());
            const double z = static_cast<double>(v.z());
            return x * x + y * y + z * z;
        }

        // 世界角速度左乘。小角度展开 sin(x)/x 和 cos(x)，避免常见固定步长下的三角函数。
        Quat advance(const Quat& q, const Vec3& omega, float dt) noexcept
        {
            const Vec3 half = omega * (0.5f * dt);
            const float x2 = half.length_squared();
            if (x2 < 0.01f)
            {
                const float sinc = 1.0f + x2 * (-1.0f / 6.0f + x2 / 120.0f);
                const float cosine = 1.0f + x2 * (-0.5f + x2 / 24.0f);
                return (Quat{half * sinc, cosine} * q).normalized();
            }
            const float x = std::sqrt(x2);
            return (Quat{half * (std::sin(x) / x), std::cos(x)} * q).normalized();
        }

        void integrate_rotation(Detail::Pool& p, std::uint32_t i, float dt) noexcept
        {
            auto& omega = p.velocities[i].angular;
            if (omega == Vec3{}) return;
            auto& q = p.poses[i].rotation;
            const auto& inertia = p.masses[i].inertia;
            if (inertia.x() == inertia.y() && inertia.y() == inertia.z())
            {
                q = advance(q, omega, dt);
                return;
            }

            // 非球对称刚体在无外力矩时守恒的是世界角动量，而非角速度。
            // 用半步姿态估计中点角速度，更新姿态后再从同一角动量还原角速度。
            const auto& inverse = p.inverses[i];
            const Vec3 momentum = q.rotate(q.conjugate().rotate(omega) * inertia);
            const auto mid = advance(q, omega, 0.5f * dt);
            q = advance(q, inverse.apply_inertia(mid, momentum), dt);
            omega = inverse.apply_inertia(q, momentum);
        }

        void integrate_active_velocities(Detail::Pool& p, float dt, Vec3 gravity,
                                         std::uint32_t first, std::uint32_t end) noexcept
        {
            // 无句柄查询、无临时数组；静止无力矩时不读姿态列。
            for (auto i = first; i < end; ++i)
            {
                auto& v = p.velocities[i];
                const auto& inv = p.inverses[i];
                const auto& m = p.motions[i];
                auto& f = p.forces[i];
                v.linear += (gravity * m.gravity_scale + f.force * inv.mass) * dt;
                if (f.torque != Vec3{})
                    v.angular += inv.apply_inertia(p.poses[i].rotation, f.torque) * dt;
                v.linear *= 1.0f / (1.0f + m.linear_damping * dt);
                v.angular *= 1.0f / (1.0f + m.angular_damping * dt);
                f = {};
            }
        }

        void integrate_active_poses(Detail::Pool& p, float dt, std::uint32_t first, std::uint32_t end) noexcept
        {
            if (p.type == RigidBodyType::Kinematic)
            {
                for (auto i = first; i < end; ++i)
                {
                    const auto& v = p.velocities[i];
                    auto& pose = p.poses[i];
                    pose.position += v.linear * dt;
                    if (v.angular != Vec3{}) pose.rotation = advance(pose.rotation, v.angular, dt);
                }
                return;
            }
            for (auto i = first; i < end; ++i)
            {
                p.poses[i].position += p.velocities[i].linear * dt;
                integrate_rotation(p, i, dt);
            }
        }

        void integrate_all_poses(Detail::BodyStorage& store, float dt) noexcept
        {
            auto& k = store.pool(RigidBodyType::Kinematic);
            auto& d = store.dynamics();
            integrate_active_poses(k, dt, 0, k.active);
            integrate_active_poses(d, dt, 0, d.active);
        }

        void sleep_quiet_bodies(Detail::BodyStorage& store, float dt, const SleepSettings& settings) noexcept
        {
            auto& p = store.dynamics();
            // 阈值平方与速度平方在 double 里算：有限 float 阈值与速度在 double 中不会溢出或下溢，
            // 放在 float 里会让大阈值平方成 inf（任何速度都被判为静止）或小速度平方下溢成 0。
            const double linear_threshold = static_cast<double>(settings.linear_threshold);
            const double angular_threshold = static_cast<double>(settings.angular_threshold);
            const double linear2 = linear_threshold * linear_threshold;
            const double angular2 = angular_threshold * angular_threshold;
            // 后向遍历，补进来的活跃行已经处理过，不会为它重复累计时间。
            for (std::uint32_t end = p.active; end != 0; --end)
            {
                const auto i = end - 1;
                if (!p.motions[i].allow_sleep) continue;
                const auto& v = p.velocities[i];
                if (squared_length(v.linear) > linear2 || squared_length(v.angular) > angular2)
                {
                    p.quiet_time[i] = 0;
                    continue;
                }
                p.quiet_time[i] += dt;
                if (p.quiet_time[i] >= settings.delay) store.sleep(i);
            }
        }
    } // namespace

    bool RigidBodyManager::integrate_velocities(float dt, const Vec3& gravity) noexcept
    {
        return integrate_velocities(dt, gravity, 0, m_storage->dynamics().active);
    }

    bool RigidBodyManager::integrate_velocities(float dt, const Vec3& gravity,
                                               std::size_t first, std::size_t count) noexcept
    {
        auto& p = m_storage->dynamics();
        if (!Detail::valid_dt(dt) || !Detail::finite(gravity) || first > p.active || count > p.active - first)
            return false;
        integrate_active_velocities(p, dt, gravity, static_cast<std::uint32_t>(first),
                                    static_cast<std::uint32_t>(first + count));
        return true;
    }

    bool RigidBodyManager::integrate_poses(float dt) noexcept
    {
        if (!Detail::valid_dt(dt)) return false;
        integrate_all_poses(*m_storage, dt);
        return true;
    }

    bool RigidBodyManager::integrate_poses(float dt, RigidBodyType type, std::size_t first, std::size_t count) noexcept
    {
        if (!Detail::valid_dt(dt) || (type != RigidBodyType::Dynamic && type != RigidBodyType::Kinematic))
            return false;
        auto& p = m_storage->pool(type);
        if (first > p.active || count > p.active - first) return false;
        integrate_active_poses(p, dt, static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(first + count));
        return true;
    }

    bool RigidBodyManager::update_sleep(float dt, const SleepSettings& settings) noexcept
    {
        if (!Detail::valid_dt(dt) || !valid_sleep(settings)) return false;
        sleep_quiet_bodies(*m_storage, dt, settings);
        return true;
    }

    bool RigidBodyManager::step(float dt, const Vec3& gravity, const SleepSettings& settings) noexcept
    {
        if (!Detail::valid_dt(dt) || !Detail::finite(gravity) || !valid_sleep(settings)) return false;
        auto& p = m_storage->dynamics();
        integrate_active_velocities(p, dt, gravity, 0, p.active);
        integrate_all_poses(*m_storage, dt);
        sleep_quiet_bodies(*m_storage, dt, settings);
        return true;
    }
} // namespace ID::Physics::RigidBody
