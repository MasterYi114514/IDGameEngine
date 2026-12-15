#pragma once

/**
 *  `Sphere` 的图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据按半径为正，边界包含用 `geometry_tolerance(scale)`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/SphereCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Sphere.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Calculation/Geometry/SphereCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Detail
{
    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec3` / `Position`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     *  @note 各 `XxxCalcImpl.hpp` 各自持有一份：不新建 `Detail/` 实现头，公开头之间也不互相依赖
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float sphere_calc_scale(const ValueTypes&... values) noexcept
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

namespace ID::Math::Geometry3D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Sphere& sphere) noexcept
    {
        return !(sphere.radius > 0.0f);
    }

    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Sphere& sphere) noexcept
    {
        const Vec3 radius{ sphere.radius, sphere.radius, sphere.radius };
        return AABB<AABBDataStructure::MinMax>{ sphere.center - radius, sphere.center + radius };
    }

    ID_FORCEINLINE constexpr Position closest_point(const Sphere& sphere, const Position& point) noexcept
    {
        if (is_degenerate(sphere))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        const Vec3 offset = point - sphere.center;
        const float distance_sq = offset.length_squared();
        if (distance_sq <= sphere.radius * sphere.radius)
        {
            return point;
        }

        // 球外：distance_sq > radius² > 0，开方后的除数恒大于 0
        const float length = sqrt(distance_sq);
        return sphere.center + offset * (sphere.radius / length);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Sphere& sphere, const Position& point) noexcept
    {
        // 退化球由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(sphere, point)).length_squared();
    }

    ID_FORCEINLINE constexpr float distance(const Sphere& sphere, const Position& point) noexcept
    {
        return sqrt(distance_squared(sphere, point));
    }

    ID_FORCEINLINE constexpr bool contains(const Sphere& sphere, const Position& point) noexcept
    {
        const float tolerance = geometry_tolerance(::ID::Math::Detail::sphere_calc_scale(sphere.center, sphere.radius, point));
        return distance_squared(sphere, point) <= tolerance * tolerance;
    }
} // namespace ID::Math::Geometry3D
