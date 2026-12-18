#pragma once

/**
 *  `Triangle` 的 `convert_structure` 特化与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化与定义。
 *  边向量一律从 `vertex_a` 出发：`edge_ab = vertex_b − vertex_a`、`edge_ac = vertex_c − vertex_a`。
 *
 *  最近点用 Ericson《Real-Time Collision Detection》5.1.5 的 Voronoi 区域算法：2D 直接在平面上解，
 *  3D 先按法向把参考点投影到三角形平面再用同一套区域判据。
 *
 *  D6 语义：退化判据为尺度无关相对判据 `|cross| <= kGeometryRelativeEpsilon * |ab| * |ac|` 并覆盖
 *  非有限分量；退化或非有限输入统一走失败通道——`contains` 返回 `false`，其余数值 / 图元查询返回 NaN 分量。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用相对判据与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/TriangleCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Triangle.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Calculation/Geometry/TriangleCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

#include <cstddef>
#include <limits>

namespace ID::Math::Detail
{
    template <Geometry2D::TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Geometry2D::Position triangle2_vertex(const Geometry2D::Triangle<DataStructure>& triangle, std::size_t index) noexcept
    {
        if constexpr (DataStructure == Geometry2D::TriangleDataStructure::ThreePoints)
        {
            if (index == 0)
            {
                return triangle.vertex_a;
            }
            return index == 1 ? triangle.vertex_b : triangle.vertex_c;
        }
        else
        {
            if (index == 0)
            {
                return triangle.vertex_a;
            }
            return index == 1 ? triangle.vertex_a + triangle.edge_ab : triangle.vertex_a + triangle.edge_ac;
        }
    }

    template <Geometry3D::TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Geometry3D::Position triangle3_vertex(const Geometry3D::Triangle<DataStructure>& triangle, std::size_t index) noexcept
    {
        if constexpr (DataStructure == Geometry3D::TriangleDataStructure::ThreePoints)
        {
            if (index == 0)
            {
                return triangle.vertex_a;
            }
            return index == 1 ? triangle.vertex_b : triangle.vertex_c;
        }
        else
        {
            if (index == 0)
            {
                return triangle.vertex_a;
            }
            return index == 1 ? triangle.vertex_a + triangle.edge_ab : triangle.vertex_a + triangle.edge_ac;
        }
    }

    // 提取从 vertex_a 出发的两条边（`PointAndEdges` 直接取字段，避免多做一次加减引入舍入）
    template <Geometry2D::TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr void triangle2_edges(const Geometry2D::Triangle<DataStructure>& triangle, Vec2& edge_ab, Vec2& edge_ac) noexcept
    {
        if constexpr (DataStructure == Geometry2D::TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - triangle.vertex_a;
            edge_ac = triangle.vertex_c - triangle.vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }
    }

    template <Geometry3D::TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr void triangle3_edges(const Geometry3D::Triangle<DataStructure>& triangle, Vec3& edge_ab, Vec3& edge_ac) noexcept
    {
        if constexpr (DataStructure == Geometry3D::TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - triangle.vertex_a;
            edge_ac = triangle.vertex_c - triangle.vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }
    }

    template <Geometry2D::TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Geometry2D::Position triangle2_closest_unchecked(const Geometry2D::Triangle<DataStructure>& triangle, const Geometry2D::Position& point) noexcept
    {
        const Geometry2D::Position& vertex_a = triangle.vertex_a;
        Vec2 edge_ab{};
        Vec2 edge_ac{};
        triangle2_edges(triangle, edge_ab, edge_ac);

        // Voronoi 区域判定（Ericson 5.1.5）：顶点 a / b / c、边 ab / ac / bc、内部。
        // 非退化三角形下各分母都是对应边的长度平方，恒大于 0。
        const Vec2 ap = point - vertex_a;
        const float d1 = edge_ab.dot(ap);
        const float d2 = edge_ac.dot(ap);
        if (d1 <= 0.0f && d2 <= 0.0f)
        {
            return vertex_a;
        }

        const Vec2 bp = ap - edge_ab;
        const float d3 = edge_ab.dot(bp);
        const float d4 = edge_ac.dot(bp);
        if (d3 >= 0.0f && d4 <= d3)
        {
            return vertex_a + edge_ab;
        }

        const float vc = d1 * d4 - d3 * d2;
        if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
        {
            return vertex_a + edge_ab * (d1 / (d1 - d3));
        }

        const Vec2 cp = ap - edge_ac;
        const float d5 = edge_ab.dot(cp);
        const float d6 = edge_ac.dot(cp);
        if (d6 >= 0.0f && d5 <= d6)
        {
            return vertex_a + edge_ac;
        }

        const float vb = d5 * d2 - d1 * d6;
        if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
        {
            return vertex_a + edge_ac * (d2 / (d2 - d6));
        }

        const float va = d3 * d6 - d5 * d4;
        if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
        {
            const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
            return vertex_a + edge_ab + (edge_ac - edge_ab) * w;
        }

        // 内部区：二维上最近点就是参考点本身
        return point;
    }

    // 3D 三角形最近点（区域分解）：边向量与法向由调用方给出，避免退化判定与求解各算一次
    template <Geometry3D::TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Geometry3D::Position triangle3_closest_from_frame(const Geometry3D::Triangle<DataStructure>& triangle,
                                                                             const Geometry3D::Position& point,
                                                                             const Vec3& edge_ab,
                                                                             const Vec3& edge_ac,
                                                                             const Vec3& normal) noexcept
    {
        const Geometry3D::Position& vertex_a = triangle.vertex_a;

        // 先按法向把参考点正交投影到三角形平面，再按同一套 Voronoi 区域判据求最近点
        const Geometry3D::Position plane_point = point - normal * (normal.dot(point - vertex_a) / normal.dot(normal));

        const Vec3 ap = plane_point - vertex_a;
        const float d1 = edge_ab.dot(ap);
        const float d2 = edge_ac.dot(ap);
        if (d1 <= 0.0f && d2 <= 0.0f)
        {
            return vertex_a;
        }

        const Vec3 bp = ap - edge_ab;
        const float d3 = edge_ab.dot(bp);
        const float d4 = edge_ac.dot(bp);
        if (d3 >= 0.0f && d4 <= d3)
        {
            return vertex_a + edge_ab;
        }

        const float vc = d1 * d4 - d3 * d2;
        if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
        {
            return vertex_a + edge_ab * (d1 / (d1 - d3));
        }

        const Vec3 cp = ap - edge_ac;
        const float d5 = edge_ab.dot(cp);
        const float d6 = edge_ac.dot(cp);
        if (d6 >= 0.0f && d5 <= d6)
        {
            return vertex_a + edge_ac;
        }

        const float vb = d5 * d2 - d1 * d6;
        if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
        {
            return vertex_a + edge_ac * (d2 / (d2 - d6));
        }

        const float va = d3 * d6 - d5 * d4;
        if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
        {
            const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
            return vertex_a + edge_ab + (edge_ac - edge_ab) * w;
        }

        // 内部区：最近点就是平面上的投影点
        return plane_point;
    }

    template <Geometry3D::TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Geometry3D::Position triangle3_closest_unchecked(const Geometry3D::Triangle<DataStructure>& triangle,
                                                                             const Geometry3D::Position& point) noexcept
    {
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        triangle3_edges(triangle, edge_ab, edge_ac);
        const Vec3 normal = edge_ab.cross(edge_ac);
        return triangle3_closest_from_frame(triangle, point, edge_ab, edge_ac, normal);
    }

    /**
     *  @brief 3D 三角形最近点（含退化与输入有限性判定）
     *  @return 最近点；退化三角形或点非有限时返回 NaN 分量
     *  @note 把 `is_degenerate(triangle)` 的有限性 / 共线判据与最近点求解合并成一次：边向量与法向
     *        叉积只算一次、两条边长只开方一次（原路径退化判据与求解各算一遍）；判定式与顺序不变
     */
    template <Geometry3D::TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Geometry3D::Position triangle3_closest_checked(const Geometry3D::Triangle<DataStructure>& triangle,
                                                                           const Geometry3D::Position& point) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Geometry3D::Position failed{ nan_value, nan_value, nan_value };
        if (!::ID::Math::Detail::geo_all_finite(point))
        {
            return failed;
        }
        if constexpr (DataStructure == Geometry3D::TriangleDataStructure::ThreePoints)
        {
            if (!::ID::Math::Detail::geo_all_finite(triangle.vertex_a, triangle.vertex_b, triangle.vertex_c))
            {
                return failed;
            }
        }
        else
        {
            if (!::ID::Math::Detail::geo_all_finite(triangle.vertex_a, triangle.edge_ab, triangle.edge_ac))
            {
                return failed;
            }
        }
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        triangle3_edges(triangle, edge_ab, edge_ac);
        const Vec3 normal = edge_ab.cross(edge_ac);
        const float cross_length = sqrt(normal.length_squared());
        const float ab_length = sqrt(edge_ab.length_squared());
        const float ac_length = sqrt(edge_ac.length_squared());
        // 尺度无关相对判据：|cross| <= eps * |ab| * |ac|；NaN 分量使比较为 false，按退化处理
        if (!(cross_length > kGeometryRelativeEpsilon * ab_length * ac_length))
        {
            return failed;
        }
        return triangle3_closest_from_frame(triangle, point, edge_ab, edge_ac, normal);
    }
} // namespace ID::Math::Detail

