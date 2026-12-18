#pragma once

/**
 *  `Plane` 的 `convert_structure` 特化与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  平面方程固定为 `dot(normal, x) + offset == 0`（`x` 是空间点坐标）：
 *  - `PointAndNormal → NormalAndOffset`：`offset = −dot(normal, point)`；
 *  - `NormalAndOffset → PointAndNormal`：取法向上离原点最近的点
 *    `point = normal * (−offset / dot(normal, normal))`，`normal` 正负与长度原样保留。
 *
 *  `normal` 为零向量属退化输入：第二式按浮点语义产生 NaN 分量（数据层没有失败通道）。
 *  图元运算对退化平面与非有限输入统一返回失败通道（`contains` 为 `false`，其余为 NaN）。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/PlaneCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Calculation/Geometry/PlaneCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Container/MatrixCalc.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

#include <limits>

namespace ID::Math::Geometry3D
{
    using PlanePN = Plane<PlaneDataStructure::PointAndNormal>;
    using PlaneNO = Plane<PlaneDataStructure::NormalAndOffset>;

    template <>
    ID_FORCEINLINE constexpr PlaneNO convert_structure<PlaneDataStructure::PointAndNormal, PlaneDataStructure::NormalAndOffset>(const PlanePN& plane) noexcept
    {
        return PlaneNO{ plane.normal, -plane.normal.dot(plane.point) };
    }

    template <>
    ID_FORCEINLINE constexpr PlanePN convert_structure<PlaneDataStructure::NormalAndOffset, PlaneDataStructure::PointAndNormal>(const PlaneNO& plane) noexcept
    {
        // 只有零法向量会让 dot(normal, normal) 为 0，此时按 IEEE754 得到 ±inf / NaN，
        // 与 `Vector::normalized()` 对退化输入的口径一致：不设失败通道，调用方保证非零
        const float scale = -plane.offset / plane.normal.dot(plane.normal);
        return PlanePN{ Position{ plane.normal * scale }, plane.normal };
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Plane<DataStructure>& plane) noexcept
    {
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            if (!::ID::Math::Detail::geo_all_finite(plane.point, plane.normal))
            {
                return true;
            }
        }
        else
        {
            if (!::ID::Math::Detail::geo_all_finite(plane.normal, plane.offset))
            {
                return true;
            }
        }
        return !(plane.normal.length_squared() > kGeometryZeroToleranceSquared);
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 normal(const Plane<DataStructure>& plane) noexcept
    {
        return plane.normal;
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float offset(const Plane<DataStructure>& plane) noexcept
    {
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            return -plane.normal.dot(plane.point);
        }
        else
        {
            return plane.offset;
        }
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr PlaneNO normalized(const Plane<DataStructure>& plane) noexcept
    {
        if (is_degenerate(plane))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return PlaneNO{ Vec3{ nan_value, nan_value, nan_value }, nan_value };
        }

        const float inverse_length = 1.0f / sqrt(plane.normal.length_squared());
        return PlaneNO{ plane.normal * inverse_length, offset(plane) * inverse_length };
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Plane<DataStructure> flipped(const Plane<DataStructure>& plane) noexcept
    {
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            return PlanePN{ plane.point, -plane.normal };
        }
        else
        {
            return PlaneNO{ -plane.normal, -plane.offset };
        }
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float signed_distance(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        if (is_degenerate(plane) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const float signed_term = plane.normal.dot(point) + offset(plane);
        return signed_term / sqrt(plane.normal.length_squared());
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr PlaneSide side_of(const Plane<DataStructure>& plane, const Position& point, float tolerance) noexcept
    {
        const float signed_value = signed_distance(plane, point);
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

    ID_FORCEINLINE constexpr PlanePN from_points(const Position& p0, const Position& p1, const Position& p2) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        if (!::ID::Math::Detail::geo_all_finite(p0, p1, p2))
        {
            return PlanePN{ Position{ nan_value, nan_value, nan_value }, Vec3{ nan_value, nan_value, nan_value } };
        }

        const Vec3 edge_ab = p1 - p0;
        const Vec3 edge_ac = p2 - p0;
        const Vec3 cross_value = edge_ab.cross(edge_ac);
        const float cross_length = cross_value.length();
        const float ab_length = edge_ab.length();
        const float ac_length = edge_ac.length();
        if (!::ID::Math::Detail::geo_all_finite(cross_value, cross_length, ab_length, ac_length))
        {
            return PlanePN{ Position{ nan_value, nan_value, nan_value }, Vec3{ nan_value, nan_value, nan_value } };
        }
        // 与 Triangle 退化判据同一尺度无关相对判据
        if (!(cross_length > kGeometryRelativeEpsilon * ab_length * ac_length))
        {
            return PlanePN{ Position{ nan_value, nan_value, nan_value }, Vec3{ nan_value, nan_value, nan_value } };
        }
        return PlanePN{ p0, cross_value };
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 project_vector(const Plane<DataStructure>& plane, const Vec3& vector) noexcept
    {
        if (is_degenerate(plane) || !::ID::Math::Detail::geo_all_finite(vector))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec3{ nan_value, nan_value, nan_value };
        }
        const Vec3 normal_value = plane.normal;
        return vector - normal_value * (normal_value.dot(vector) / normal_value.dot(normal_value));
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 reflect_vector(const Plane<DataStructure>& plane, const Vec3& vector) noexcept
    {
        if (is_degenerate(plane) || !::ID::Math::Detail::geo_all_finite(vector))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec3{ nan_value, nan_value, nan_value };
        }
        const Vec3 normal_value = plane.normal;
        return vector - normal_value * ((2.0f * normal_value.dot(vector)) / normal_value.dot(normal_value));
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr PlaneNO transformed(const Matrix<float, 4, 4>& matrix, const Plane<DataStructure>& plane) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const PlaneNO failed{ Vec3{ nan_value, nan_value, nan_value }, nan_value };
        if (is_degenerate(plane) || !is_affine(matrix))
        {
            return failed;
        }

        Matrix<float, 3, 3> normal_matrix(kUninitialized);
        if (!try_normal_matrix(matrix, normal_matrix))
        {
            return failed;
        }
        const Vec3 transformed_normal = transform_normal(normal_matrix, plane.normal);

        PlanePN source_plane{};
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            source_plane = plane;
        }
        else
        {
            source_plane = convert_structure<PlaneDataStructure::NormalAndOffset, PlaneDataStructure::PointAndNormal>(plane);
        }
        if (!::ID::Math::Detail::geo_all_finite(source_plane.point))
        {
            return failed;
        }

        Position transformed_point{};
        if (!transform_point(matrix, source_plane.point, transformed_point))
        {
            return failed;
        }

        const float transformed_offset = -transformed_normal.dot(transformed_point);
        if (!::ID::Math::Detail::geo_all_finite(transformed_normal, transformed_offset))
        {
            return failed;
        }
        return PlaneNO{ transformed_normal, transformed_offset };
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        if (is_degenerate(plane) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        float signed_term = 0.0f;
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            signed_term = plane.normal.dot(point - plane.point);
        }
        else
        {
            // 等价于先按 convert_structure 转 PointAndNormal 再取正交投影，但省去一次点构造与除法
            signed_term = plane.normal.dot(point) + plane.offset;
        }

        return point - plane.normal * (signed_term / plane.normal.dot(plane.normal));
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        if (is_degenerate(plane) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        float signed_term = 0.0f;
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            signed_term = plane.normal.dot(point - plane.point);
        }
        else
        {
            signed_term = plane.normal.dot(point) + plane.offset;
        }

        return (signed_term * signed_term) / plane.normal.dot(plane.normal);
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        return sqrt(distance_squared(plane, point));
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        if (is_degenerate(plane) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        float scale = 0.0f;
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            scale = ::ID::Math::Detail::geo_calc_scale(plane.normal, plane.point, point);
        }
        else
        {
            scale = ::ID::Math::Detail::geo_calc_scale(plane.normal, plane.offset, point);
        }
        const float tolerance = geometry_tolerance(scale);
        return ::ID::Math::Detail::less_equal(distance_squared(plane, point), tolerance * tolerance);
    }
} // namespace ID::Math::Geometry3D

namespace ID::Math::Detail
{
    /**
     *  @brief `Plane<NormalAndOffset>` 的探针样本
     *  @return 法向量为 (0, 0, 1)、偏移为 0 的平面
     *  @note 零法向量在本图元里是退化输入，拿值初始化的 `PlaneNO{}` 去常量求值
     *        `NormalAndOffset → PointAndNormal` 会做 0/0 而求值失败（`Geometry/3D/Plane.hpp` 已声明
     *        那是退化输入而非实现缺陷），因此这里给出满足前置条件的样本。
     */
    template <>
    consteval Geometry3D::PlaneNO geo_check_probe<Geometry3D::PlaneNO>() noexcept
    {
        return Geometry3D::PlaneNO{ Vec3{ 0.0f, 0.0f, 1.0f }, 0.0f };
    }

    static_assert(
        GeoCalcChecker<Geometry3D::PlaneDataStructure, Geometry3D::Plane,
                       Geometry3D::PlaneDataStructure::PointAndNormal,
                       Geometry3D::PlaneDataStructure::NormalAndOffset>(),
        "Geometry3D::Plane 的 convert_structure 未实现全部有向组合");
} // namespace ID::Math::Detail
