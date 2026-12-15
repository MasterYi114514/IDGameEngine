#pragma once

/**
 *  二维 / 三维图元相交层的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  内部辅助（线性图元规范参数提取、参数域检查与夹取、尺度化容差累加、SAT 投影）放在
 *  `Geometry2D::Detail` / `Geometry3D::Detail`，函数名统一带 `intersect_` 前缀，避免与
 *  `ID::Math::Detail` 的既有实现辅助冲突。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：
 *  - 线性图元的参数域边界夹取用 `kGeometryZeroTolerance`；
 *  - 平行判据用 `kGeometryRelativeEpsilon` 乘以方向 / 法向长度；
 *  - 区域重叠与 slab 边界用 `geometry_tolerance(scale)`，`scale` 构成写在各公开函数文档块里。
 *
 *  谁能包含它：只允许对应公开头 `IDMath/Calculation/Geometry/IntersectCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Position.hpp"
#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/2D/Ray.hpp"
#include "IDMath/Geometry/2D/Line.hpp"
#include "IDMath/Geometry/2D/Triangle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/2D/OBB.hpp"
#include "IDMath/Geometry/2D/Circle.hpp"

#include "IDMath/Geometry/3D/Position.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/3D/Ray.hpp"
#include "IDMath/Geometry/3D/Line.hpp"
#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Geometry/3D/Sphere.hpp"

#include "IDMath/Calculation/Geometry/IntersectCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Geometry/SegmentCalc.hpp"
#include "IDMath/Calculation/Geometry/RayCalc.hpp"
#include "IDMath/Calculation/Geometry/LineCalc.hpp"
#include "IDMath/Calculation/Geometry/TriangleCalc.hpp"
#include "IDMath/Calculation/Geometry/AABBCalc.hpp"
#include "IDMath/Calculation/Geometry/OBBCalc.hpp"
#include "IDMath/Calculation/Geometry/CircleCalc.hpp"
#include "IDMath/Calculation/Geometry/PlaneCalc.hpp"
#include "IDMath/Calculation/Geometry/SphereCalc.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Geometry2D::Detail
{
    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec2` / `Position`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float intersect_scale(const ValueTypes&... values) noexcept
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

    /**
     *  @brief 2D 线性图元的规范参数：原点、方向与参数定义域
     */
    struct intersect_linear_2d
    {
        Position origin;
        Vec2     direction;
        float    t_min;
        float    t_max;
    };

    // 直线：参数域 (-∞, +∞)；PointAndNormal 的方向与 convert_structure 到 PointAndDirection 一致
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr intersect_linear_2d intersect_extract(const Line<DataStructure>& line) noexcept
    {
        const float infinity = std::numeric_limits<float>::infinity();
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            return intersect_linear_2d{ line.first, line.second - line.first, -infinity, infinity };
        }
        else if constexpr (DataStructure == LineDataStructure::PointAndDirection)
        {
            return intersect_linear_2d{ line.point, line.direction, -infinity, infinity };
        }
        else
        {
            return intersect_linear_2d{ line.point, ::ID::Math::Detail::line_cw_perpendicular(line.normal), -infinity, infinity };
        }
    }

    // 射线：参数域 [0, +∞)
    ID_FORCEINLINE constexpr intersect_linear_2d intersect_extract(const Ray& ray) noexcept
    {
        return intersect_linear_2d{ ray.origin, ray.direction, 0.0f, std::numeric_limits<float>::infinity() };
    }

    // 线段：参数域 [0, 1]
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr intersect_linear_2d intersect_extract(const Segment<DataStructure>& segment) noexcept
    {
        Vec2 direction{};
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            direction = segment.end - segment.start;
        }
        else
        {
            direction = segment.direction;
        }
        return intersect_linear_2d{ segment.start, direction, 0.0f, 1.0f };
    }

    /**
     *  @brief 把单个参数夹到定义域 `[t_min, t_max]`，容差内越界夹到边界
     *  @param t 待检查参数（原地写回夹取后的值）
     *  @return 参数在定义域内或与边界的距离不超过 `kGeometryZeroTolerance` 时为 `true`；超出容差或 NaN 为 `false`
     */
    ID_FORCEINLINE constexpr bool intersect_clamp_parameter(float& t, float t_min, float t_max) noexcept
    {
        if (!(t == t))
        {
            return false;
        }
        if (t < t_min)
        {
            if (t < t_min - kGeometryZeroTolerance)
            {
                return false;
            }
            t = t_min;
        }
        else if (t > t_max)
        {
            if (t > t_max + kGeometryZeroTolerance)
            {
                return false;
            }
            t = t_max;
        }
        return true;
    }

    /**
     *  @brief 把参数区间与线性定义域求交，边界按 `kGeometryZeroTolerance` 夹取
     *  @param t_near 原区间下端（原地写回夹取后的值）
     *  @param t_far 原区间上端（原地写回夹取后的值）
     *  @return 与定义域有交（含容差内相切）时为 `true`；原区间无序、NaN 或容差外分离为 `false`
     */
    ID_FORCEINLINE constexpr bool intersect_clip_interval(float& t_near, float& t_far, float t_min, float t_max) noexcept
    {
        if (!(t_near <= t_far))
        {
            return false;
        }
        if (t_far < t_min - kGeometryZeroTolerance || t_near > t_max + kGeometryZeroTolerance)
        {
            return false;
        }
        if (t_near < t_min)
        {
            t_near = t_min;
        }
        if (t_far > t_max)
        {
            t_far = t_max;
        }
        if (t_near > t_far)
        {
            if (t_far < t_min)
            {
                t_near = t_min;
                t_far = t_min;
            }
            else if (t_near > t_max)
            {
                t_near = t_max;
                t_far = t_max;
            }
            else
            {
                return false;
            }
        }
        return true;
    }

    // 线性 × 线性：解 o1 + t*d1 = o2 + s*d2，两参数各自域检查并夹取
    ID_FORCEINLINE constexpr bool intersect_linear_linear_2d(const intersect_linear_2d& linear_a,
                                                            const intersect_linear_2d& linear_b,
                                                            LinearIntersection& out) noexcept
    {
        const Vec2 offset = linear_b.origin - linear_a.origin;
        const float denominator = linear_a.direction[0] * linear_b.direction[1]
                                - linear_a.direction[1] * linear_b.direction[0];
        const float parallel_limit = kGeometryRelativeEpsilon
                                   * sqrt(linear_a.direction.length_squared())
                                   * sqrt(linear_b.direction.length_squared());
        if (!(abs(denominator) > parallel_limit))
        {
            return false;
        }

        float t = (offset[0] * linear_b.direction[1] - offset[1] * linear_b.direction[0]) / denominator;
        float s = (offset[0] * linear_a.direction[1] - offset[1] * linear_a.direction[0]) / denominator;
        if (!intersect_clamp_parameter(t, linear_a.t_min, linear_a.t_max)
            || !intersect_clamp_parameter(s, linear_b.t_min, linear_b.t_max))
        {
            return false;
        }

        out.t = t;
        out.s = s;
        out.point = linear_a.origin + linear_a.direction * t;
        return true;
    }

    // 线性 × 圆：稳定二次求根后与线性定义域求交
    ID_FORCEINLINE constexpr bool intersect_linear_circle_2d(const intersect_linear_2d& linear,
                                                            const Circle& circle,
                                                            LinearInterval& out) noexcept
    {
        const Vec2 offset = linear.origin - circle.center;
        const float a = linear.direction.dot(linear.direction);
        const float b = 2.0f * offset.dot(linear.direction);
        const float c = offset.dot(offset) - circle.radius * circle.radius;
        const float discriminant = b * b - 4.0f * a * c;
        if (discriminant < 0.0f)
        {
            return false;
        }

        const float root = sqrt(discriminant);
        const float q = -0.5f * (b + (b >= 0.0f ? root : -root));
        float first = q / a;
        float second = (q != 0.0f) ? c / q : first;
        float t_near = first < second ? first : second;
        float t_far = first < second ? second : first;
        if (!intersect_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }

        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    // 圆 × 圆：标准两圆求交，相切单点
    ID_FORCEINLINE constexpr bool intersect_circle_circle_2d(const Circle& circle_a,
                                                            const Circle& circle_b,
                                                            CircleIntersection& out) noexcept
    {
        const Vec2 diff = circle_b.center - circle_a.center;
        const float distance_squared = diff.length_squared();
        if (!(distance_squared > kGeometryZeroToleranceSquared))
        {
            return false;
        }

        const float distance = sqrt(distance_squared);
        const float tolerance = geometry_tolerance(intersect_scale(circle_a.center, circle_b.center, circle_a.radius, circle_b.radius));
        if (distance > circle_a.radius + circle_b.radius + tolerance
            || distance < abs(circle_a.radius - circle_b.radius) - tolerance)
        {
            return false;
        }

        const float a = (distance_squared + circle_a.radius * circle_a.radius - circle_b.radius * circle_b.radius)
                      / (2.0f * distance);
        const float h2 = circle_a.radius * circle_a.radius - a * a;
        const float h = h2 > 0.0f ? sqrt(h2) : 0.0f;
        const Position mid = circle_a.center + diff * (a / distance);
        const Vec2 offset = Vec2{ -diff[1], diff[0] } * (h / distance);

        out.point0 = mid + offset;
        out.point1 = mid - offset;
        return true;
    }

    // 把 Position 投影到 2D 轴上（不构造临时 Vec2）
    ID_FORCEINLINE constexpr float intersect_project(const Position& point, const Vec2& axis) noexcept
    {
        return point.x() * axis[0] + point.y() * axis[1];
    }

    /**
     *  @brief 2D OBB 的规范轴与半尺寸
     */
    struct intersect_obb_2d
    {
        Position center;
        Vec2     axis_x;
        Vec2     axis_y;
        Vec2     half_extent;
    };

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr intersect_obb_2d intersect_extract_obb(const OBB<DataStructure>& obb) noexcept
    {
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            return intersect_obb_2d{ obb.center, obb.axis_x, obb.axis_y, obb.half_extent };
        }
        else
        {
            return intersect_obb_2d{ obb.center, obb.axis_x, ::ID::Math::Detail::obb_ccw_perpendicular(obb.axis_x), obb.half_extent };
        }
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float intersect_obb_scale(const OBB<DataStructure>& obb) noexcept
    {
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            return intersect_scale(obb.center, obb.axis_x, obb.axis_y, obb.half_extent);
        }
        else
        {
            // CenterAndXAxis：派生出的局部 Y 轴分量与 axis_x 等幅，不重复计入
            return intersect_scale(obb.center, obb.axis_x, obb.half_extent);
        }
    }

    // 2D OBB SAT：两 OBB 的 4 根单位局部轴
    ID_FORCEINLINE constexpr bool intersect_obb_overlap_2d(const intersect_obb_2d& obb_a,
                                                           const intersect_obb_2d& obb_b,
                                                           float tolerance) noexcept
    {
        const Vec2 center_offset = obb_b.center - obb_a.center;
        const Vec2 axes[4]{ obb_a.axis_x, obb_a.axis_y, obb_b.axis_x, obb_b.axis_y };
        for (std::size_t i = 0; i < 4; ++i)
        {
            const Vec2& axis = axes[i];
            const float center_distance = abs(center_offset.dot(axis));
            const float radius_a = abs(obb_a.axis_x.dot(axis)) * obb_a.half_extent[0]
                                 + abs(obb_a.axis_y.dot(axis)) * obb_a.half_extent[1];
            const float radius_b = abs(obb_b.axis_x.dot(axis)) * obb_b.half_extent[0]
                                 + abs(obb_b.axis_y.dot(axis)) * obb_b.half_extent[1];
            if (center_distance > radius_a + radius_b + tolerance)
            {
                return false;
            }
        }
        return true;
    }

    // 取三角形的三个顶点（PointAndEdges 按 vertex_a + 边还原）
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr void intersect_extract_triangle(const Triangle<DataStructure>& triangle,
                                                             Position& vertex_a,
                                                             Position& vertex_b,
                                                             Position& vertex_c) noexcept
    {
        vertex_a = triangle.vertex_a;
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
    }

    // 2D 三角形 SAT：两三角形 6 条边的单位法向
    ID_FORCEINLINE constexpr bool intersect_triangle_overlap_2d(const Position& a0,
                                                                const Position& a1,
                                                                const Position& a2,
                                                                const Position& b0,
                                                                const Position& b1,
                                                                const Position& b2,
                                                                float tolerance) noexcept
    {
        const Position a[3]{ a0, a1, a2 };
        const Position b[3]{ b0, b1, b2 };
        for (std::size_t triangle_index = 0; triangle_index < 2; ++triangle_index)
        {
            const Position* vertices = triangle_index == 0 ? a : b;
            for (std::size_t edge_index = 0; edge_index < 3; ++edge_index)
            {
                const Vec2 edge = vertices[(edge_index + 1) % 3] - vertices[edge_index];
                const Vec2 normal{ -edge[1], edge[0] };
                const float length_squared = normal.length_squared();
                if (!(length_squared > kGeometryZeroToleranceSquared))
                {
                    continue;
                }

                const Vec2 axis = normal / sqrt(length_squared);
                float min_a = intersect_project(a[0], axis);
                float max_a = min_a;
                for (std::size_t i = 1; i < 3; ++i)
                {
                    const float projection = intersect_project(a[i], axis);
                    if (projection < min_a)
                    {
                        min_a = projection;
                    }
                    if (projection > max_a)
                    {
                        max_a = projection;
                    }
                }

                float min_b = intersect_project(b[0], axis);
                float max_b = min_b;
                for (std::size_t i = 1; i < 3; ++i)
                {
                    const float projection = intersect_project(b[i], axis);
                    if (projection < min_b)
                    {
                        min_b = projection;
                    }
                    if (projection > max_b)
                    {
                        max_b = projection;
                    }
                }

                if (min_a > max_b + tolerance || min_b > max_a + tolerance)
                {
                    return false;
                }
            }
        }
        return true;
    }

    // 2D AABB 逐轴区间重叠
    ID_FORCEINLINE constexpr bool intersect_aabb_overlap_2d(const AABB<AABBDataStructure::MinMax>& box_a,
                                                            const AABB<AABBDataStructure::MinMax>& box_b,
                                                            float tolerance) noexcept
    {
        for (std::size_t axis = 0; axis < 2; ++axis)
        {
            if (box_a.min[axis] > box_b.max[axis] + tolerance || box_b.min[axis] > box_a.max[axis] + tolerance)
            {
                return false;
            }
        }
        return true;
    }
} // namespace ID::Math::Geometry2D::Detail

