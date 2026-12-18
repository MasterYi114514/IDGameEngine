#pragma once

/**
 *  `Sphere` 的图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  D6 语义：退化（`!(radius > 0)` 或非有限分量）或非有限输入统一走失败通道——
 *  `contains` 返回 `false`，其余数值 / 图元查询返回 NaN 分量。
 *
 *  本类型 `distance_squared` 对球外点内部含一次开方（`(|p - c| - r)²`），与 `closest_point`
 *  同源；README 中"distance_squared 内部不开方"的说法不适用于 `Circle` / `Sphere`。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据按半径为正与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/SphereCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Sphere.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Calculation/Geometry/SphereCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Container/MatrixCalc.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"

#include <limits>

namespace ID::Math::Geometry3D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Sphere& sphere) noexcept
    {
        if (!::ID::Math::Detail::geo_all_finite(sphere.center, sphere.radius))
        {
            return true;
        }
        return !(sphere.radius > 0.0f);
    }

    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Sphere& sphere) noexcept
    {
        const Vec3 radius{ sphere.radius, sphere.radius, sphere.radius };
        return AABB<AABBDataStructure::MinMax>{ sphere.center - radius, sphere.center + radius };
    }

    ID_FORCEINLINE constexpr float volume(const Sphere& sphere) noexcept
    {
        if (is_degenerate(sphere))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return (4.0f / 3.0f) * kPi<float> * sphere.radius * sphere.radius * sphere.radius;
    }

    ID_FORCEINLINE constexpr float surface_area(const Sphere& sphere) noexcept
    {
        if (is_degenerate(sphere))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return 4.0f * kPi<float> * sphere.radius * sphere.radius;
    }

    ID_FORCEINLINE constexpr float diameter(const Sphere& sphere) noexcept
    {
        if (is_degenerate(sphere))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return 2.0f * sphere.radius;
    }

    ID_FORCEINLINE constexpr Position closest_point_on_boundary(const Sphere& sphere, const Position& point) noexcept
    {
        if (is_degenerate(sphere) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        const Vec3 offset = point - sphere.center;
        const float distance_sq = offset.length_squared();
        if (!(distance_sq > 0.0f))
        {
            // 点与球心重合：约定取局部 +X 方向的边界点
            return sphere.center + Vec3{ sphere.radius, 0.0f, 0.0f };
        }
        const float length = sqrt(distance_sq);
        return sphere.center + offset * (sphere.radius / length);
    }

    ID_FORCEINLINE constexpr Position closest_point(const Sphere& sphere, const Position& point) noexcept
    {
        if (is_degenerate(sphere) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        const Vec3 offset = point - sphere.center;
        const float distance_sq = offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, sphere.radius * sphere.radius))
        {
            return point;
        }

        // 球外：distance_sq > radius² > 0，开方后的除数恒大于 0
        const float length = sqrt(distance_sq);
        return sphere.center + offset * (sphere.radius / length);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Sphere& sphere, const Position& point) noexcept
    {
        if (is_degenerate(sphere) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        const Vec3 offset = point - sphere.center;
        const float distance_sq = offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, sphere.radius * sphere.radius))
        {
            return 0.0f;
        }
        // 球外点：内部含一次开方，公式 (|p - c| - r)²
        const float delta = sqrt(distance_sq) - sphere.radius;
        return delta * delta;
    }

    ID_FORCEINLINE constexpr float distance(const Sphere& sphere, const Position& point) noexcept
    {
        return sqrt(distance_squared(sphere, point));
    }

    ID_FORCEINLINE constexpr bool contains(const Sphere& sphere, const Position& point) noexcept
    {
        if (is_degenerate(sphere) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        const Vec3 offset = point - sphere.center;
        const float distance_sq = offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, sphere.radius * sphere.radius))
        {
            return true;
        }
        const float delta = sqrt(distance_sq) - sphere.radius;
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(sphere.center, sphere.radius, point));
        return ::ID::Math::Detail::less_equal(delta * delta, tolerance * tolerance);
    }

    ID_FORCEINLINE constexpr Sphere transformed(const Matrix<float, 4, 4>& matrix, const Sphere& sphere) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Sphere failed{ Position{ nan_value, nan_value, nan_value }, nan_value };
        if (!is_affine(matrix) || is_degenerate(sphere))
        {
            return failed;
        }

        // 线性部分的三列：列向量语义下 M * v 的三个基向量像
        const Vec3 column0{ matrix(0, 0), matrix(1, 0), matrix(2, 0) };
        const Vec3 column1{ matrix(0, 1), matrix(1, 1), matrix(2, 1) };
        const Vec3 column2{ matrix(0, 2), matrix(1, 2), matrix(2, 2) };
        const float length_sq0 = column0.length_squared();
        const float length_sq1 = column1.length_squared();
        const float length_sq2 = column2.length_squared();
        if (!::ID::Math::Detail::geo_all_finite(length_sq0, length_sq1, length_sq2)
            || !(length_sq0 > 0.0f) || !(length_sq1 > 0.0f) || !(length_sq2 > 0.0f))
        {
            return failed;
        }
        const float length0 = sqrt(length_sq0);
        const float length1 = sqrt(length_sq1);
        const float length2 = sqrt(length_sq2);
        const float max_length = max(max(length0, length1), length2);
        const float min_length = min(min(length0, length1), length2);
        if (!::ID::Math::Detail::less_equal(max_length - min_length, kGeometryRelativeEpsilon * max_length))
        {
            return failed;
        }
        if (!::ID::Math::Detail::less_equal(abs(column0.dot(column1)), kGeometryRelativeEpsilon * length0 * length1)
            || !::ID::Math::Detail::less_equal(abs(column0.dot(column2)), kGeometryRelativeEpsilon * length0 * length2)
            || !::ID::Math::Detail::less_equal(abs(column1.dot(column2)), kGeometryRelativeEpsilon * length1 * length2))
        {
            return failed;
        }
        // 只接受 s > 0 的均匀缩放 + 旋转（det > 0），镜像统一返回失败
        const float determinant = column0.dot(column1.cross(column2));
        if (!::ID::Math::Detail::less(0.0f, determinant))
        {
            return failed;
        }

        Position new_center{};
        if (!transform_point(matrix, sphere.center, new_center) || !::ID::Math::Detail::geo_all_finite(new_center))
        {
            return failed;
        }
        const float new_radius = sphere.radius * length0;
        if (!::ID::Math::Detail::geo_value_is_finite(new_radius))
        {
            return failed;
        }
        return Sphere{ new_center, new_radius };
    }
} // namespace ID::Math::Geometry3D
