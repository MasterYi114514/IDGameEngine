#pragma once

/**
 *  `Polygon` 的图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  多边形语义为填充区域（不要求凸）：内部判定用奇偶（even-odd）规则，最近点在内部时是参考点本身、
 *  在外部时是闭合边界（各边）上的最近点。
 *
 *  D6 语义：退化 = 顶点数 `< 3` 或任一顶点含非有限分量；退化或非有限输入统一走失败通道——
 *  `contains` / `contains_boundary` / 谓词返回 `false`，数值 / 图元查询返回 NaN 分量。
 *
 *  性能结构（P3 / P7）：`polygon_query_2d` 先扫一趟做奇偶内部判定与 `scale` 折叠，只有外部点或
 *  调用方明确要求（`contains_boundary`）时才扫第二趟算闭合边界最近点；`closest_point` /
 *  `distance_squared` / `contains` 共用这一结果，内部点直接返回入参本身而不算边界距离。
 *  扫描中用递增索引代替 `% count` 取模，消除重复顶点扫描与临时对象；内部点判定与边界最近点逐位语义不变。
 *  闭合边界最近点的单边候选由 `polygon_edge_closest_point_2d` 提供，`polygon_query_2d` 与
 *  `closest_point_on_boundary` 共用这一辅助，两处结果逐位等价。
 *  `contains` / `contains_boundary` 走按边枚举并提前返回的判据路径（`polygon_contains_point_2d` /
 *  `polygon_boundary_within_tolerance_2d`），与 `polygon_query_2d` 的最小距离平方 + 容差比较结果相同。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据按顶点数与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/PolygonCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Polygon.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Calculation/Geometry/PolygonCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Container/MatrixCalc.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"

#include <cstddef>
#include <limits>
#include <span>

namespace ID::Math::Detail
{
    /**
     *  @brief 多边形单趟查询结果（内部辅助）
     */
    struct PolygonQuery2DResult
    {
        Geometry2D::Position closest;                                   // 内部点返回入参本身，外部返回边界最近点
        float               boundary_distance_squared  = 0.0f;          // 到闭合边界的最小距离平方（默认 0，内部点早退时不计算）
        float               scale                      = 0.0f;          // 入参点与全部顶点分量绝对值的最大者
        bool                is_inside                  = false;         // 奇偶规则内部判定
    };

    /**
     *  @brief 闭合边界单条边（ `vertex_i` → `vertex_next` ）上离参考点最近的点
     *  @param vertex_i 边的起点顶点
     *  @param vertex_next 边的终点顶点（末边的下一点是首顶点）
     *  @param point 有限参考点（调用方已校验）
     *  @return 边上离 `point` 最近的点；零长度边（重复顶点）退化成 `vertex_i` 本身
     *  @note `polygon_query_2d` 与 `closest_point_on_boundary` 共用本辅助，两侧结果逐位等价
     */
    ID_FORCEINLINE constexpr Geometry2D::Position polygon_edge_closest_point_2d(const Geometry2D::Position& vertex_i,
                                                                              const Geometry2D::Position& vertex_next,
                                                                              const Geometry2D::Position& point) noexcept
    {
        const Vec2 edge = vertex_next - vertex_i;
        const float edge_length_sq = edge.length_squared();
        if (!(edge_length_sq > 0.0f))
        {
            return vertex_i;
        }
        const float t = clamp((point - vertex_i).dot(edge) / edge_length_sq, 0.0f, 1.0f);
        return vertex_i + edge * t;
    }

    /**
     *  @brief 扫描多边形：奇偶内部判定 + `scale`，必要时再扫一趟算闭合边界最近点
     *  @param polygon 非退化、顶点全部有限的多边形（调用方已校验）
     *  @param point 有限参考点（调用方已校验）
     *  @param need_boundary_when_inside 内部点是否还需要 `boundary_distance_squared`
     *        与 `closest` 的边界结果（`contains_boundary` 传 `true`；`contains` / `closest_point` /
     *         `distance_squared` 传 `false`，内部点直接返回入参本身与 0 距离）
     *  @return 查询结果；不需要的字段保持默认值（`boundary_distance_squared` 为 `0.0f`，
     *          内部点早退时它不参与任何判定）；索引用递增方式推进，不做 `% count`
     *  @note 内部点的奇偶判定只需要一趟，边界最近点只对外部点与 `need_boundary_when_inside` 有意义；
     *        两趟的每趟结果与单趟实现逐位相同（同一循环体、同一运算顺序）
     *  @note 函数体较大（两趟循环 + 边最近点），只标 `constexpr`（隐式 inline），不强制内联。
     */
    constexpr PolygonQuery2DResult polygon_query_2d(const Geometry2D::Polygon& polygon,
                                                    const Geometry2D::Position& point,
                                                    bool need_boundary_when_inside) noexcept
    {
        const std::size_t count = polygon.vertices.size();
        PolygonQuery2DResult result{};
        result.scale = geo_calc_scale(point);

        // 第一趟：奇偶（even-odd）内部判定 + scale
        for (std::size_t i = 0; i < count; ++i)
        {
            const Geometry2D::Position& vertex_i = polygon.vertices[i];
            const float vertex_scale = geo_calc_scale(vertex_i);
            if (vertex_scale > result.scale)
            {
                result.scale = vertex_scale;
            }

            const std::size_t next_index = (i + 1 == count) ? 0 : i + 1;
            const Geometry2D::Position& vertex_next = polygon.vertices[next_index];

            // 奇偶（even-odd）规则：沿 +x 方向的水平射线与边的交叉次数为奇数即在填充区域内。
            // 判定条件保证两条端点 y 不相等，交点公式的分母恒不为 0。
            if ((vertex_i.y() > point.y()) != (vertex_next.y() > point.y()))
            {
                const float crossing_x = vertex_i.x()
                    + (point.y() - vertex_i.y()) * (vertex_next.x() - vertex_i.x()) / (vertex_next.y() - vertex_i.y());
                if (point.x() < crossing_x)
                {
                    result.is_inside = !result.is_inside;
                }
            }
        }

        if (result.is_inside && !need_boundary_when_inside)
        {
            // 内部点：最近点是入参本身，边界距离平方不参与判定
            result.closest = point;
            return result;
        }

        // 第二趟：闭合边界最近点（零长度边退化成它的顶点本身）
        float best_distance_sq = std::numeric_limits<float>::infinity();
        Geometry2D::Position best_point = polygon.vertices[0];
        for (std::size_t i = 0; i < count; ++i)
        {
            const Geometry2D::Position& vertex_i = polygon.vertices[i];
            const std::size_t next_index = (i + 1 == count) ? 0 : i + 1;
            const Geometry2D::Position& vertex_next = polygon.vertices[next_index];
            const Geometry2D::Position candidate = polygon_edge_closest_point_2d(vertex_i, vertex_next, point);
            const float candidate_distance_sq = (point - candidate).length_squared();
            if (candidate_distance_sq < best_distance_sq)
            {
                best_distance_sq = candidate_distance_sq;
                best_point = candidate;
            }
        }

        result.boundary_distance_squared = best_distance_sq;
        result.closest = result.is_inside ? point : best_point;
        return result;
    }

    // 参考点与全部顶点分量绝对值的最大者（与 polygon_query_2d 第一趟的 scale 折叠同一口径）
    constexpr float polygon_point_scale_2d(const Geometry2D::Polygon& polygon,
                                           const Geometry2D::Position& point) noexcept
    {
        float scale = geo_calc_scale(point);
        const std::size_t count = polygon.vertices.size();
        for (std::size_t i = 0; i < count; ++i)
        {
            const float vertex_scale = geo_calc_scale(polygon.vertices[i]);
            if (vertex_scale > scale)
            {
                scale = vertex_scale;
            }
        }
        return scale;
    }

    // 闭合边界距离是否不超过容差：按边枚举，命中容差内立即返回；否则继续维护最小值并保留终判
    // （终判保证“全部边都是 NaN、但 tolerance² 溢出为 +inf”时与先求最小值再比较的旧口径一致）
    constexpr bool polygon_boundary_within_tolerance_2d(const Geometry2D::Polygon& polygon,
                                                        const Geometry2D::Position& point,
                                                        float scale) noexcept
    {
        // 调用方已确认顶点与点有限，`scale` 是非负绝对值最大者，容差走同值快路径
        const float tolerance = ::ID::Math::Detail::geo_finite_tolerance(scale);
        const float tolerance_sq = tolerance * tolerance;
        const std::size_t count = polygon.vertices.size();
        float best_distance_sq = std::numeric_limits<float>::infinity();
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::size_t next_index = (i + 1 == count) ? 0 : i + 1;
            const Geometry2D::Position candidate
                = polygon_edge_closest_point_2d(polygon.vertices[i], polygon.vertices[next_index], point);
            const float candidate_distance_sq = (point - candidate).length_squared();
            if (::ID::Math::Detail::less_equal(candidate_distance_sq, tolerance_sq))
            {
                return true;
            }
            if (candidate_distance_sq < best_distance_sq)
            {
                best_distance_sq = candidate_distance_sq;
            }
        }
        return ::ID::Math::Detail::less_equal(best_distance_sq, tolerance_sq);
    }

    // 填充区包含判定：奇偶内部判定、顶点有限性与 scale 折叠合并为一趟；内部点直接成功、不算边界距离，
    // 外部点按边枚举边界距离并在命中容差时提前返回；返回值与 polygon_query_2d + 容差比较相同。
    // `is_degenerate` 的顶点有限性扫描也合进这一趟（调用方先判顶点数 < 3 与查询点有限性）：
    // 每个顶点只判一次有限性、边循环用递增下标且末条闭合边单独处理，循环里没有取模与回绕分支
    // 前置条件：`polygon.vertices.size() >= 3` 且 `point` 全部分量有限（公开 `contains` 在入口校验）
    constexpr bool polygon_contains_point_2d(const Geometry2D::Polygon& polygon,
                                             const Geometry2D::Position& point) noexcept
    {
        using ::ID::Math::Detail::geo_abs_magnitude;
        using ::ID::Math::Detail::geo_max_finite;
        const float limit = std::numeric_limits<float>::max();
        const std::size_t count = polygon.vertices.size();
        const Geometry2D::Position* vertices = polygon.vertices.data();
        const float point_x = point.x();
        const float point_y = point.y();
        const float abs_point_x = geo_abs_magnitude(point_x);
        const float abs_point_y = geo_abs_magnitude(point_y);
        float scale = geo_max_finite(abs_point_x, abs_point_y);
        bool all_finite = static_cast<bool>((abs_point_x <= limit) & (abs_point_y <= limit));
        bool is_inside = false;

        // 第一个顶点：绝对值在这里取一次，之后每条边只处理它的终点；绝对值同时用于有限性判定与 scale 折叠
        const Geometry2D::Position& first_vertex = vertices[0];
        const float abs_first_x = geo_abs_magnitude(first_vertex.x());
        const float abs_first_y = geo_abs_magnitude(first_vertex.y());
        all_finite = static_cast<bool>(all_finite & (abs_first_x <= limit) & (abs_first_y <= limit));
        scale = geo_max_finite(geo_max_finite(scale, abs_first_x), abs_first_y);
        bool previous_above = first_vertex.y() > point_y;
        float previous_x = first_vertex.x();
        float previous_y = first_vertex.y();

        for (std::size_t i = 1; i < count; ++i)
        {
            const Geometry2D::Position& vertex = vertices[i];
            const float vertex_x = vertex.x();
            const float vertex_y = vertex.y();
            const float abs_x = geo_abs_magnitude(vertex_x);
            const float abs_y = geo_abs_magnitude(vertex_y);
            all_finite = static_cast<bool>(all_finite & (abs_x <= limit) & (abs_y <= limit));
            scale = geo_max_finite(geo_max_finite(scale, abs_x), abs_y);

            // 奇偶（even-odd）规则：沿 +x 方向的水平射线与边的交叉次数为奇数即在填充区域内。
            // 判定条件保证两条端点 y 不相等，交点公式的分母恒不为 0。上一个顶点的比较结果沿用到本边
            // （每边只做一次 `y > point_y` 比较，不再对两端点各算一次）
            const bool current_above = vertex_y > point_y;
            if (previous_above != current_above)
            {
                const float crossing_x = previous_x
                    + (point_y - previous_y) * (vertex_x - previous_x) / (vertex_y - previous_y);
                if (point_x < crossing_x)
                {
                    is_inside = !is_inside;
                }
            }
            previous_above = current_above;
            previous_x = vertex_x;
            previous_y = vertex_y;
        }
        // 闭合边：末顶点 → 首顶点
        if (previous_above != (first_vertex.y() > point_y))
        {
            const float crossing_x = previous_x
                + (point_y - previous_y) * (first_vertex.x() - previous_x) / (first_vertex.y() - previous_y);
            if (point_x < crossing_x)
            {
                is_inside = !is_inside;
            }
        }
        if (!all_finite)
        {
            return false;
        }
        if (is_inside)
        {
            return true;
        }
        return polygon_boundary_within_tolerance_2d(polygon, point, scale);
    }

    ID_FORCEINLINE constexpr float polygon_orientation_2d(const Geometry2D::Position& a,
                                                         const Geometry2D::Position& b,
                                                         const Geometry2D::Position& c) noexcept
    {
        return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
    }

    ID_FORCEINLINE constexpr bool polygon_on_segment_2d(const Geometry2D::Position& a,
                                                        const Geometry2D::Position& b,
                                                        const Geometry2D::Position& p) noexcept
    {
        return less_equal(min(a.x(), b.x()), p.x()) && less_equal(p.x(), max(a.x(), b.x()))
            && less_equal(min(a.y(), b.y()), p.y()) && less_equal(p.y(), max(a.y(), b.y()));
    }

    ID_FORCEINLINE constexpr bool polygon_segments_intersect_2d(const Geometry2D::Position& a,
                                                                const Geometry2D::Position& b,
                                                                const Geometry2D::Position& c,
                                                                const Geometry2D::Position& d) noexcept
    {
        const float o1 = polygon_orientation_2d(a, b, c);
        const float o2 = polygon_orientation_2d(a, b, d);
        const float o3 = polygon_orientation_2d(c, d, a);
        const float o4 = polygon_orientation_2d(c, d, b);

        const bool straddle_a = (o1 > 0.0f && o2 < 0.0f) || (o1 < 0.0f && o2 > 0.0f);
        const bool straddle_b = (o3 > 0.0f && o4 < 0.0f) || (o3 < 0.0f && o4 > 0.0f);
        if (straddle_a && straddle_b)
        {
            return true;
        }
        if (o1 == 0.0f && polygon_on_segment_2d(a, b, c))
        {
            return true;
        }
        if (o2 == 0.0f && polygon_on_segment_2d(a, b, d))
        {
            return true;
        }
        if (o3 == 0.0f && polygon_on_segment_2d(c, d, a))
        {
            return true;
        }
        if (o4 == 0.0f && polygon_on_segment_2d(c, d, b))
        {
            return true;
        }
        return false;
    }
} // namespace ID::Math::Detail