namespace ID::Math::Geometry2D
{
    // ---------------------------------------------------------------- 2D 线性 × 线性
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        LinearIntersection ignore{};
        return intersect(line_a, line_b, ignore);
    }

    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line_a) || is_degenerate(line_b))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract(line_b),
            out);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        LinearIntersection ignore{};
        return intersect(line, ray, ignore);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Ray& ray, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(ray))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line),
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray),
            out);
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        LinearIntersection ignore{};
        return intersect(line, segment, ignore);
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Segment<DataStructure>& segment, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(segment))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line),
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment),
            out);
    }

    ID_FORCEINLINE constexpr bool intersects(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        LinearIntersection ignore{};
        return intersect(ray_a, ray_b, ignore);
    }

    ID_FORCEINLINE constexpr bool intersect(const Ray& ray_a, const Ray& ray_b, LinearIntersection& out) noexcept
    {
        if (is_degenerate(ray_a) || is_degenerate(ray_b))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray_b),
            out);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        LinearIntersection ignore{};
        return intersect(ray, segment, ignore);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Segment<DataStructure>& segment, LinearIntersection& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(segment))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray),
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment),
            out);
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        LinearIntersection ignore{};
        return intersect(segment_a, segment_b, ignore);
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b, LinearIntersection& out) noexcept
    {
        if (is_degenerate(segment_a) || is_degenerate(segment_b))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment_b),
            out);
    }

    // ---------------------------------------------------------------- 2D 线性 × 圆
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Circle& circle) noexcept
    {
        LinearInterval ignore{};
        return intersect(line, circle, ignore);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Circle& circle, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(circle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_circle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line), circle, out);
    }

    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Circle& circle) noexcept
    {
        LinearInterval ignore{};
        return intersect(ray, circle, ignore);
    }

    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Circle& circle, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(circle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_circle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray), circle, out);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Circle& circle) noexcept
    {
        LinearInterval ignore{};
        return intersect(segment, circle, ignore);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Circle& circle, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(circle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_circle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment), circle, out);
    }

    // ---------------------------------------------------------------- 2D 圆 × 圆
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle_a, const Circle& circle_b) noexcept
    {
        CircleIntersection ignore{};
        return intersect(circle_a, circle_b, ignore);
    }

    ID_FORCEINLINE constexpr bool intersect(const Circle& circle_a, const Circle& circle_b, CircleIntersection& out) noexcept
    {
        if (is_degenerate(circle_a) || is_degenerate(circle_b))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_circle_circle_2d(circle_a, circle_b, out);
    }

    // ---------------------------------------------------------------- 2D 区域重叠
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        if (is_degenerate(box_a) || is_degenerate(box_b))
        {
            return false;
        }
        const AABB<AABBDataStructure::MinMax> bounds_a = bounds_of(box_a);
        const AABB<AABBDataStructure::MinMax> bounds_b = bounds_of(box_b);
        const float tolerance = geometry_tolerance(
            ::ID::Math::Geometry2D::Detail::intersect_scale(bounds_a.min, bounds_a.max, bounds_b.min, bounds_b.max));
        return ::ID::Math::Geometry2D::Detail::intersect_aabb_overlap_2d(bounds_a, bounds_b, tolerance);
    }

    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept
    {
        if (is_degenerate(obb_a) || is_degenerate(obb_b))
        {
            return false;
        }
        const float scale = max(::ID::Math::Geometry2D::Detail::intersect_obb_scale(obb_a),
                                ::ID::Math::Geometry2D::Detail::intersect_obb_scale(obb_b));
        return ::ID::Math::Geometry2D::Detail::intersect_obb_overlap_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract_obb(obb_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract_obb(obb_b),
            geometry_tolerance(scale));
    }

    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept
    {
        if (is_degenerate(triangle_a) || is_degenerate(triangle_b))
        {
            return false;
        }
        Position a0{};
        Position a1{};
        Position a2{};
        Position b0{};
        Position b1{};
        Position b2{};
        ::ID::Math::Geometry2D::Detail::intersect_extract_triangle(triangle_a, a0, a1, a2);
        ::ID::Math::Geometry2D::Detail::intersect_extract_triangle(triangle_b, b0, b1, b2);
        const float tolerance = geometry_tolerance(
            ::ID::Math::Geometry2D::Detail::intersect_scale(a0, a1, a2, b0, b1, b2));
        return ::ID::Math::Geometry2D::Detail::intersect_triangle_overlap_2d(a0, a1, a2, b0, b1, b2, tolerance);
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D::Detail
{
    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec3` / `Position`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float intersect_scale(const ValueTypes&... values) noexcept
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

    /**
     *  @brief 3D 线性图元的规范参数：原点、方向与参数定义域
     */
    struct intersect_linear_3d
    {
        Position origin;
        Vec3     direction;
        float    t_min;
        float    t_max;
    };

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr intersect_linear_3d intersect_extract(const Line<DataStructure>& line) noexcept
    {
        const float infinity = std::numeric_limits<float>::infinity();
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            return intersect_linear_3d{ line.first, line.second - line.first, -infinity, infinity };
        }
        else
        {
            return intersect_linear_3d{ line.point, line.direction, -infinity, infinity };
        }
    }

    ID_FORCEINLINE constexpr intersect_linear_3d intersect_extract(const Ray& ray) noexcept
    {
        return intersect_linear_3d{ ray.origin, ray.direction, 0.0f, std::numeric_limits<float>::infinity() };
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr intersect_linear_3d intersect_extract(const Segment<DataStructure>& segment) noexcept
    {
        Vec3 direction{};
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            direction = segment.end - segment.start;
        }
        else
        {
            direction = segment.direction;
        }
        return intersect_linear_3d{ segment.start, direction, 0.0f, 1.0f };
    }

    /**
     *  @brief 把单个参数夹到定义域 `[t_min, t_max]`，容差内越界夹到边界
     *  @param t 待检查参数（原地写回夹取后的值）
     *  @return 参数在定义域内或与边界的距离不超过 `kGeometryZeroTolerance` 时为 `true`；超出容差或 NaN 为 `false`
     */
    ID_FORCEINLINE constexpr bool intersect_clamp_parameter(float& t, float t_min, float t_max) noexcept
    {
        if (!(t == t))
        {
            return false;
        }
        if (t < t_min)
        {
            if (t < t_min - kGeometryZeroTolerance)
            {
                return false;
            }
            t = t_min;
        }
        else if (t > t_max)
        {
            if (t > t_max + kGeometryZeroTolerance)
            {
                return false;
            }
            t = t_max;
        }
        return true;
    }

    /**
     *  @brief 把参数区间与线性定义域求交，边界按 `kGeometryZeroTolerance` 夹取
     *  @param t_near 原区间下端（原地写回夹取后的值）
     *  @param t_far 原区间上端（原地写回夹取后的值）
     *  @return 与定义域有交（含容差内相切）时为 `true`；原区间无序、NaN 或容差外分离为 `false`
     */
    ID_FORCEINLINE constexpr bool intersect_clip_interval(float& t_near, float& t_far, float t_min, float t_max) noexcept
    {
        if (!(t_near <= t_far))
        {
            return false;
        }
        if (t_far < t_min - kGeometryZeroTolerance || t_near > t_max + kGeometryZeroTolerance)
        {
            return false;
        }
        if (t_near < t_min)
        {
            t_near = t_min;
        }
        if (t_far > t_max)
        {
            t_far = t_max;
        }
        if (t_near > t_far)
        {
            if (t_far < t_min)
            {
                t_near = t_min;
                t_far = t_min;
            }
            else if (t_near > t_max)
            {
                t_near = t_max;
                t_far = t_max;
            }
            else
            {
                return false;
            }
        }
        return true;
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float intersect_plane_signed(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            return plane.normal.dot(point - plane.point);
        }
        else
        {
            return plane.normal.dot(point) + plane.offset;
        }
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float intersect_plane_scale(const Plane<DataStructure>& plane) noexcept
    {
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            return intersect_scale(plane.normal, plane.point);
        }
        else
        {
            return intersect_scale(plane.normal, plane.offset);
        }
    }

    // 线性 × 平面：平行判据后解 t，再按定义域夹取
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_plane_3d(const intersect_linear_3d& linear,
                                                            const Plane<DataStructure>& plane,
                                                            LinearIntersection& out) noexcept
    {
        const float denominator = plane.normal.dot(linear.direction);
        const float parallel_limit = kGeometryRelativeEpsilon
                                   * sqrt(plane.normal.length_squared())
                                   * sqrt(linear.direction.length_squared());
        if (!(abs(denominator) > parallel_limit))
        {
            return false;
        }

        float t = 0.0f;
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            t = plane.normal.dot(plane.point - linear.origin) / denominator;
        }
        else
        {
            t = -(plane.normal.dot(linear.origin) + plane.offset) / denominator;
        }
        if (!intersect_clamp_parameter(t, linear.t_min, linear.t_max))
        {
            return false;
        }

        out.t = t;
        out.point = linear.origin + linear.direction * t;
        return true;
    }

    // 取三角形的三个顶点（PointAndEdges 按 vertex_a + 边还原）
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr void intersect_extract_triangle(const Triangle<DataStructure>& triangle,
                                                             Position& vertex_a,
                                                             Position& vertex_b,
                                                             Position& vertex_c) noexcept
    {
        vertex_a = triangle.vertex_a;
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
    }

    // 线性 × 三角形：Möller–Trumbore，双面、不剔除背面
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_triangle_3d(const intersect_linear_3d& linear,
                                                              const Triangle<DataStructure>& triangle,
                                                              LinearTriangleIntersection& out) noexcept
    {
        Position vertex_a{};
        Position vertex_b{};
        Position vertex_c{};
        intersect_extract_triangle(triangle, vertex_a, vertex_b, vertex_c);
        const Vec3 edge_ab = vertex_b - vertex_a;
        const Vec3 edge_ac = vertex_c - vertex_a;

        const Vec3 pvec = linear.direction.cross(edge_ac);
        const float determinant = edge_ab.dot(pvec);
        const float parallel_limit = kGeometryRelativeEpsilon
                                   * sqrt(edge_ab.length_squared())
                                   * sqrt(edge_ac.length_squared())
                                   * sqrt(linear.direction.length_squared());
        if (!(abs(determinant) > parallel_limit))
        {
            return false;
        }

        const float inverse = 1.0f / determinant;
        const Vec3 tvec = linear.origin - vertex_a;
        const float u = tvec.dot(pvec) * inverse;
        if (!(u >= -kGeometryZeroTolerance) || !(u <= 1.0f + kGeometryZeroTolerance))
        {
            return false;
        }

        const Vec3 qvec = tvec.cross(edge_ab);
        const float v = linear.direction.dot(qvec) * inverse;
        if (!(v >= -kGeometryZeroTolerance) || !(u + v <= 1.0f + 2.0f * kGeometryZeroTolerance))
        {
            return false;
        }

        float t = edge_ac.dot(qvec) * inverse;
        if (!intersect_clamp_parameter(t, linear.t_min, linear.t_max))
        {
            return false;
        }

        out.t = t;
        out.u = u;
        out.v = v;
        out.point = linear.origin + linear.direction * t;
        return true;
    }

    /**
     *  @brief 3D slab 核心：在给定坐标空间里把线性图元与盒边界求交
     *  @param origin 该空间的线性图元原点
     *  @param direction 该空间的线性图元方向
     *  @param minimum 该空间的盒最小边界（已含容差扩张）
     *  @param maximum 该空间的盒最大边界（已含容差扩张）
     *  @param t_near 区间下端（输出）
     *  @param t_far 区间上端（输出）
     *  @return 线性图元与盒有交或容差内相切时为 `true`；某轴在容差外分离时为 `false`
     *  @note 该轴方向分量 `|d_i| <= kGeometryRelativeEpsilon * |d|` 视为平行，此时用边界包含判定
     */
    ID_FORCEINLINE constexpr bool intersect_slab_3d(const Vec3& origin,
                                                    const Vec3& direction,
                                                    const Vec3& minimum,
                                                    const Vec3& maximum,
                                                    float& t_near,
                                                    float& t_far) noexcept
    {
        const float infinity = std::numeric_limits<float>::infinity();
        t_near = -infinity;
        t_far = infinity;

        const float direction_length = sqrt(direction.length_squared());
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            if (abs(direction[axis]) <= kGeometryRelativeEpsilon * direction_length)
            {
                if (origin[axis] < minimum[axis] || origin[axis] > maximum[axis])
                {
                    return false;
                }
            }
            else
            {
                float t1 = (minimum[axis] - origin[axis]) / direction[axis];
                float t2 = (maximum[axis] - origin[axis]) / direction[axis];
                if (t1 > t2)
                {
                    const float temporary = t1;
                    t1 = t2;
                    t2 = temporary;
                }
                if (t1 > t_near)
                {
                    t_near = t1;
                }
                if (t2 < t_far)
                {
                    t_far = t2;
                }
                if (t_near > t_far)
                {
                    return false;
                }
            }
        }
        return true;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_aabb_3d(const intersect_linear_3d& linear,
                                                           const AABB<DataStructure>& box,
                                                           LinearInterval& out) noexcept
    {
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const float tolerance = geometry_tolerance(intersect_scale(bounds.min, bounds.max, linear.origin));
        const Vec3 minimum{ bounds.min.x() - tolerance, bounds.min.y() - tolerance, bounds.min.z() - tolerance };
        const Vec3 maximum{ bounds.max.x() + tolerance, bounds.max.y() + tolerance, bounds.max.z() + tolerance };

        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!intersect_slab_3d(static_cast<const Vec3&>(linear.origin), linear.direction, minimum, maximum, t_near, t_far))
        {
            return false;
        }
        if (!intersect_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }

        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    /**
     *  @brief 3D OBB 的规范轴与半尺寸
     */
    struct intersect_obb_3d
    {
        Position center;
        Vec3     axis_x;
        Vec3     axis_y;
        Vec3     axis_z;
        Vec3     half_extent;
    };

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr intersect_obb_3d intersect_extract_obb(const OBB<DataStructure>& obb) noexcept
    {
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            return intersect_obb_3d{ obb.center, obb.axis_x, obb.axis_y, obb.axis_z, obb.half_extent };
        }
        else
        {
            const OBB<OBBDataStructure::CenterAndAxes> axes =
                convert_structure<DataStructure, OBBDataStructure::CenterAndAxes>(obb);
            return intersect_obb_3d{ axes.center, axes.axis_x, axes.axis_y, axes.axis_z, axes.half_extent };
        }
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float intersect_obb_scale(const OBB<DataStructure>& obb) noexcept
    {
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            return intersect_scale(obb.center, obb.axis_x, obb.axis_y, obb.axis_z, obb.half_extent);
        }
        else
        {
            return intersect_scale(obb.center,
                                   obb.orientation.x(), obb.orientation.y(), obb.orientation.z(), obb.orientation.w(),
                                   obb.half_extent);
        }
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_obb_3d(const intersect_linear_3d& linear,
                                                          const OBB<DataStructure>& obb,
                                                          LinearInterval& out) noexcept
    {
        const intersect_obb_3d axes = intersect_extract_obb(obb);
        const float tolerance = geometry_tolerance(max(intersect_obb_scale(obb), intersect_scale(linear.origin)));

        const Vec3 offset = linear.origin - axes.center;
        const Vec3 local_origin{ offset.dot(axes.axis_x), offset.dot(axes.axis_y), offset.dot(axes.axis_z) };
        const Vec3 local_direction{ linear.direction.dot(axes.axis_x),
                                    linear.direction.dot(axes.axis_y),
                                    linear.direction.dot(axes.axis_z) };
        const Vec3 minimum{ -axes.half_extent[0] - tolerance,
                            -axes.half_extent[1] - tolerance,
                            -axes.half_extent[2] - tolerance };
        const Vec3 maximum{ axes.half_extent[0] + tolerance,
                            axes.half_extent[1] + tolerance,
                            axes.half_extent[2] + tolerance };

        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!intersect_slab_3d(local_origin, local_direction, minimum, maximum, t_near, t_far))
        {
            return false;
        }
        if (!intersect_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }

        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    // 线性 × 球：稳定二次求根后与线性定义域求交
    ID_FORCEINLINE constexpr bool intersect_linear_sphere_3d(const intersect_linear_3d& linear,
                                                             const Sphere& sphere,
                                                             LinearInterval& out) noexcept
    {
        const Vec3 offset = linear.origin - sphere.center;
        const float a = linear.direction.dot(linear.direction);
        const float b = 2.0f * offset.dot(linear.direction);
        const float c = offset.dot(offset) - sphere.radius * sphere.radius;
        const float discriminant = b * b - 4.0f * a * c;
        if (discriminant < 0.0f)
        {
            return false;
        }

        const float root = sqrt(discriminant);
        const float q = -0.5f * (b + (b >= 0.0f ? root : -root));
        float first = q / a;
        float second = (q != 0.0f) ? c / q : first;
        float t_near = first < second ? first : second;
        float t_far = first < second ? second : first;
        if (!intersect_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }

        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    ID_FORCEINLINE constexpr float intersect_project(const Position& point, const Vec3& axis) noexcept
    {
        return point.x() * axis[0] + point.y() * axis[1] + point.z() * axis[2];
    }

    // 3D AABB 逐轴区间重叠
    ID_FORCEINLINE constexpr bool intersect_aabb_overlap_3d(const AABB<AABBDataStructure::MinMax>& box_a,
                                                            const AABB<AABBDataStructure::MinMax>& box_b,
                                                            float tolerance) noexcept
    {
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            if (box_a.min[axis] > box_b.max[axis] + tolerance || box_b.min[axis] > box_a.max[axis] + tolerance)
            {
                return false;
            }
        }
        return true;
    }

    // 单根轴上的 OBB 投影分离判定（axis 为单位向量，距离与容差同量纲）
    ID_FORCEINLINE constexpr bool intersect_obb_separated_3d(const Vec3& center_offset,
                                                             const intersect_obb_3d& obb_a,
                                                             const intersect_obb_3d& obb_b,
                                                             const Vec3& axis,
                                                             float tolerance) noexcept
    {
        const float center_distance = abs(center_offset.dot(axis));
        const float radius_a = abs(obb_a.axis_x.dot(axis)) * obb_a.half_extent[0]
                             + abs(obb_a.axis_y.dot(axis)) * obb_a.half_extent[1]
                             + abs(obb_a.axis_z.dot(axis)) * obb_a.half_extent[2];
        const float radius_b = abs(obb_b.axis_x.dot(axis)) * obb_b.half_extent[0]
                             + abs(obb_b.axis_y.dot(axis)) * obb_b.half_extent[1]
                             + abs(obb_b.axis_z.dot(axis)) * obb_b.half_extent[2];
        return center_distance > radius_a + radius_b + tolerance;
    }

    // 3D OBB SAT：6 根面轴 + 9 根叉积轴
    ID_FORCEINLINE constexpr bool intersect_obb_overlap_3d(const intersect_obb_3d& obb_a,
                                                           const intersect_obb_3d& obb_b,
                                                           float tolerance) noexcept
    {
        const Vec3 center_offset = obb_b.center - obb_a.center;
        const Vec3 axes_a[3]{ obb_a.axis_x, obb_a.axis_y, obb_a.axis_z };
        const Vec3 axes_b[3]{ obb_b.axis_x, obb_b.axis_y, obb_b.axis_z };

        for (std::size_t i = 0; i < 3; ++i)
        {
            if (intersect_obb_separated_3d(center_offset, obb_a, obb_b, axes_a[i], tolerance))
            {
                return false;
            }
        }
        for (std::size_t j = 0; j < 3; ++j)
        {
            if (intersect_obb_separated_3d(center_offset, obb_a, obb_b, axes_b[j], tolerance))
            {
                return false;
            }
        }
        for (std::size_t i = 0; i < 3; ++i)
        {
            for (std::size_t j = 0; j < 3; ++j)
            {
                const Vec3 cross_axis = axes_a[i].cross(axes_b[j]);
                const float length_squared = cross_axis.length_squared();
                if (!(length_squared > kGeometryZeroToleranceSquared))
                {
                    continue;
                }
                const Vec3 axis = cross_axis / sqrt(length_squared);
                if (intersect_obb_separated_3d(center_offset, obb_a, obb_b, axis, tolerance))
                {
                    return false;
                }
            }
        }
        return true;
    }
} // namespace ID::Math::Geometry3D::Detail

namespace ID::Math::Geometry3D
{
    // ---------------------------------------------------------------- 3D 线性 × 平面
    template <LineDataStructure LineDS, PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Plane<DataStructure>& plane) noexcept
    {
        LinearIntersection ignore{};
        return intersect(line, plane, ignore);
    }

    template <LineDataStructure LineDS, PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Plane<DataStructure>& plane, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(plane))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_plane_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), plane, out);
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Plane<DataStructure>& plane) noexcept
    {
        LinearIntersection ignore{};
        return intersect(ray, plane, ignore);
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Plane<DataStructure>& plane, LinearIntersection& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(plane))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_plane_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), plane, out);
    }

    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane) noexcept
    {
        LinearIntersection ignore{};
        return intersect(segment, plane, ignore);
    }

    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane, LinearIntersection& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(plane))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_plane_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), plane, out);
    }

    // ---------------------------------------------------------------- 3D 线性 × 三角形
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept
    {
        LinearTriangleIntersection ignore{};
        return intersect(line, triangle, ignore);
    }

    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Triangle<DataStructure>& triangle, LinearTriangleIntersection& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_triangle_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), triangle, out);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept
    {
        LinearTriangleIntersection ignore{};
        return intersect(ray, triangle, ignore);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Triangle<DataStructure>& triangle, LinearTriangleIntersection& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_triangle_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), triangle, out);
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept
    {
        LinearTriangleIntersection ignore{};
        return intersect(segment, triangle, ignore);
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle, LinearTriangleIntersection& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_triangle_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), triangle, out);
    }

    // ---------------------------------------------------------------- 3D 线性 × AABB
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept
    {
        LinearInterval ignore{};
        return intersect(line, box, ignore);
    }

    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const AABB<DataStructure>& box, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_aabb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), box, out);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const AABB<DataStructure>& box) noexcept
    {
        LinearInterval ignore{};
        return intersect(ray, box, ignore);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const AABB<DataStructure>& box, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_aabb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), box, out);
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept
    {
        LinearInterval ignore{};
        return intersect(segment, box, ignore);
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_aabb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), box, out);
    }

    // ---------------------------------------------------------------- 3D 线性 × OBB
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept
    {
        LinearInterval ignore{};
        return intersect(line, obb, ignore);
    }

    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const OBB<DataStructure>& obb, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_obb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), obb, out);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const OBB<DataStructure>& obb) noexcept
    {
        LinearInterval ignore{};
        return intersect(ray, obb, ignore);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const OBB<DataStructure>& obb, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_obb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), obb, out);
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept
    {
        LinearInterval ignore{};
        return intersect(segment, obb, ignore);
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_obb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), obb, out);
    }

    // ---------------------------------------------------------------- 3D 线性 × 球
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Sphere& sphere) noexcept
    {
        LinearInterval ignore{};
        return intersect(line, sphere, ignore);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Sphere& sphere, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(sphere))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_sphere_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), sphere, out);
    }

    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Sphere& sphere) noexcept
    {
        LinearInterval ignore{};
        return intersect(ray, sphere, ignore);
    }

    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Sphere& sphere, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(sphere))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_sphere_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), sphere, out);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Sphere& sphere) noexcept
    {
        LinearInterval ignore{};
        return intersect(segment, sphere, ignore);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Sphere& sphere, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(sphere))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_sphere_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), sphere, out);
    }

    // ---------------------------------------------------------------- 3D 区域重叠
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        if (is_degenerate(box_a) || is_degenerate(box_b))
        {
            return false;
        }
        const AABB<AABBDataStructure::MinMax> bounds_a = bounds_of(box_a);
        const AABB<AABBDataStructure::MinMax> bounds_b = bounds_of(box_b);
        const float tolerance = geometry_tolerance(
            ::ID::Math::Geometry3D::Detail::intersect_scale(bounds_a.min, bounds_a.max, bounds_b.min, bounds_b.max));
        return ::ID::Math::Geometry3D::Detail::intersect_aabb_overlap_3d(bounds_a, bounds_b, tolerance);
    }

    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept
    {
        if (is_degenerate(obb_a) || is_degenerate(obb_b))
        {
            return false;
        }
        const float scale = max(::ID::Math::Geometry3D::Detail::intersect_obb_scale(obb_a),
                                ::ID::Math::Geometry3D::Detail::intersect_obb_scale(obb_b));
        return ::ID::Math::Geometry3D::Detail::intersect_obb_overlap_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract_obb(obb_a),
            ::ID::Math::Geometry3D::Detail::intersect_extract_obb(obb_b),
            geometry_tolerance(scale));
    }

    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere_a, const Sphere& sphere_b) noexcept
    {
        if (is_degenerate(sphere_a) || is_degenerate(sphere_b))
        {
            return false;
        }
        const float tolerance = geometry_tolerance(
            ::ID::Math::Geometry3D::Detail::intersect_scale(sphere_a.center, sphere_b.center, sphere_a.radius, sphere_b.radius));
        const float radius_sum = sphere_a.radius + sphere_b.radius + tolerance;
        return (sphere_a.center - sphere_b.center).length_squared() <= radius_sum * radius_sum;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(sphere) || is_degenerate(box))
        {
            return false;
        }
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const float scale = max(
            ::ID::Math::Geometry3D::Detail::intersect_scale(sphere.center, sphere.radius),
            ::ID::Math::Geometry3D::Detail::intersect_scale(bounds.min, bounds.max));
        const float tolerance = geometry_tolerance(scale);
        const float radius = sphere.radius + tolerance;
        return distance_squared(box, sphere.center) <= radius * radius;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(sphere) || is_degenerate(obb))
        {
            return false;
        }
        const float scale = max(
            ::ID::Math::Geometry3D::Detail::intersect_scale(sphere.center, sphere.radius),
            ::ID::Math::Geometry3D::Detail::intersect_obb_scale(obb));
        const float tolerance = geometry_tolerance(scale);
        const float radius = sphere.radius + tolerance;
        return distance_squared(obb, sphere.center) <= radius * radius;
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere, const Plane<DataStructure>& plane) noexcept
    {
        if (is_degenerate(sphere) || is_degenerate(plane))
        {
            return false;
        }
        const float scale = max(
            ::ID::Math::Geometry3D::Detail::intersect_scale(sphere.center, sphere.radius),
            ::ID::Math::Geometry3D::Detail::intersect_plane_scale(plane));
        const float tolerance = geometry_tolerance(scale);
        const float radius = sphere.radius + tolerance;
        const float signed_distance = ::ID::Math::Geometry3D::Detail::intersect_plane_signed(plane, sphere.center);
        return signed_distance * signed_distance <= radius * radius * plane.normal.length_squared();
    }

    template <PlaneDataStructure PlaneDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Plane<PlaneDS>& plane, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(plane) || is_degenerate(triangle))
        {
            return false;
        }
        Position vertex_a{};
        Position vertex_b{};
        Position vertex_c{};
        ::ID::Math::Geometry3D::Detail::intersect_extract_triangle(triangle, vertex_a, vertex_b, vertex_c);
        const float scale = max(
            ::ID::Math::Geometry3D::Detail::intersect_plane_scale(plane),
            ::ID::Math::Geometry3D::Detail::intersect_scale(vertex_a, vertex_b, vertex_c));
        const float tolerance = geometry_tolerance(scale) * sqrt(plane.normal.length_squared());
        const float distance_a = ::ID::Math::Geometry3D::Detail::intersect_plane_signed(plane, vertex_a);
        const float distance_b = ::ID::Math::Geometry3D::Detail::intersect_plane_signed(plane, vertex_b);
        const float distance_c = ::ID::Math::Geometry3D::Detail::intersect_plane_signed(plane, vertex_c);
        if (!(distance_a == distance_a) || !(distance_b == distance_b) || !(distance_c == distance_c))
        {
            return false;
        }
        if ((distance_a > tolerance && distance_b > tolerance && distance_c > tolerance)
            || (distance_a < -tolerance && distance_b < -tolerance && distance_c < -tolerance))
        {
            return false;
        }
        return true;
    }

    template <PlaneDataStructure PlaneDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Plane<PlaneDS>& plane, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(plane) || is_degenerate(box))
        {
            return false;
        }
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const Position center = bounds.min + (bounds.max - bounds.min) * 0.5f;
        const Vec3 half_extent = (bounds.max - bounds.min) * 0.5f;
        const float scale = max(
            ::ID::Math::Geometry3D::Detail::intersect_plane_scale(plane),
            ::ID::Math::Geometry3D::Detail::intersect_scale(bounds.min, bounds.max));
        const float tolerance = geometry_tolerance(scale);
        const float normal_length = sqrt(plane.normal.length_squared());
        const float support = abs(plane.normal[0]) * half_extent[0]
                            + abs(plane.normal[1]) * half_extent[1]
                            + abs(plane.normal[2]) * half_extent[2];
        const float signed_distance = ::ID::Math::Geometry3D::Detail::intersect_plane_signed(plane, center);
        return abs(signed_distance) <= support + tolerance * normal_length;
    }
} // namespace ID::Math::Geometry3D
