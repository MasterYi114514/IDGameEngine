#pragma once

/**
 *  `Circle` 的图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  D6 语义：退化（`!(radius > 0)` 或非有限分量）或非有限输入统一走失败通道——
 *  `contains` 返回 `false`，其余数值 / 图元查询返回 NaN 分量。
 *
 *  本类型 `distance_squared` 对圆外点内部含一次开方（`(|p - c| - r)²`），与 `closest_point`
 *  同源；README 中"distance_squared 内部不开方"的说法不适用于 `Circle` / `Sphere`。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据按半径为正与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/CircleCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Circle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Calculation/Geometry/CircleCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Container/MatrixCalc.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"

#include <limits>

namespace ID::Math::Geometry2D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Circle& circle) noexcept
    {
        if (!::ID::Math::Detail::geo_all_finite(circle.center, circle.radius))
        {
            return true;
        }
        return !(circle.radius > 0.0f);
    }

    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Circle& circle) noexcept
    {
        const Vec2 radius{ circle.radius, circle.radius };
        return AABB<AABBDataStructure::MinMax>{ circle.center - radius, circle.center + radius };
    }

    ID_FORCEINLINE constexpr float area(const Circle& circle) noexcept
    {
        if (is_degenerate(circle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return kPi<float> * circle.radius * circle.radius;
    }

    ID_FORCEINLINE constexpr float circumference(const Circle& circle) noexcept
    {
        if (is_degenerate(circle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return 2.0f * kPi<float> * circle.radius;
    }

    ID_FORCEINLINE constexpr float diameter(const Circle& circle) noexcept
    {
        if (is_degenerate(circle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return 2.0f * circle.radius;
    }

    ID_FORCEINLINE constexpr Position closest_point_on_boundary(const Circle& circle, const Position& point) noexcept
    {
        if (is_degenerate(circle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        const Vec2 offset = point - circle.center;
        const float distance_sq = offset.length_squared();
        if (!(distance_sq > 0.0f))
        {
            // 点与圆心重合：约定取局部 +X 方向的边界点
            return circle.center + Vec2{ circle.radius, 0.0f };
        }
        const float length = sqrt(distance_sq);
        return circle.center + offset * (circle.radius / length);
    }

    ID_FORCEINLINE constexpr Position closest_point(const Circle& circle, const Position& point) noexcept
    {
        if (is_degenerate(circle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        const Vec2 offset = point - circle.center;
        const float distance_sq = offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, circle.radius * circle.radius))
        {
            return point;
        }

        // 圆外：distance_sq > radius² > 0，开方后的除数恒大于 0
        const float length = sqrt(distance_sq);
        return circle.center + offset * (circle.radius / length);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Circle& circle, const Position& point) noexcept
    {
        if (is_degenerate(circle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        const Vec2 offset = point - circle.center;
        const float distance_sq = offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, circle.radius * circle.radius))
        {
            return 0.0f;
        }
        // 圆外点：内部含一次开方，公式 (|p - c| - r)²
        const float delta = sqrt(distance_sq) - circle.radius;
        return delta * delta;
    }

    ID_FORCEINLINE constexpr float distance(const Circle& circle, const Position& point) noexcept
    {
        return sqrt(distance_squared(circle, point));
    }

    ID_FORCEINLINE constexpr bool contains(const Circle& circle, const Position& point) noexcept
    {
        if (is_degenerate(circle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        const Vec2 offset = point - circle.center;
        const float distance_sq = offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, circle.radius * circle.radius))
        {
            return true;
        }
        const float delta = sqrt(distance_sq) - circle.radius;
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(circle.center, circle.radius, point));
        return ::ID::Math::Detail::less_equal(delta * delta, tolerance * tolerance);
    }

    ID_FORCEINLINE constexpr Circle transformed(const Matrix<float, 3, 3>& matrix, const Circle& circle) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Circle failed{ Position{ nan_value, nan_value }, nan_value };
        if (!::ID::Math::Detail::geo_is_affine_2d(matrix) || is_degenerate(circle))
        {
            return failed;
        }

        // 线性部分的两列：列向量语义下 M * v 的两个基向量像
        const Vec2 column0{ matrix(0, 0), matrix(1, 0) };
        const Vec2 column1{ matrix(0, 1), matrix(1, 1) };
        const float length_sq0 = column0.length_squared();
        const float length_sq1 = column1.length_squared();
        if (!::ID::Math::Detail::geo_all_finite(length_sq0, length_sq1) || !(length_sq0 > 0.0f) || !(length_sq1 > 0.0f))
        {
            return failed;
        }
        const float length0 = sqrt(length_sq0);
        const float length1 = sqrt(length_sq1);
        const float max_length = length0 > length1 ? length0 : length1;
        // 等长（相对判据）且正交（相对判据）
        if (!::ID::Math::Detail::less_equal(abs(length0 - length1), kGeometryRelativeEpsilon * max_length))
        {
            return failed;
        }
        const float column_dot = column0.dot(column1);
        if (!::ID::Math::Detail::less_equal(abs(column_dot), kGeometryRelativeEpsilon * length0 * length1))
        {
            return failed;
        }
        // 只接受 s > 0 的均匀缩放 + 旋转（det > 0），镜像统一返回失败
        const float determinant = column0[0] * column1[1] - column0[1] * column1[0];
        if (!::ID::Math::Detail::less(0.0f, determinant))
        {
            return failed;
        }

        Position new_center{};
        if (!transform_point(matrix, circle.center, new_center) || !::ID::Math::Detail::geo_all_finite(new_center))
        {
            return failed;
        }
        const float new_radius = circle.radius * length0;
        if (!::ID::Math::Detail::geo_value_is_finite(new_radius))
        {
            return failed;
        }
        return Circle{ new_center, new_radius };
    }
} // namespace ID::Math::Geometry2D