namespace ID::Math::Geometry2D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Polygon& polygon) noexcept
    {
        if (polygon.vertices.size() < 3)
        {
            return true;
        }
        for (const Position& vertex : polygon.vertices)
        {
            if (!::ID::Math::Detail::geo_all_finite(vertex))
            {
                return true;
            }
        }
        return false;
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

    ID_FORCEINLINE constexpr float perimeter(const Polygon& polygon) noexcept
    {
        if (is_degenerate(polygon))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const std::size_t count = polygon.vertices.size();
        float total = 0.0f;
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::size_t next_index = (i + 1 == count) ? 0 : i + 1;
            const Vec2 edge = polygon.vertices[next_index] - polygon.vertices[i];
            total += sqrt(edge.length_squared());
        }
        return total;
    }

    ID_FORCEINLINE constexpr float signed_area(const Polygon& polygon) noexcept
    {
        if (is_degenerate(polygon))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const std::size_t count = polygon.vertices.size();
        float doubled_area = 0.0f;
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::size_t next_index = (i + 1 == count) ? 0 : i + 1;
            const Position& vertex_i = polygon.vertices[i];
            const Position& vertex_next = polygon.vertices[next_index];
            doubled_area += vertex_i.x() * vertex_next.y() - vertex_next.x() * vertex_i.y();
        }
        return doubled_area * 0.5f;
    }

    ID_FORCEINLINE constexpr bool is_ccw(const Polygon& polygon) noexcept
    {
        if (is_degenerate(polygon))
        {
            return false;
        }
        const float signed_value = signed_area(polygon);
        if (!::ID::Math::Detail::geo_value_is_finite(signed_value))
        {
            return false;
        }
        return ::ID::Math::Detail::less(0.0f, signed_value);
    }

    ID_FORCEINLINE constexpr bool is_convex(const Polygon& polygon) noexcept
    {
        if (is_degenerate(polygon))
        {
            return false;
        }
        const std::size_t count = polygon.vertices.size();
        bool has_positive = false;
        bool has_negative = false;
        for (std::size_t i = 0; i < count; ++i)
        {
            const Position& previous = polygon.vertices[i == 0 ? count - 1 : i - 1];
            const Position& current = polygon.vertices[i];
            const Position& next = polygon.vertices[(i + 1 == count) ? 0 : i + 1];
            const Vec2 incoming = current - previous;
            const Vec2 outgoing = next - current;
            const float turn = incoming[0] * outgoing[1] - incoming[1] * outgoing[0];
            if (turn > 0.0f)
            {
                has_positive = true;
            }
            else if (turn < 0.0f)
            {
                has_negative = true;
            }
            if (has_positive && has_negative)
            {
                return false;
            }
        }
        // 全部共线（没有任何非零转向）不算凸
        return has_positive || has_negative;
    }

    ID_FORCEINLINE constexpr Position centroid(const Polygon& polygon) noexcept
    {
        if (is_degenerate(polygon))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        const std::size_t count = polygon.vertices.size();
        float doubled_area = 0.0f;
        float x_sum = 0.0f;
        float y_sum = 0.0f;
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::size_t next_index = (i + 1 == count) ? 0 : i + 1;
            const Position& vertex_i = polygon.vertices[i];
            const Position& vertex_next = polygon.vertices[next_index];
            const float cross_value = vertex_i.x() * vertex_next.y() - vertex_next.x() * vertex_i.y();
            doubled_area += cross_value;
            x_sum += (vertex_i.x() + vertex_next.x()) * cross_value;
            y_sum += (vertex_i.y() + vertex_next.y()) * cross_value;
        }
        if (!::ID::Math::Detail::geo_all_finite(doubled_area, x_sum, y_sum) || doubled_area == 0.0f)
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        const float denominator = 3.0f * doubled_area;
        const float center_x = x_sum / denominator;
        const float center_y = y_sum / denominator;
        if (!::ID::Math::Detail::geo_all_finite(center_x, center_y))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        return Position{ center_x, center_y };
    }

    ID_FORCEINLINE constexpr std::size_t edge_count(const Polygon& polygon) noexcept
    {
        return polygon.vertices.size();
    }

    ID_FORCEINLINE constexpr Segment<SegmentDataStructure::TwoPoints> edge(const Polygon& polygon, std::size_t index) noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Position invalid{ nan_value, nan_value };
        if (is_degenerate(polygon) || index >= polygon.vertices.size())
        {
            return Segment<SegmentDataStructure::TwoPoints>{ invalid, invalid };
        }
        const std::size_t next_index = (index + 1 == polygon.vertices.size()) ? 0 : index + 1;
        return Segment<SegmentDataStructure::TwoPoints>{ polygon.vertices[index], polygon.vertices[next_index] };
    }

    ID_FORCEINLINE constexpr Position closest_point_on_boundary(const Polygon& polygon, const Position& point) noexcept
    {
        if (is_degenerate(polygon) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        const std::size_t count = polygon.vertices.size();
        float best_distance_sq = std::numeric_limits<float>::infinity();
        Position best_point = polygon.vertices[0];
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::size_t next_index = (i + 1 == count) ? 0 : i + 1;
            const Position& vertex_i = polygon.vertices[i];
            const Position candidate
                = ::ID::Math::Detail::polygon_edge_closest_point_2d(vertex_i, polygon.vertices[next_index], point);
            const float candidate_distance_sq = (point - candidate).length_squared();
            if (candidate_distance_sq < best_distance_sq)
            {
                best_distance_sq = candidate_distance_sq;
                best_point = candidate;
            }
        }
        return best_point;
    }

    ID_FORCEINLINE constexpr bool contains_boundary(const Polygon& polygon, const Position& point) noexcept
    {
        if (is_degenerate(polygon) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }
        // 只判边界距离，不做奇偶内部判定；scale 折叠后按边枚举并在容差内命中时提前返回
        const float scale = ::ID::Math::Detail::polygon_point_scale_2d(polygon, point);
        return ::ID::Math::Detail::polygon_boundary_within_tolerance_2d(polygon, point, scale);
    }

    ID_FORCEINLINE constexpr bool is_self_intersecting(const Polygon& polygon) noexcept
    {
        if (is_degenerate(polygon))
        {
            return false;
        }
        const std::size_t count = polygon.vertices.size();
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::size_t next_i = (i + 1 == count) ? 0 : i + 1;
            const Position& a = polygon.vertices[i];
            const Position& b = polygon.vertices[next_i];
            for (std::size_t j = i + 1; j < count; ++j)
            {
                // 相邻边共享端点，不计自交；首尾边（i == 0、j == count - 1）同样相邻
                if (j == i + 1 || (i == 0 && j == count - 1))
                {
                    continue;
                }
                const std::size_t next_j = (j + 1 == count) ? 0 : j + 1;
                if (::ID::Math::Detail::polygon_segments_intersect_2d(a, b, polygon.vertices[j], polygon.vertices[next_j]))
                {
                    return true;
                }
            }
        }
        return false;
    }

    ID_FORCEINLINE constexpr Position closest_point(const Polygon& polygon, const Position& point) noexcept
    {
        if (is_degenerate(polygon) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        return ::ID::Math::Detail::polygon_query_2d(polygon, point, false).closest;
    }

    ID_FORCEINLINE constexpr float distance_squared(const Polygon& polygon, const Position& point) noexcept
    {
        if (is_degenerate(polygon) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const ::ID::Math::Detail::PolygonQuery2DResult query = ::ID::Math::Detail::polygon_query_2d(polygon, point, false);
        return query.is_inside ? 0.0f : query.boundary_distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Polygon& polygon, const Position& point) noexcept
    {
        return sqrt(distance_squared(polygon, point));
    }

    ID_FORCEINLINE constexpr bool contains(const Polygon& polygon, const Position& point) noexcept
    {
        // 顶点数 < 3 与点有限性在这里判；顶点有限性与奇偶判定在 polygon_contains_point_2d 里同一趟完成
        if (polygon.vertices.size() < 3 || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }
        return ::ID::Math::Detail::polygon_contains_point_2d(polygon, point);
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
            const std::size_t next_index = (i + 1 == count) ? 0 : i + 1;
            const Position& vertex_i = polygon.vertices[i];
            const Position& vertex_next = polygon.vertices[next_index];
            doubled_area += vertex_i.x() * vertex_next.y() - vertex_next.x() * vertex_i.y();
        }
        return ::ID::Math::Detail::abs_value(doubled_area) * 0.5f;
    }

    ID_FORCEINLINE constexpr bool transformed(const Matrix<float, 3, 3>& matrix, const Polygon& polygon, std::span<Position> out) noexcept
    {
        if (!::ID::Math::Detail::geo_is_affine_2d(matrix)
            || is_degenerate(polygon)
            || out.size() != polygon.vertices.size())
        {
            return false;
        }
        for (std::size_t i = 0; i < polygon.vertices.size(); ++i)
        {
            Position transformed_point{};
            if (!transform_point(matrix, polygon.vertices[i], transformed_point)
                || !::ID::Math::Detail::geo_all_finite(transformed_point))
            {
                return false;
            }
            out[i] = transformed_point;
        }
        return true;
    }
} // namespace ID::Math::Geometry2D