namespace ID::Math::Geometry2D
{
    using Triangle3P = Triangle<TriangleDataStructure::ThreePoints>;
    using TrianglePE = Triangle<TriangleDataStructure::PointAndEdges>;

    template <>
    ID_FORCEINLINE constexpr TrianglePE convert_structure<TriangleDataStructure::ThreePoints, TriangleDataStructure::PointAndEdges>(const Triangle3P& triangle) noexcept
    {
        return TrianglePE{ triangle.vertex_a,
                           triangle.vertex_b - triangle.vertex_a,
                           triangle.vertex_c - triangle.vertex_a };
    }

    template <>
    ID_FORCEINLINE constexpr Triangle3P convert_structure<TriangleDataStructure::PointAndEdges, TriangleDataStructure::ThreePoints>(const TrianglePE& triangle) noexcept
    {
        return Triangle3P{ triangle.vertex_a,
                           triangle.vertex_a + triangle.edge_ab,
                           triangle.vertex_a + triangle.edge_ac };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Triangle<DataStructure>& triangle) noexcept
    {
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            if (!::ID::Math::Detail::geo_all_finite(triangle.vertex_a, triangle.vertex_b, triangle.vertex_c))
            {
                return true;
            }
        }
        else
        {
            if (!::ID::Math::Detail::geo_all_finite(triangle.vertex_a, triangle.edge_ab, triangle.edge_ac))
            {
                return true;
            }
        }

