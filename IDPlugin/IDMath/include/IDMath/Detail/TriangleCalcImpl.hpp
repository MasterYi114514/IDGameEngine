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
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方，边界包含用 `geometry_tolerance(scale)`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/TriangleCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Triangle.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Calculation/Geometry/TriangleCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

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
    ID_FORCEINLINE constexpr float triangle_calc_scale(const ValueTypes&... values) noexcept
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
        const Position& vertex_a = triangle.vertex_a;
        Vec2 edge_ab{};
        Vec2 edge_ac{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - vertex_a;
            edge_ac = triangle.vertex_c - vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }

        const float cross_z = edge_ab[0] * edge_ac[1] - edge_ab[1] * edge_ac[0];
        return !(cross_z * cross_z > kGeometryZeroToleranceSquared);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Triangle<DataStructure>& triangle) noexcept
    {
        const Position& vertex_a = triangle.vertex_a;
        Position vertex_b{};
        Position vertex_c{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            vertex_b = triangle.vertex_b;
            vertex_c = triangle.vertex_c;
        }
        else
        {
            vertex_b = vertex_a + triangle.edge_ab;
            vertex_c = vertex_a + triangle.edge_ac;
        }

        return AABB<AABBDataStructure::MinMax>{
            Position{ min(min(vertex_a.x(), vertex_b.x()), vertex_c.x()), min(min(vertex_a.y(), vertex_b.y()), vertex_c.y()) },
            Position{ max(max(vertex_a.x(), vertex_b.x()), vertex_c.x()), max(max(vertex_a.y(), vertex_b.y()), vertex_c.y()) } };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        const Position& vertex_a = triangle.vertex_a;
        Vec2 edge_ab{};
        Vec2 edge_ac{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - vertex_a;
            edge_ac = triangle.vertex_c - vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }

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

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        // 退化三角形由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(triangle, point)).length_squared();
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        return sqrt(distance_squared(triangle, point));
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        const Position& vertex_a = triangle.vertex_a;
        Position vertex_b{};
        Position vertex_c{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            vertex_b = triangle.vertex_b;
            vertex_c = triangle.vertex_c;
        }
        else
        {
            vertex_b = vertex_a + triangle.edge_ab;
            vertex_c = vertex_a + triangle.edge_ac;
        }

        const float tolerance = geometry_tolerance(::ID::Math::Detail::triangle_calc_scale(vertex_a, vertex_b, vertex_c, point));
        return distance_squared(triangle, point) <= tolerance * tolerance;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        const Position& vertex_a = triangle.vertex_a;
        Vec2 edge_ab{};
        Vec2 edge_ac{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - vertex_a;
            edge_ac = triangle.vertex_c - vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }

        const float cross_z = edge_ab[0] * edge_ac[1] - edge_ab[1] * edge_ac[0];
        return abs(cross_z) * 0.5f;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 barycentric(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec3{ nan_value, nan_value, nan_value };
        }

        const Position& vertex_a = triangle.vertex_a;
        Vec2 edge_ab{};
        Vec2 edge_ac{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - vertex_a;
            edge_ac = triangle.vertex_c - vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }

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
        const Position& vertex_a = triangle.vertex_a;
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - vertex_a;
            edge_ac = triangle.vertex_c - vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }

        return !(edge_ab.cross(edge_ac).length_squared() > kGeometryZeroToleranceSquared);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Triangle<DataStructure>& triangle) noexcept
    {
        const Position& vertex_a = triangle.vertex_a;
        Position vertex_b{};
        Position vertex_c{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            vertex_b = triangle.vertex_b;
            vertex_c = triangle.vertex_c;
        }
        else
        {
            vertex_b = vertex_a + triangle.edge_ab;
            vertex_c = vertex_a + triangle.edge_ac;
        }

        return AABB<AABBDataStructure::MinMax>{
            Position{ min(min(vertex_a.x(), vertex_b.x()), vertex_c.x()),
                      min(min(vertex_a.y(), vertex_b.y()), vertex_c.y()),
                      min(min(vertex_a.z(), vertex_b.z()), vertex_c.z()) },
            Position{ max(max(vertex_a.x(), vertex_b.x()), vertex_c.x()),
                      max(max(vertex_a.y(), vertex_b.y()), vertex_c.y()),
                      max(max(vertex_a.z(), vertex_b.z()), vertex_c.z()) } };
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        const Position& vertex_a = triangle.vertex_a;
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - vertex_a;
            edge_ac = triangle.vertex_c - vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }

        // 先按法向把参考点正交投影到三角形平面，再按同一套 Voronoi 区域判据求最近点
        const Vec3 normal = edge_ab.cross(edge_ac);
        const Position plane_point = point - normal * (normal.dot(point - vertex_a) / normal.dot(normal));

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

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        // 退化三角形由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(triangle, point)).length_squared();
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        return sqrt(distance_squared(triangle, point));
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        const Position& vertex_a = triangle.vertex_a;
        Position vertex_b{};
        Position vertex_c{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            vertex_b = triangle.vertex_b;
            vertex_c = triangle.vertex_c;
        }
        else
        {
            vertex_b = vertex_a + triangle.edge_ab;
            vertex_c = vertex_a + triangle.edge_ac;
        }

        const float tolerance = geometry_tolerance(::ID::Math::Detail::triangle_calc_scale(vertex_a, vertex_b, vertex_c, point));
        return distance_squared(triangle, point) <= tolerance * tolerance;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        const Position& vertex_a = triangle.vertex_a;
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - vertex_a;
            edge_ac = triangle.vertex_c - vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }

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

        const Position& vertex_a = triangle.vertex_a;
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - vertex_a;
            edge_ac = triangle.vertex_c - vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }

        // 非退化输入下叉积长度 > kGeometryZeroTolerance，归一化安全
        return edge_ab.cross(edge_ac).normalized();
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 barycentric(const Triangle<DataStructure>& triangle, const Position& point) noexcept
    {
        if (is_degenerate(triangle))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec3{ nan_value, nan_value, nan_value };
        }

        const Position& vertex_a = triangle.vertex_a;
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            edge_ab = triangle.vertex_b - vertex_a;
            edge_ac = triangle.vertex_c - vertex_a;
        }
        else
        {
            edge_ab = triangle.edge_ab;
            edge_ac = triangle.edge_ac;
        }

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
