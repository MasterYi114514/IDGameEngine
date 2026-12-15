#pragma once

/**
 *  `Polygon` 的图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  多边形语义为填充区域（不要求凸）：内部判定用奇偶（even-odd）规则，最近点在内部时是参考点本身、
 *  在外部时是闭合边界（各边）上的最近点。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据按顶点数，边界包含用 `geometry_tolerance(scale)`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/PolygonCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Polygon.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Calculation/Geometry/PolygonCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Detail
{
    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec2` / `Position`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     *  @note 各 `XxxCalcImpl.hpp` 各自持有一份：不新建 `Detail/` 实现头，公开头之间也不互相依赖
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float polygon_calc_scale(const ValueTypes&... values) noexcept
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
    ID_FORCEINLINE constexpr bool is_degenerate(const Polygon& polygon) noexcept
    {
        return polygon.vertices.size() < 3;
    }

    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Polygon& polygon) noexcept
    {
        const std::size_t count = polygon.vertices.size();
        if (count == 0)
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return AABB<AABBDataStructure::MinMax>{ Position{ nan_value, nan_value }, Position{ nan_value, nan_value } };
        }

        Position minimum = polygon.vertices[0];
        Position maximum = polygon.vertices[0];
        for (std::size_t i = 1; i < count; ++i)
        {
            const Position& vertex = polygon.vertices[i];
            minimum = Position{ min(minimum.x(), vertex.x()), min(minimum.y(), vertex.y()) };
            maximum = Position{ max(maximum.x(), vertex.x()), max(maximum.y(), vertex.y()) };
        }
        return AABB<AABBDataStructure::MinMax>{ minimum, maximum };
    }

    ID_FORCEINLINE constexpr Position closest_point(const Polygon& polygon, const Position& point) noexcept
    {
        const std::size_t count = polygon.vertices.size();
        if (is_degenerate(polygon))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        // 奇偶（even-odd）规则：沿 +x 方向的水平射线与边的交叉次数为奇数即在填充区域内。
        // 判定条件保证两条端点 y 不相等，交点公式的分母恒不为 0。
        bool is_inside = false;
        for (std::size_t i = 0; i < count; ++i)
        {
            const Position& vertex_i = polygon.vertices[i];
            const Position& vertex_j = polygon.vertices[(i + 1) % count];
            if ((vertex_i.y() > point.y()) != (vertex_j.y() > point.y()))
            {
                const float crossing_x = vertex_i.x() + (point.y() - vertex_i.y()) * (vertex_j.x() - vertex_i.x()) / (vertex_j.y() - vertex_i.y());
                if (point.x() < crossing_x)
                {
                    is_inside = !is_inside;
                }
            }
        }
        if (is_inside)
        {
            return point;
        }

        // 外部：逐边求最近点。零长度边（重复顶点）退化成它的顶点本身。
        float best_distance_sq = std::numeric_limits<float>::infinity();
        Position best_point = polygon.vertices[0];
        for (std::size_t i = 0; i < count; ++i)
        {
            const Position& vertex_i = polygon.vertices[i];
            const Vec2 edge = polygon.vertices[(i + 1) % count] - vertex_i;
            const float edge_length_sq = edge.length_squared();
            Position candidate = vertex_i;
            if (edge_length_sq > 0.0f)
            {
                const float t = clamp((point - vertex_i).dot(edge) / edge_length_sq, 0.0f, 1.0f);
                candidate = vertex_i + edge * t;
            }

            const float candidate_distance_sq = (point - candidate).length_squared();
            if (candidate_distance_sq < best_distance_sq)
            {
                best_distance_sq = candidate_distance_sq;
                best_point = candidate;
            }
        }
        return best_point;
    }

    ID_FORCEINLINE constexpr float distance_squared(const Polygon& polygon, const Position& point) noexcept
    {
        // 退化多边形由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(polygon, point)).length_squared();
    }

    ID_FORCEINLINE constexpr float distance(const Polygon& polygon, const Position& point) noexcept
    {
        return sqrt(distance_squared(polygon, point));
    }

    ID_FORCEINLINE constexpr bool contains(const Polygon& polygon, const Position& point) noexcept
    {
        float scale = ::ID::Math::Detail::polygon_calc_scale(point);
        for (const Position& vertex : polygon.vertices)
        {
            const float vertex_scale = ::ID::Math::Detail::polygon_calc_scale(vertex);
            if (vertex_scale > scale)
            {
                scale = vertex_scale;
            }
        }

        const float tolerance = geometry_tolerance(scale);
        return distance_squared(polygon, point) <= tolerance * tolerance;
    }

    ID_FORCEINLINE constexpr float area(const Polygon& polygon) noexcept
    {
        if (is_degenerate(polygon))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        const std::size_t count = polygon.vertices.size();
        float doubled_area = 0.0f;
        for (std::size_t i = 0; i < count; ++i)
        {
            const Position& vertex_i = polygon.vertices[i];
            const Position& vertex_j = polygon.vertices[(i + 1) % count];
            doubled_area += vertex_i.x() * vertex_j.y() - vertex_j.x() * vertex_i.y();
        }
        return abs(doubled_area) * 0.5f;
    }
} // namespace ID::Math::Geometry2D
