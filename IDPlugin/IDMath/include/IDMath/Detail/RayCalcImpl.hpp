#pragma once

/**
 *  `Ray` 的图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里定义。
 *
 *  D6 语义：退化（零方向 / 非有限分量）或非有限输入统一走失败通道——`contains` 返回 `false`，
 *  其余数值 / 图元查询返回 NaN 分量。投影参数用 NaN 安全的比较夹取下界，避免 `max(NaN, 0)` 归零。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/RayCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Ray.hpp"
#include "IDMath/Geometry/3D/Ray.hpp"
#include "IDMath/Calculation/Geometry/RayCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"

#include <limits>

namespace ID::Math::Geometry2D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Ray& ray) noexcept
    {
        if (!::ID::Math::Detail::geo_all_finite(ray.origin, ray.direction))
        {
            return true;
        }
        return !(ray.direction.length_squared() > kGeometryZeroToleranceSquared);
    }

    ID_FORCEINLINE constexpr Position origin_of(const Ray& ray) noexcept
    {
        return ray.origin;
    }

    ID_FORCEINLINE constexpr Vec2 direction_of(const Ray& ray) noexcept
    {
        return ray.direction;
    }

    ID_FORCEINLINE constexpr Position point_at(const Ray& ray, float t) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_value_is_finite(t))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        return ray.origin + ray.direction * t;
    }

    ID_FORCEINLINE constexpr float parameter_of(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return (point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction);
    }

    ID_FORCEINLINE constexpr Position closest_point(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        float t = (point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction);
        // 用 NaN 安全的 less 夹取下界：t 为 NaN 时保持 NaN 传播，不归零
        if (::ID::Math::Detail::less(t, 0.0f))
        {
            t = 0.0f;
        }
        return ray.origin + ray.direction * t;
    }

    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        float t = (point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction);
        if (::ID::Math::Detail::less(t, 0.0f))
        {
            t = 0.0f;
        }
        const Position nearest = ray.origin + ray.direction * t;
        return (point - nearest).length_squared();
    }

    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Position& point) noexcept
    {
        return sqrt(distance_squared(ray, point));
    }

    ID_FORCEINLINE constexpr bool contains(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        float t = (point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction);
        if (::ID::Math::Detail::less(t, 0.0f))
        {
            t = 0.0f;
        }
        const Position nearest = ray.origin + ray.direction * t;
        const float distance_sq = (point - nearest).length_squared();

        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(ray.origin, ray.direction, point));
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

    ID_FORCEINLINE constexpr float signed_distance(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Vec2 offset = point - ray.origin;
        const float cross_value = ray.direction[0] * offset[1] - ray.direction[1] * offset[0];
        return cross_value / sqrt(ray.direction.length_squared());
    }

    ID_FORCEINLINE constexpr Vec2 left_normal(const Ray& ray) noexcept
    {
        if (is_degenerate(ray))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec2{ nan_value, nan_value };
        }
        const float inverse_length = 1.0f / sqrt(ray.direction.length_squared());
        return Vec2{ -ray.direction[1] * inverse_length, ray.direction[0] * inverse_length };
    }

    ID_FORCEINLINE constexpr PlaneSide side_of(const Ray& ray, const Position& point, float tolerance) noexcept
    {
        const float signed_value = signed_distance(ray, point);
        if (::ID::Math::Detail::less(tolerance, signed_value))
        {
            return PlaneSide::Positive;
        }
        if (::ID::Math::Detail::less(signed_value, -tolerance))
        {
            return PlaneSide::Negative;
        }
        return PlaneSide::OnPlane;
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Ray& ray) noexcept
    {
        if (!::ID::Math::Detail::geo_all_finite(ray.origin, ray.direction))
        {
            return true;
        }
        return !(ray.direction.length_squared() > kGeometryZeroToleranceSquared);
    }

    ID_FORCEINLINE constexpr Position origin_of(const Ray& ray) noexcept
    {
        return ray.origin;
    }

    ID_FORCEINLINE constexpr Vec3 direction_of(const Ray& ray) noexcept
    {
        return ray.direction;
    }

    ID_FORCEINLINE constexpr Position point_at(const Ray& ray, float t) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_value_is_finite(t))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }
        return ray.origin + ray.direction * t;
    }

    ID_FORCEINLINE constexpr float parameter_of(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return (point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction);
    }

    ID_FORCEINLINE constexpr Position closest_point(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        float t = (point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction);
        // 用 NaN 安全的 less 夹取下界：t 为 NaN 时保持 NaN 传播，不归零
        if (::ID::Math::Detail::less(t, 0.0f))
        {
            t = 0.0f;
        }
        return ray.origin + ray.direction * t;
    }

    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        float t = (point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction);
        if (::ID::Math::Detail::less(t, 0.0f))
        {
            t = 0.0f;
        }
        const Position nearest = ray.origin + ray.direction * t;
        return (point - nearest).length_squared();
    }

    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Position& point) noexcept
    {
        return sqrt(distance_squared(ray, point));
    }

    ID_FORCEINLINE constexpr bool contains(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        float t = (point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction);
        if (::ID::Math::Detail::less(t, 0.0f))
        {
            t = 0.0f;
        }
        const Position nearest = ray.origin + ray.direction * t;
        const float distance_sq = (point - nearest).length_squared();

        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(ray.origin, ray.direction, point));
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }
} // namespace ID::Math::Geometry3D