        Vec2 edge_ab{};
        Vec2 edge_ac{};
        ::ID::Math::Detail::triangle2_edges(triangle, edge_ab, edge_ac);
        const float cross_z = edge_ab[0] * edge_ac[1] - edge_ab[1] * edge_ac[0];
        const float cross_magnitude = ::ID::Math::Detail::abs_value(cross_z);
        const float ab_length = sqrt(edge_ab.length_squared());
        const float ac_length = sqrt(edge_ac.length_squared());
        // 尺度无关相对判据：|cross| <= eps * |ab| * |ac|；NaN 分量使比较为 false，按退化处理
        return !(cross_magnitude > kGeometryRelativeEpsilon * ab_length * ac_length);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Triangle<DataStructure>& triangle) noexcept
    {
        const Position vertex_a = ::ID::Math::Detail::triangle2_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle2_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle2_vertex(triangle, 2);

        return AABB<AABBDataStructure::MinMax>{
            Position{ min(min(vertex_a.x(), vertex_b.x()), vertex_c.x()), min(min(vertex_a.y(), vertex_b.y()), vertex_c.y()) },
            Position{ max(max(vertex_a.x(), vertex_b.x()), vertex_c.x()), max(max(vertex_a.y(), vertex_b.y()), vertex_c.y()) } };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float perimeter(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        Vec2 edge_ab{};
        Vec2 edge_ac{};
        ::ID::Math::Detail::triangle2_edges(triangle, edge_ab, edge_ac);
        const Vec2 edge_bc = edge_ac - edge_ab;
        return sqrt(edge_ab.length_squared()) + sqrt(edge_bc.length_squared()) + sqrt(edge_ac.length_squared());
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr TriangleEdges edges(const Triangle<DataStructure>& triangle) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Position invalid{ nan_value, nan_value };
        if (is_degenerate(triangle))
        {
            return TriangleEdges{ Segment<SegmentDataStructure::TwoPoints>{ invalid, invalid },
                                  Segment<SegmentDataStructure::TwoPoints>{ invalid, invalid },
                                  Segment<SegmentDataStructure::TwoPoints>{ invalid, invalid } };
        }
        const Position vertex_a = ::ID::Math::Detail::triangle2_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle2_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle2_vertex(triangle, 2);
        return TriangleEdges{ Segment<SegmentDataStructure::TwoPoints>{ vertex_a, vertex_b },
                              Segment<SegmentDataStructure::TwoPoints>{ vertex_b, vertex_c },
                              Segment<SegmentDataStructure::TwoPoints>{ vertex_c, vertex_a } };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Segment<SegmentDataStructure::TwoPoints> edge(const Triangle<DataStructure>& triangle, std::size_t index) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Position invalid{ nan_value, nan_value };
        if (is_degenerate(triangle) || index > 2)
        {
            return Segment<SegmentDataStructure::TwoPoints>{ invalid, invalid };
        }
        switch (index)
        {
            case 0:
                return Segment<SegmentDataStructure::TwoPoints>{ ::ID::Math::Detail::triangle2_vertex(triangle, 0),
                                                                 ::ID::Math::Detail::triangle2_vertex(triangle, 1) };
            case 1:
                return Segment<SegmentDataStructure::TwoPoints>{ ::ID::Math::Detail::triangle2_vertex(triangle, 1),
                                                                 ::ID::Math::Detail::triangle2_vertex(triangle, 2) };
            default:
                return Segment<SegmentDataStructure::TwoPoints>{ ::ID::Math::Detail::triangle2_vertex(triangle, 2),
                                                                 ::ID::Math::Detail::triangle2_vertex(triangle, 0) };
        }
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float signed_area(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        Vec2 edge_ab{};
        Vec2 edge_ac{};
        ::ID::Math::Detail::triangle2_edges(triangle, edge_ab, edge_ac);
        return (edge_ab[0] * edge_ac[1] - edge_ab[1] * edge_ac[0]) * 0.5f;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position incenter(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        const Position vertex_a = ::ID::Math::Detail::triangle2_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle2_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle2_vertex(triangle, 2);
        const Vec2 side_a = vertex_c - vertex_b;    // 对角 vertex_a 的边 bc
        const Vec2 side_b = vertex_a - vertex_c;    // 对角 vertex_b 的边 ca
        const Vec2 side_c = vertex_b - vertex_a;    // 对角 vertex_c 的边 ab
        const float length_a = sqrt(side_a.length_squared());
        const float length_b = sqrt(side_b.length_squared());
        const float length_c = sqrt(side_c.length_squared());
        const float total = length_a + length_b + length_c;
        if (!(total > 0.0f) || !::ID::Math::Detail::geo_value_is_finite(total))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        const Vec2 a_value{ vertex_a.x(), vertex_a.y() };
        const Vec2 b_value{ vertex_b.x(), vertex_b.y() };
        const Vec2 c_value{ vertex_c.x(), vertex_c.y() };
        const Vec2 weighted = a_value * (length_a / total)
                            + b_value * (length_b / total)
                            + c_value * (length_c / total);
        return Position{ weighted[0], weighted[1] };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position circumcenter(const Triangle<DataStructure>& triangle) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        if (is_degenerate(triangle))
        {
            return Position{ nan_value, nan_value };
        }
        const Position vertex_a = ::ID::Math::Detail::triangle2_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle2_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle2_vertex(triangle, 2);
        const Vec2 edge_ab = vertex_b - vertex_a;
        const Vec2 edge_ac = vertex_c - vertex_a;
        const float d00 = edge_ab.dot(edge_ab);
        const float d01 = edge_ab.dot(edge_ac);
        const float d11 = edge_ac.dot(edge_ac);
        const float determinant = d00 * d11 - d01 * d01;
        if (!::ID::Math::Detail::geo_all_finite(d00, d01, d11, determinant) || !(determinant > 0.0f))
        {
            return Position{ nan_value, nan_value };
        }
        const float inverse_denominator = 1.0f / (2.0f * determinant);
        const float weight_ab = d11 * (d00 - d01) * inverse_denominator;
        const float weight_ac = d00 * (d11 - d01) * inverse_denominator;
        const Vec2 a_value{ vertex_a.x(), vertex_a.y() };
        const Vec2 center = a_value + edge_ab * weight_ab + edge_ac * weight_ac;
        if (!::ID::Math::Detail::geo_all_finite(center))
        {
            return Position{ nan_value, nan_value };
        }
        return Position{ center[0], center[1] };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float quality(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const float area_value = area(triangle);
        const Position vertex_a = ::ID::Math::Detail::triangle2_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle2_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle2_vertex(triangle, 2);
        const float side_a_sq = (vertex_c - vertex_b).length_squared();
        const float side_b_sq = (vertex_a - vertex_c).length_squared();
        const float side_c_sq = (vertex_b - vertex_a).length_squared();
        const float sum_sq = side_a_sq + side_b_sq + side_c_sq;
        if (!::ID::Math::Detail::geo_all_finite(area_value, sum_sq) || !(sum_sq > 0.0f))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const float value = 4.0f * ::ID::Math::Detail::sqrt(3.0f) * area_value / sum_sq;
        if (!::ID::Math::Detail::geo_value_is_finite(value))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return clamp(value, 0.0f, 1.0f);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        return ::ID::Math::Detail::triangle2_closest_unchecked(triangle, point);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Position nearest = ::ID::Math::Detail::triangle2_closest_unchecked(triangle, point);
        return (point - nearest).length_squared();
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        return sqrt(distance_squared(triangle, point));
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }
        const Position nearest = ::ID::Math::Detail::triangle2_closest_unchecked(triangle, point);
        const float distance_sq = (point - nearest).length_squared();
        const Position vertex_a = ::ID::Math::Detail::triangle2_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle2_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle2_vertex(triangle, 2);
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(vertex_a, vertex_b, vertex_c, point));
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        Vec2 edge_ab{};
        Vec2 edge_ac{};
        ::ID::Math::Detail::triangle2_edges(triangle, edge_ab, edge_ac);
        const float cross_z = edge_ab[0] * edge_ac[1] - edge_ab[1] * edge_ac[0];
        return ::ID::Math::Detail::abs_value(cross_z) * 0.5f;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 barycentric(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec3{ nan_value, nan_value, nan_value };
        }

        const Position& vertex_a = triangle.vertex_a;
        Vec2 edge_ab{};
        Vec2 edge_ac{};
        ::ID::Math::Detail::triangle2_edges(triangle, edge_ab, edge_ac);

        const Vec2 ap = point - vertex_a;
        const float denominator = edge_ab[0] * edge_ac[1] - edge_ab[1] * edge_ac[0];
        const float weight_b = (ap[0] * edge_ac[1] - ap[1] * edge_ac[0]) / denominator;
        const float weight_c = (edge_ab[0] * ap[1] - edge_ab[1] * ap[0]) / denominator;
        return Vec3{ 1.0f - weight_b - weight_c, weight_b, weight_c };
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    using Triangle3P = Triangle<TriangleDataStructure::ThreePoints>;
    using TrianglePE = Triangle<TriangleDataStructure::PointAndEdges>;

    template <>
    ID_FORCEINLINE constexpr TrianglePE convert_structure<TriangleDataStructure::ThreePoints, TriangleDataStructure::PointAndEdges>(const Triangle3P& triangle) noexcept
    {
        return TrianglePE{ triangle.vertex_a,
                           triangle.vertex_b - triangle.vertex_a,
                           triangle.vertex_c - triangle.vertex_a };
    }

    template <>
    ID_FORCEINLINE constexpr Triangle3P convert_structure<TriangleDataStructure::PointAndEdges, TriangleDataStructure::ThreePoints>(const TrianglePE& triangle) noexcept
    {
        return Triangle3P{ triangle.vertex_a,
                           triangle.vertex_a + triangle.edge_ab,
                           triangle.vertex_a + triangle.edge_ac };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Triangle<DataStructure>& triangle) noexcept
    {
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            if (!::ID::Math::Detail::geo_all_finite(triangle.vertex_a, triangle.vertex_b, triangle.vertex_c))
            {
                return true;
            }
        }
        else
        {
            if (!::ID::Math::Detail::geo_all_finite(triangle.vertex_a, triangle.edge_ab, triangle.edge_ac))
            {
                return true;
            }
        }

        Vec3 edge_ab{};
        Vec3 edge_ac{};
        ::ID::Math::Detail::triangle3_edges(triangle, edge_ab, edge_ac);
        const float cross_length = edge_ab.cross(edge_ac).length();
        const float ab_length = edge_ab.length();
        const float ac_length = edge_ac.length();
        // 尺度无关相对判据：|cross| <= eps * |ab| * |ac|；NaN 分量使比较为 false，按退化处理
        return !(cross_length > kGeometryRelativeEpsilon * ab_length * ac_length);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Triangle<DataStructure>& triangle) noexcept
    {
        const Position vertex_a = ::ID::Math::Detail::triangle3_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle3_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle3_vertex(triangle, 2);

        return AABB<AABBDataStructure::MinMax>{
            Position{ min(min(vertex_a.x(), vertex_b.x()), vertex_c.x()),
                      min(min(vertex_a.y(), vertex_b.y()), vertex_c.y()),
                      min(min(vertex_a.z(), vertex_b.z()), vertex_c.z()) },
            Position{ max(max(vertex_a.x(), vertex_b.x()), vertex_c.x()),
                      max(max(vertex_a.y(), vertex_b.y()), vertex_c.y()),
                      max(max(vertex_a.z(), vertex_b.z()), vertex_c.z()) } };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float perimeter(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        ::ID::Math::Detail::triangle3_edges(triangle, edge_ab, edge_ac);
        const Vec3 edge_bc = edge_ac - edge_ab;
        return sqrt(edge_ab.length_squared()) + sqrt(edge_bc.length_squared()) + sqrt(edge_ac.length_squared());
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr TriangleEdges edges(const Triangle<DataStructure>& triangle) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Position invalid{ nan_value, nan_value, nan_value };
        if (is_degenerate(triangle))
        {
            return TriangleEdges{ Segment<SegmentDataStructure::TwoPoints>{ invalid, invalid },
                                  Segment<SegmentDataStructure::TwoPoints>{ invalid, invalid },
                                  Segment<SegmentDataStructure::TwoPoints>{ invalid, invalid } };
        }
        const Position vertex_a = ::ID::Math::Detail::triangle3_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle3_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle3_vertex(triangle, 2);
        return TriangleEdges{ Segment<SegmentDataStructure::TwoPoints>{ vertex_a, vertex_b },
                              Segment<SegmentDataStructure::TwoPoints>{ vertex_b, vertex_c },
                              Segment<SegmentDataStructure::TwoPoints>{ vertex_c, vertex_a } };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Segment<SegmentDataStructure::TwoPoints> edge(const Triangle<DataStructure>& triangle, std::size_t index) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Position invalid{ nan_value, nan_value, nan_value };
        if (is_degenerate(triangle) || index > 2)
        {
            return Segment<SegmentDataStructure::TwoPoints>{ invalid, invalid };
        }
        switch (index)
        {
            case 0:
                return Segment<SegmentDataStructure::TwoPoints>{ ::ID::Math::Detail::triangle3_vertex(triangle, 0),
                                                                 ::ID::Math::Detail::triangle3_vertex(triangle, 1) };
            case 1:
                return Segment<SegmentDataStructure::TwoPoints>{ ::ID::Math::Detail::triangle3_vertex(triangle, 1),
                                                                 ::ID::Math::Detail::triangle3_vertex(triangle, 2) };
            default:
                return Segment<SegmentDataStructure::TwoPoints>{ ::ID::Math::Detail::triangle3_vertex(triangle, 2),
                                                                 ::ID::Math::Detail::triangle3_vertex(triangle, 0) };
        }
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Plane<PlaneDataStructure::PointAndNormal> plane_of(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Plane<PlaneDataStructure::PointAndNormal>{ Position{ nan_value, nan_value, nan_value },
                                                              Vec3{ nan_value, nan_value, nan_value } };
        }
        return Plane<PlaneDataStructure::PointAndNormal>{ triangle.vertex_a, triangle_normal(triangle) };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position incenter(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }
        const Position vertex_a = ::ID::Math::Detail::triangle3_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle3_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle3_vertex(triangle, 2);
        const Vec3 side_a = vertex_c - vertex_b;
        const Vec3 side_b = vertex_a - vertex_c;
        const Vec3 side_c = vertex_b - vertex_a;
        const float length_a = sqrt(side_a.length_squared());
        const float length_b = sqrt(side_b.length_squared());
        const float length_c = sqrt(side_c.length_squared());
        const float total = length_a + length_b + length_c;
        if (!(total > 0.0f) || !::ID::Math::Detail::geo_value_is_finite(total))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }
        const Vec3 a_value{ vertex_a.x(), vertex_a.y(), vertex_a.z() };
        const Vec3 b_value{ vertex_b.x(), vertex_b.y(), vertex_b.z() };
        const Vec3 c_value{ vertex_c.x(), vertex_c.y(), vertex_c.z() };
        const Vec3 weighted = a_value * (length_a / total)
                            + b_value * (length_b / total)
                            + c_value * (length_c / total);
        return Position{ weighted[0], weighted[1], weighted[2] };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position circumcenter(const Triangle<DataStructure>& triangle) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        if (is_degenerate(triangle))
        {
            return Position{ nan_value, nan_value, nan_value };
        }
        const Position vertex_a = ::ID::Math::Detail::triangle3_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle3_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle3_vertex(triangle, 2);
        const Vec3 edge_ab = vertex_b - vertex_a;
        const Vec3 edge_ac = vertex_c - vertex_a;
        const float d00 = edge_ab.dot(edge_ab);
        const float d01 = edge_ab.dot(edge_ac);
        const float d11 = edge_ac.dot(edge_ac);
        const float determinant = d00 * d11 - d01 * d01;
        if (!::ID::Math::Detail::geo_all_finite(d00, d01, d11, determinant) || !(determinant > 0.0f))
        {
            return Position{ nan_value, nan_value, nan_value };
        }
        const float inverse_denominator = 1.0f / (2.0f * determinant);
        const float weight_ab = d11 * (d00 - d01) * inverse_denominator;
        const float weight_ac = d00 * (d11 - d01) * inverse_denominator;
        const Vec3 a_value{ vertex_a.x(), vertex_a.y(), vertex_a.z() };
        const Vec3 center = a_value + edge_ab * weight_ab + edge_ac * weight_ac;
        if (!::ID::Math::Detail::geo_all_finite(center))
        {
            return Position{ nan_value, nan_value, nan_value };
        }
        return Position{ center[0], center[1], center[2] };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float quality(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const float area_value = area(triangle);
        const Position vertex_a = ::ID::Math::Detail::triangle3_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle3_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle3_vertex(triangle, 2);
        const float side_a_sq = (vertex_c - vertex_b).length_squared();
        const float side_b_sq = (vertex_a - vertex_c).length_squared();
        const float side_c_sq = (vertex_b - vertex_a).length_squared();
        const float sum_sq = side_a_sq + side_b_sq + side_c_sq;
        if (!::ID::Math::Detail::geo_all_finite(area_value, sum_sq) || !(sum_sq > 0.0f))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const float value = 4.0f * ::ID::Math::Detail::sqrt(3.0f) * area_value / sum_sq;
        if (!::ID::Math::Detail::geo_value_is_finite(value))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return clamp(value, 0.0f, 1.0f);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        return ::ID::Math::Detail::triangle3_closest_checked(triangle, point);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Position nearest = ::ID::Math::Detail::triangle3_closest_unchecked(triangle, point);
        return (point - nearest).length_squared();
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        return sqrt(distance_squared(triangle, point));
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }
        const Position nearest = ::ID::Math::Detail::triangle3_closest_unchecked(triangle, point);
        const float distance_sq = (point - nearest).length_squared();
        const Position vertex_a = ::ID::Math::Detail::triangle3_vertex(triangle, 0);
        const Position vertex_b = ::ID::Math::Detail::triangle3_vertex(triangle, 1);
        const Position vertex_c = ::ID::Math::Detail::triangle3_vertex(triangle, 2);
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(vertex_a, vertex_b, vertex_c, point));
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        ::ID::Math::Detail::triangle3_edges(triangle, edge_ab, edge_ac);
        return edge_ab.cross(edge_ac).length() * 0.5f;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 triangle_normal(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec3{ nan_value, nan_value, nan_value };
        }
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        ::ID::Math::Detail::triangle3_edges(triangle, edge_ab, edge_ac);
        // 非退化输入下叉积长度足够大，归一化得到单位法向
        return edge_ab.cross(edge_ac).normalized();
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 barycentric(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec3{ nan_value, nan_value, nan_value };
        }

        const Position& vertex_a = triangle.vertex_a;
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        ::ID::Math::Detail::triangle3_edges(triangle, edge_ab, edge_ac);

        // 与法向点积把点积投影到三角形法向上：权重只由三角形平面上的分量决定
        const Vec3 normal = edge_ab.cross(edge_ac);
        const float denominator = normal.dot(normal);
        const Vec3 ap = point - vertex_a;
        const float weight_b = ap.cross(edge_ac).dot(normal) / denominator;
        const float weight_c = edge_ab.cross(ap).dot(normal) / denominator;
        return Vec3{ 1.0f - weight_b - weight_c, weight_b, weight_c };
    }
} // namespace ID::Math::Geometry3D

namespace ID::Math::Detail
{
    static_assert(
        GeoCalcChecker<Geometry2D::TriangleDataStructure, Geometry2D::Triangle,
                       Geometry2D::TriangleDataStructure::ThreePoints,
                       Geometry2D::TriangleDataStructure::PointAndEdges>(),
        "Geometry2D::Triangle 的 convert_structure 未实现全部有向组合");

    static_assert(
        GeoCalcChecker<Geometry3D::TriangleDataStructure, Geometry3D::Triangle,
                       Geometry3D::TriangleDataStructure::ThreePoints,
                       Geometry3D::TriangleDataStructure::PointAndEdges>(),
        "Geometry3D::Triangle 的 convert_structure 未实现全部有向组合");
} // namespace ID::Math::Detail
