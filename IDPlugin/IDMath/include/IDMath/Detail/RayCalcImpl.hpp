#pragma once

/**
 *  `Ray` 的图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里定义。
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方，边界包含用 `geometry_tolerance(scale)`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/RayCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Ray.hpp"
#include "IDMath/Geometry/3D/Ray.hpp"
#include "IDMath/Calculation/Geometry/RayCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Detail
{
    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec2` / `Vec3` / `Position`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     *  @note 各 `XxxCalcImpl.hpp` 各自持有一份：不新建 `Detail/` 实现头，公开头之间也不互相依赖
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float ray_calc_scale(const ValueTypes&... values) noexcept
    {
        float scale = 0.0f;
        const auto accumulate = [&scale](const auto& value) constexpr noexcept
        {
            using PlainType = std::remove_cvref_t<decltype(value)>;
            if constexpr (std::is_arithmetic_v<PlainType>)
            {
                const float magnitude = abs(static_cast<float>(value));
                if (magnitude > scale)
                {
                    scale = magnitude;
                }
            }
            else
            {
                for (std::size_t i = 0; i < PlainType::kDimension; ++i)
                {
                    const float magnitude = abs(static_cast<float>(value[i]));
                    if (magnitude > scale)
                    {
                        scale = magnitude;
                    }
                }
            }
        };
        (accumulate(values), ...);
        return scale;
    }
} // namespace ID::Math::Detail

namespace ID::Math::Geometry2D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Ray& ray) noexcept
    {
        return !(ray.direction.length_squared() > kGeometryZeroToleranceSquared);
    }

    ID_FORCEINLINE constexpr Position closest_point(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        const float t = max((point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction), 0.0f);
        return ray.origin + ray.direction * t;
    }

    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Position& point) noexcept
    {
        // 退化射线由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(ray, point)).length_squared();
    }

    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Position& point) noexcept
    {
        return sqrt(distance_squared(ray, point));
    }

    ID_FORCEINLINE constexpr bool contains(const Ray& ray, const Position& point) noexcept
    {
        const float tolerance = geometry_tolerance(::ID::Math::Detail::ray_calc_scale(ray.origin, ray.direction, point));
        return distance_squared(ray, point) <= tolerance * tolerance;
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Ray& ray) noexcept
    {
        return !(ray.direction.length_squared() > kGeometryZeroToleranceSquared);
    }

    ID_FORCEINLINE constexpr Position closest_point(const Ray& ray, const Position& point) noexcept
    {
        if (is_degenerate(ray))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        const float t = max((point - ray.origin).dot(ray.direction) / ray.direction.dot(ray.direction), 0.0f);
        return ray.origin + ray.direction * t;
    }

    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Position& point) noexcept
    {
        // 退化射线由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(ray, point)).length_squared();
    }

    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Position& point) noexcept
    {
        return sqrt(distance_squared(ray, point));
    }

    ID_FORCEINLINE constexpr bool contains(const Ray& ray, const Position& point) noexcept
    {
        const float tolerance = geometry_tolerance(::ID::Math::Detail::ray_calc_scale(ray.origin, ray.direction, point));
        return distance_squared(ray, point) <= tolerance * tolerance;
    }
} // namespace ID::Math::Geometry3D
