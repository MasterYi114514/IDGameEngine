#pragma once

/**
 *  二维 / 三维图元相交层的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  内部辅助放在 `Geometry2D::Detail` / `Geometry3D::Detail`（函数名统一带 `intersect_` 前缀）；
 *  2D 与 3D 语义相同的部分共享 `ID::Math::Detail`（`Detail/GeoCalcCommon.hpp`）的 `geo_calc_scale`
 *  （唯一 `scale` 口径）、`geo_clamp_parameter`、`geo_clip_interval`、`geo_extract_triangle`、
 *  `geo_bound_equal` 与 SAT 单轴分离判定 `geo_sat_axis_separated`。富结果的 `None` 状态不重复实现
 *  最近点对求解，直接复用 `ProximityCalc` 的线性对 / 线性 × 形状最近点（见证与参数口径与距离查询
 *  一致）；`Sphere`×`Triangle`、`Frustum`×区域（平面 / 三角形 / `AABB` / `OBB` / 球 / 视锥）与多边形
 *  相关的近接触也复用同一距离查询；`Frustum`×线性图元的六半空间裁剪与 `Frustum` 的半空间 / 有界 /
 *  顶点 / 棱枚举复用 `FrustumCalcImpl` 的 `frustum_*` 内部辅助。
 *
 *  非有限输入（NaN / ±Inf）一律走失败通道：
 *  - 公开入口先用 `is_degenerate` 排除非有限输入（`is_degenerate` 已查全部输入分量的有限性，
 *    含独立存放原点的 `Line` / `Ray` / `Segment` 表示）；
 *  - 内部裁剪核（`intersect_slab_2d` / `intersect_slab_3d`）入口再查有限性，避免“比较不成立即不更新”
 *    把 NaN / ±Inf 放行成 `(-inf, +inf)` 这种失败开放区间；参数区间求交只接受落在无界定义域内的 ±Inf；
 *  - SAT 的单轴分离判定（`geo_sat_axis_separated`）把 NaN 投影按“分离”返回（失败关闭），
 *    因此含 NaN 的中间量只会导致“不相交”，不会导致“相交”。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：
 *  - 线性图元的参数域边界夹取用 `kGeometryZeroTolerance`；
 *  - 平行判据用 `kGeometryRelativeEpsilon` 乘以方向 / 法向长度（保留逐向量开方：方向模量级超过 1e9 时
 *    `|d_a|²·|d_b|²` 会溢出 `float` 上界，合并成一次开方会把非平行误判为平行）；
 *  - 区域重叠、相切（含线性 × `Circle` / `Sphere`，与 `Circle`×`Circle` / `Sphere`×`Sphere` 同一相对
 *    容差口径）与 slab 边界用 `geometry_tolerance(scale)`，`scale` 构成写在各公开函数文档块里。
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
#include "IDMath/Geometry/2D/Polygon.hpp"

#include "IDMath/Geometry/3D/Position.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/3D/Ray.hpp"
#include "IDMath/Geometry/3D/Line.hpp"
#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Geometry/3D/Sphere.hpp"
#include "IDMath/Geometry/3D/Frustum.hpp"

#include "IDMath/Calculation/Geometry/IntersectCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Geometry/ProximityCalc.hpp"
#include "IDMath/Calculation/Geometry/SegmentCalc.hpp"
#include "IDMath/Calculation/Geometry/RayCalc.hpp"
#include "IDMath/Calculation/Geometry/LineCalc.hpp"
#include "IDMath/Calculation/Geometry/TriangleCalc.hpp"
#include "IDMath/Calculation/Geometry/AABBCalc.hpp"
#include "IDMath/Calculation/Geometry/OBBCalc.hpp"
#include "IDMath/Calculation/Geometry/CircleCalc.hpp"
#include "IDMath/Calculation/Geometry/PolygonCalc.hpp"
#include "IDMath/Calculation/Geometry/PlaneCalc.hpp"
#include "IDMath/Calculation/Geometry/SphereCalc.hpp"
#include "IDMath/Calculation/Geometry/FrustumCalc.hpp"

#include "IDMath/Detail/GeoCalcCommon.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Geometry2D::Detail
{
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
     *  @brief 2D 线性对的公共判据：偏移、行列式、方向长度平方与平行判定
     *  @note 全部 2D 线性对入口（`intersect` / `intersects` / `intersect_pair`）都只走这一份判据，
     *        保证判据完全一致，并且平行判定与方向长度只算一次（富结果的 `Point` 路径不再重算）
     */
    struct intersect_linear_pair_info_2d
    {
        Vec2  offset;
        float denominator;
        float length_sq_a;
        float length_sq_b;
        bool  is_parallel;
    };

    ID_FORCEINLINE constexpr intersect_linear_pair_info_2d intersect_linear_pair_info(const intersect_linear_2d& linear_a,
                                                                                     const intersect_linear_2d& linear_b) noexcept
    {
        const Vec2 offset = linear_b.origin - linear_a.origin;
        const float denominator = linear_a.direction[0] * linear_b.direction[1]
                                - linear_a.direction[1] * linear_b.direction[0];
        const float length_sq_a = linear_a.direction.length_squared();
        const float length_sq_b = linear_b.direction.length_squared();
        const float parallel_limit = kGeometryRelativeEpsilon * sqrt(length_sq_a) * sqrt(length_sq_b);
        return { offset, denominator, length_sq_a, length_sq_b, !(abs(denominator) > parallel_limit) };
    }

    /**
     *  @brief 2D 非平行线性对的交点参数求解（不含定义域夹取，也不重建见证点）
     *  @param linear_a 第一个线性图元
     *  @param linear_b 第二个线性图元
     *  @param info 由 `intersect_linear_pair_info` 得到的公共判据（调用方保证 `!info.is_parallel`）
     *  @param out_t 沿 A 的参数（输出）
     *  @param out_s 沿 B 的参数（输出）
     */
    ID_FORCEINLINE constexpr void intersect_linear_solve_2d(const intersect_linear_2d& linear_a,
                                                            const intersect_linear_2d& linear_b,
                                                            const intersect_linear_pair_info_2d& info,
                                                            float& out_t,
                                                            float& out_s) noexcept
    {
        out_t = (info.offset[0] * linear_b.direction[1] - info.offset[1] * linear_b.direction[0]) / info.denominator;
        out_s = (info.offset[0] * linear_a.direction[1] - info.offset[1] * linear_a.direction[0]) / info.denominator;
    }

    // 线性 × 线性：解 o1 + t*d1 = o2 + s*d2，两参数各自域检查并夹取（不含见证重建）
    ID_FORCEINLINE constexpr bool intersect_linear_linear_2d(const intersect_linear_2d& linear_a,
                                                            const intersect_linear_2d& linear_b,
                                                            float& out_t,
                                                            float& out_s) noexcept
    {
        const intersect_linear_pair_info_2d info = intersect_linear_pair_info(linear_a, linear_b);
        if (info.is_parallel)
        {
            return false;
        }
        float t = 0.0f;
        float s = 0.0f;
        intersect_linear_solve_2d(linear_a, linear_b, info, t, s);
        if (!::ID::Math::Detail::geo_clamp_parameter(t, linear_a.t_min, linear_a.t_max)
            || !::ID::Math::Detail::geo_clamp_parameter(s, linear_b.t_min, linear_b.t_max))
        {
            return false;
        }
        out_t = t;
        out_s = s;
        return true;
    }

    // 线性 × 圆：二次求根与相切分支统一在 `geo_linear_ball_interval`（相切判定与 Circle×Circle /
    // Sphere×Sphere 同一相对容差口径：圆心到线性图元点集的距离不超过 radius + tol，等价于
    // disc >= -4 * a * tol * (2 * radius + tol)，disc == 4 * a * (radius² - 距离²)）
    ID_FORCEINLINE constexpr bool intersect_linear_circle_2d(const intersect_linear_2d& linear,
                                                            const Circle& circle,
                                                            LinearInterval* out) noexcept
    {
        const Vec2 offset = linear.origin - circle.center;
        const float a = linear.direction.dot(linear.direction);
        const float b = 2.0f * offset.dot(linear.direction);
        const float c = offset.dot(offset) - circle.radius * circle.radius;
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(
            linear.origin, linear.direction, circle.center, circle.radius));
        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!::ID::Math::Detail::geo_linear_ball_interval(a, b, c, circle.radius, tolerance,
                                                          linear.t_min, linear.t_max, t_near, t_far))
        {
            return false;
        }

        if (out != nullptr)
        {
            out->t_near = t_near;
            out->t_far = t_far;
        }
        return true;
    }

    /**
     *  @brief 两圆相交的公共判据（圆心距与圆心距平方，不重建见证点）
     *  @param circle_a 第一个圆
     *  @param circle_b 第二个圆
     *  @param out_distance 成功时写回圆心距（供见证重建复用）
     *  @param out_distance_squared 成功时写回圆心距平方（供见证重建复用）
     *  @return 圆心不重合（圆心距 `> kGeometryZeroTolerance`）且两圆在容差内相交时为 `true`
     *  @note `intersects` 只调用本判据，不重建见证；两个交点只在 `intersect(..., CircleIntersection&)` 计算
     */
    ID_FORCEINLINE constexpr bool intersect_circle_circle_2d_overlap(const Circle& circle_a,
                                                                     const Circle& circle_b,
                                                                     float& out_distance,
                                                                     float& out_distance_squared) noexcept
    {
        const Vec2 diff = circle_b.center - circle_a.center;
        const float distance_squared = diff.length_squared();
        if (!(distance_squared > kGeometryZeroToleranceSquared))
        {
            return false;
        }

        const float distance = sqrt(distance_squared);
        const float tolerance = geometry_tolerance(
            ::ID::Math::Detail::geo_calc_scale(circle_a.center, circle_b.center, circle_a.radius, circle_b.radius));
        if (!(distance <= circle_a.radius + circle_b.radius + tolerance)
            || distance < abs(circle_a.radius - circle_b.radius) - tolerance)
        {
            return false;
        }

        out_distance = distance;
        out_distance_squared = distance_squared;
        return true;
    }

    // 圆 × 圆：标准两圆求交，相切单点；容差内相切时见证点不保证精确落在圆面上（见公开头文档）
    ID_FORCEINLINE constexpr bool intersect_circle_circle_2d(const Circle& circle_a,
                                                            const Circle& circle_b,
                                                            CircleIntersection& out) noexcept
    {
        float distance = 0.0f;
        float distance_squared = 0.0f;
        if (!intersect_circle_circle_2d_overlap(circle_a, circle_b, distance, distance_squared))
        {
            return false;
        }

        const Vec2 diff = circle_b.center - circle_a.center;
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

    // 一组 2D 点在未单位化轴上的投影区间（两侧同名重载服务于 SAT 各配对）
    template <std::size_t Count>
    ID_FORCEINLINE constexpr void intersect_project_range_2d(const Position (&points)[Count],
                                                             const Vec2& axis,
                                                             float& out_min,
                                                             float& out_max) noexcept
    {
        float minimum = intersect_project(points[0], axis);
        float maximum = minimum;
        for (std::size_t index = 1; index < Count; ++index)
        {
            const float projection = intersect_project(points[index], axis);
            if (projection < minimum)
            {
                minimum = projection;
            }
            if (projection > maximum)
            {
                maximum = projection;
            }
        }
        out_min = minimum;
        out_max = maximum;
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
            return ::ID::Math::Detail::geo_calc_scale(obb.center, obb.axis_x, obb.axis_y, obb.half_extent);
        }
        else
        {
            // CenterAndXAxis：派生出的局部 Y 轴分量与 axis_x 等幅，不重复计入
            return ::ID::Math::Detail::geo_calc_scale(obb.center, obb.axis_x, obb.half_extent);
        }
    }

    // OBB 在未单位化轴上的投影区间：中心投影 ± 半尺寸在该轴上的投影半径
    ID_FORCEINLINE constexpr void intersect_project_obb_2d(const intersect_obb_2d& obb,
                                                           const Vec2& axis,
                                                           float& out_min,
                                                           float& out_max) noexcept
    {
        const float center = axis[0] * obb.center.x() + axis[1] * obb.center.y();
        const float radius = abs(axis.dot(obb.axis_x)) * obb.half_extent[0]
                           + abs(axis.dot(obb.axis_y)) * obb.half_extent[1];
        out_min = center - radius;
        out_max = center + radius;
    }

    // AABB（MinMax）在未单位化轴上的投影区间：中心投影 ± 半尺寸支撑和
    ID_FORCEINLINE constexpr void intersect_project_aabb_2d(const AABB<AABBDataStructure::MinMax>& bounds,
                                                           const Vec2& axis,
                                                           float& out_min,
                                                           float& out_max) noexcept
    {
        const float center_x = (bounds.min.x() + bounds.max.x()) * 0.5f;
        const float center_y = (bounds.min.y() + bounds.max.y()) * 0.5f;
        const float half_x = (bounds.max.x() - bounds.min.x()) * 0.5f;
        const float half_y = (bounds.max.y() - bounds.min.y()) * 0.5f;
        const float center = axis[0] * center_x + axis[1] * center_y;
        const float radius = abs(axis[0]) * half_x + abs(axis[1]) * half_y;
        out_min = center - radius;
        out_max = center + radius;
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

    /**
     *  @brief 2D 三角形 SAT：两三角形 6 条边的法向
     *  @param a0 / a1 / a2 第一个三角形的三个顶点
     *  @param b0 / b1 / b2 第二个三角形的三个顶点
     *  @param tolerance 世界距离单位下的容差
     *  @return 6 根边法向上都未在容差外分离时为 `true`
     *  @note 边法向按未单位化向量使用，容差由 `geo_sat_axis_separated` 折算成 `tolerance * |法向|`，
     *        与“先归一化再按 `tolerance` 比较”等价，省掉每轴的归一化除法；只有出现正间隙时才开方。
     *        退化的边法向（`|法向|² <= kGeometryZeroToleranceSquared`）跳过
     */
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

                float min_a = 0.0f;
                float max_a = 0.0f;
                float min_b = 0.0f;
                float max_b = 0.0f;
                intersect_project_range_2d(a, normal, min_a, max_a);
                intersect_project_range_2d(b, normal, min_b, max_b);
                if (::ID::Math::Detail::geo_sat_axis_separated(min_a, max_a, min_b, max_b, length_squared, tolerance))
                {
                    return false;
                }
            }
        }
        return true;
    }

    // 2D 三角形 × AABB（SAT：AABB 的世界两轴 + 三角形三条边的法向）
    ID_FORCEINLINE constexpr bool intersect_triangle_aabb_overlap_2d(const Position& a0,
                                                                     const Position& a1,
                                                                     const Position& a2,
                                                                     const AABB<AABBDataStructure::MinMax>& bounds,
                                                                     float tolerance) noexcept
    {
        const Position triangle[3]{ a0, a1, a2 };
        const Vec2 box_axes[2]{ Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f } };
        for (std::size_t index = 0; index < 2; ++index)
        {
            float min_triangle = 0.0f;
            float max_triangle = 0.0f;
            float min_box = 0.0f;
            float max_box = 0.0f;
            intersect_project_range_2d(triangle, box_axes[index], min_triangle, max_triangle);
            intersect_project_aabb_2d(bounds, box_axes[index], min_box, max_box);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box,
                                                           box_axes[index].length_squared(), tolerance))
            {
                return false;
            }
        }
        for (std::size_t edge_index = 0; edge_index < 3; ++edge_index)
        {
            const Vec2 edge = triangle[(edge_index + 1) % 3] - triangle[edge_index];
            const Vec2 normal{ -edge[1], edge[0] };
            const float length_squared = normal.length_squared();
            if (!(length_squared > kGeometryZeroToleranceSquared))
            {
                continue;
            }
            float min_triangle = 0.0f;
            float max_triangle = 0.0f;
            float min_box = 0.0f;
            float max_box = 0.0f;
            intersect_project_range_2d(triangle, normal, min_triangle, max_triangle);
            intersect_project_aabb_2d(bounds, normal, min_box, max_box);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box, length_squared, tolerance))
            {
                return false;
            }
        }
        return true;
    }

    // 2D 三角形 × OBB（SAT：OBB 的两根局部轴 + 三角形三条边的法向）
    ID_FORCEINLINE constexpr bool intersect_triangle_obb_overlap_2d(const Position& a0,
                                                                    const Position& a1,
                                                                    const Position& a2,
                                                                    const intersect_obb_2d& obb,
                                                                    float tolerance) noexcept
    {
        const Position triangle[3]{ a0, a1, a2 };
        const Vec2 obb_axes[2]{ obb.axis_x, obb.axis_y };
        for (std::size_t index = 0; index < 2; ++index)
        {
            float min_triangle = 0.0f;
            float max_triangle = 0.0f;
            float min_box = 0.0f;
            float max_box = 0.0f;
            intersect_project_range_2d(triangle, obb_axes[index], min_triangle, max_triangle);
            intersect_project_obb_2d(obb, obb_axes[index], min_box, max_box);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box,
                                                           obb_axes[index].length_squared(), tolerance))
            {
                return false;
            }
        }
        for (std::size_t edge_index = 0; edge_index < 3; ++edge_index)
        {
            const Vec2 edge = triangle[(edge_index + 1) % 3] - triangle[edge_index];
            const Vec2 normal{ -edge[1], edge[0] };
            const float length_squared = normal.length_squared();
            if (!(length_squared > kGeometryZeroToleranceSquared))
            {
                continue;
            }
            float min_triangle = 0.0f;
            float max_triangle = 0.0f;
            float min_box = 0.0f;
            float max_box = 0.0f;
            intersect_project_range_2d(triangle, normal, min_triangle, max_triangle);
            intersect_project_obb_2d(obb, normal, min_box, max_box);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box, length_squared, tolerance))
            {
                return false;
            }
        }
        return true;
    }

    // 2D AABB × OBB（SAT：AABB 的世界两轴 + OBB 的两根局部轴）
    ID_FORCEINLINE constexpr bool intersect_aabb_obb_overlap_2d(const AABB<AABBDataStructure::MinMax>& bounds,
                                                                const intersect_obb_2d& obb,
                                                                float tolerance) noexcept
    {
        const Vec2 axes[4]{ Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, obb.axis_x, obb.axis_y };
        for (std::size_t index = 0; index < 4; ++index)
        {
            float min_box = 0.0f;
            float max_box = 0.0f;
            float min_obb = 0.0f;
            float max_obb = 0.0f;
            intersect_project_aabb_2d(bounds, axes[index], min_box, max_box);
            intersect_project_obb_2d(obb, axes[index], min_obb, max_obb);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_box, max_box, min_obb, max_obb,
                                                           axes[index].length_squared(), tolerance))
            {
                return false;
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

    /**
     *  @brief 2D slab 核心：在给定坐标空间里把线性图元与盒边界求交
     *  @param origin 该空间的线性图元原点
     *  @param direction 该空间的线性图元方向
     *  @param minimum 该空间的盒最小边界（已含容差扩张）
     *  @param maximum 该空间的盒最大边界（已含容差扩张）
     *  @param t_near 区间下端（输出）
     *  @param t_far 区间上端（输出）
     *  @return 线性图元与盒有交或容差内相切时为 `true`；某轴在容差外分离时为 `false`
     *  @note 该轴方向分量 `|d_i| <= kGeometryRelativeEpsilon * |d|` 视为平行，此时用边界包含判定。
     *        入口先判全部输入有限：非有限（NaN 与 ±Inf）输入一律返回 `false`，不进入“比较不成立即不更新”
     *        的失败开放路径；出口再确认两个端点有限（有界盒的裁剪结果必须是有限参数）
     */
    ID_FORCEINLINE constexpr bool intersect_slab_2d(const Vec2& origin,
                                                    const Vec2& direction,
                                                    const Vec2& minimum,
                                                    const Vec2& maximum,
                                                    float& t_near,
                                                    float& t_far) noexcept
    {
        if (!::ID::Math::Detail::geo_all_finite(origin, direction, minimum, maximum))
        {
            return false;
        }
        const float infinity = std::numeric_limits<float>::infinity();
        t_near = -infinity;
        t_far = infinity;

        const float direction_length = sqrt(direction.length_squared());
        // 平行阈值与轴无关，循环外算一次（同一乘积，逐轴重算与提外逐位一致）
        const float parallel_limit = kGeometryRelativeEpsilon * direction_length;
        for (std::size_t axis = 0; axis < 2; ++axis)
        {
            if (abs(direction[axis]) <= parallel_limit)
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
        return ::ID::Math::Detail::geo_all_finite(t_near, t_far);
    }

    // 2D 线性 × AABB：逐轴 slab 后与线性图元的参数定义域求交（out 为空时只判交、不写区间）
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_aabb_2d(const intersect_linear_2d& linear,
                                                           const AABB<DataStructure>& box,
                                                           LinearInterval* out) noexcept
    {
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const float tolerance = geometry_tolerance(
            ::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max, linear.origin));
        const Vec2 minimum{ bounds.min.x() - tolerance, bounds.min.y() - tolerance };
        const Vec2 maximum{ bounds.max.x() + tolerance, bounds.max.y() + tolerance };

        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!intersect_slab_2d(static_cast<const Vec2&>(linear.origin), linear.direction, minimum, maximum, t_near, t_far))
        {
            return false;
        }
        if (!::ID::Math::Detail::geo_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }

        if (out != nullptr)
        {
            out->t_near = t_near;
            out->t_far = t_far;
        }
        return true;
    }

    // 2D 线性 × OBB：局部坐标 slab（轴只提取一次，t 不变；out 为空时只判交、不写区间）
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_obb_2d(const intersect_linear_2d& linear,
                                                          const OBB<DataStructure>& obb,
                                                          LinearInterval* out) noexcept
    {
        const intersect_obb_2d axes = intersect_extract_obb(obb);
        const float tolerance = geometry_tolerance(max(intersect_obb_scale(obb),
                                                       ::ID::Math::Detail::geo_calc_scale(linear.origin)));

        const Vec2 offset = linear.origin - axes.center;
        const Vec2 local_origin{ offset.dot(axes.axis_x), offset.dot(axes.axis_y) };
        const Vec2 local_direction{ linear.direction.dot(axes.axis_x), linear.direction.dot(axes.axis_y) };
        const Vec2 minimum{ -axes.half_extent[0] - tolerance, -axes.half_extent[1] - tolerance };
        const Vec2 maximum{ axes.half_extent[0] + tolerance, axes.half_extent[1] + tolerance };

        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!intersect_slab_2d(local_origin, local_direction, minimum, maximum, t_near, t_far))
        {
            return false;
        }
        if (!::ID::Math::Detail::geo_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }

        if (out != nullptr)
        {
            out->t_near = t_near;
            out->t_far = t_far;
        }
        return true;
    }

    // 2D 线性 × 三角形：三条边的单位内法向半空间裁剪，再与线性图元的参数定义域求交
    // （out 为空时只判交、不写区间；判据与写入同一份实现）
    template <TriangleDataStructure DataStructure>
    constexpr bool intersect_linear_triangle_2d(const intersect_linear_2d& linear,
                                                const Triangle<DataStructure>& triangle,
                                                LinearInterval* out) noexcept
    {
        Position vertex_a{};
        Position vertex_b{};
        Position vertex_c{};
        ::ID::Math::Detail::geo_extract_triangle(triangle, vertex_a, vertex_b, vertex_c);
        const float tolerance = geometry_tolerance(
            ::ID::Math::Detail::geo_calc_scale(vertex_a, vertex_b, vertex_c, linear.origin));
        const float direction_length = sqrt(linear.direction.length_squared());

        const Position vertices[3]{ vertex_a, vertex_b, vertex_c };
        const Vec2 edge_ab = vertex_b - vertex_a;
        const Vec2 edge_ac = vertex_c - vertex_a;
        // 顶点环绕方向（非退化三角形下叉积标量绝不为 0），决定每条边的内侧法向
        const bool is_ccw = (edge_ab[0] * edge_ac[1] - edge_ab[1] * edge_ac[0]) > 0.0f;

        const float infinity = std::numeric_limits<float>::infinity();
        float t_near = -infinity;
        float t_far = infinity;
        for (std::size_t edge_index = 0; edge_index < 3; ++edge_index)
        {
            const Position& edge_start = vertices[edge_index];
            const Position& edge_end = vertices[(edge_index + 1) % 3];
            const Vec2 edge = edge_end - edge_start;
            const float edge_length_squared = edge.length_squared();
            if (!(edge_length_squared > 0.0f))
            {
                continue;
            }
            const float edge_length = sqrt(edge_length_squared);
            const Vec2 left_normal{ -edge[1] / edge_length, edge[0] / edge_length };
            const Vec2 inward = is_ccw ? left_normal : -left_normal;
            // 半空间约束：dot(inward, origin + t * direction) >= dot(inward, edge_start) - tolerance
            const float slope = inward.dot(linear.direction);
            const float base = intersect_project(linear.origin, inward) - intersect_project(edge_start, inward) + tolerance;
            if (abs(slope) <= kGeometryRelativeEpsilon * direction_length)
            {
                if (!(base >= 0.0f))
                {
                    return false;
                }
            }
            else
            {
                const float boundary = -base / slope;
                if (slope > 0.0f)
                {
                    if (boundary > t_near)
                    {
                        t_near = boundary;
                    }
                }
                else
                {
                    if (boundary < t_far)
                    {
                        t_far = boundary;
                    }
                }
                if (t_near > t_far)
                {
                    return false;
                }
            }
        }
        if (!::ID::Math::Detail::geo_all_finite(t_near, t_far))
        {
            return false;
        }
        if (!::ID::Math::Detail::geo_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }

        if (out != nullptr)
        {
            out->t_near = t_near;
            out->t_far = t_far;
        }
        return true;
    }

    // 多边形全部顶点分量的最大绝对值（`geometry_tolerance(scale)` 的顶点侧 scale 口径）
    ID_FORCEINLINE constexpr float intersect_polygon_scale(const Polygon& polygon) noexcept
    {
        float scale = 0.0f;
        for (std::size_t index = 0; index < polygon.vertices.size(); ++index)
        {
            const float vertex_scale = ::ID::Math::Detail::geo_calc_scale(polygon.vertices[index]);
            if (vertex_scale > scale)
            {
                scale = vertex_scale;
            }
        }
        return scale;
    }

    // 点到 2D AABB（MinMax）的距离平方：逐轴夹取后的差向量长度平方
    ID_FORCEINLINE constexpr float intersect_point_aabb_distance_squared_2d(const AABB<AABBDataStructure::MinMax>& bounds,
                                                                           const Position& point) noexcept
    {
        float offset_x = 0.0f;
        if (point.x() < bounds.min.x())
        {
            offset_x = bounds.min.x() - point.x();
        }
        else if (point.x() > bounds.max.x())
        {
            offset_x = point.x() - bounds.max.x();
        }
        float offset_y = 0.0f;
        if (point.y() < bounds.min.y())
        {
            offset_y = bounds.min.y() - point.y();
        }
        else if (point.y() > bounds.max.y())
        {
            offset_y = point.y() - bounds.max.y();
        }
        return offset_x * offset_x + offset_y * offset_y;
    }

    // 点到 2D OBB 的距离平方：先把点换算到 OBB 局部坐标再逐轴夹取
    ID_FORCEINLINE constexpr float intersect_point_obb_distance_squared_2d(const intersect_obb_2d& obb,
                                                                          const Position& point) noexcept
    {
        const Vec2 offset = point - obb.center;
        const float local_x = offset.dot(obb.axis_x);
        const float local_y = offset.dot(obb.axis_y);
        float difference_x = 0.0f;
        if (local_x < -obb.half_extent[0])
        {
            difference_x = -obb.half_extent[0] - local_x;
        }
        else if (local_x > obb.half_extent[0])
        {
            difference_x = local_x - obb.half_extent[0];
        }
        float difference_y = 0.0f;
        if (local_y < -obb.half_extent[1])
        {
            difference_y = -obb.half_extent[1] - local_y;
        }
        else if (local_y > obb.half_extent[1])
        {
            difference_y = local_y - obb.half_extent[1];
        }
        return difference_x * difference_x + difference_y * difference_y;
    }

    /**
     *  @brief 2D 盒标架（中心 + 两根局部轴 + 半尺寸）× 多边形填充区域的重叠判定
     *  @param center 盒中心
     *  @param axis_x / axis_y 盒的两根正交单位局部轴
     *  @param half_extent 沿局部轴的半尺寸
     *  @param polygon 多边形（偶数-奇数填充，闭合边由尾点连回头点隐含）
     *  @param tolerance 世界距离单位下的容差
     *  @return 区域重叠或容差内相切时为 `true`
     *  @note 判据三选一（任一成立即重叠）：多边形某个顶点落在容差扩张后的盒内；盒的四个角点落在多边形
     *        填充内（`contains`，奇偶规则带容差）；多边形某条边与容差扩张后的盒相交（局部坐标 slab，
     *        与线性 × AABB / OBB 同一裁剪核，交集限制在线段参数 `[0, 1]` 内）。
     *        轴假定正交单位（与 2D OBB 的既有前提一致）；复杂度 O(n)，无分配
     */
    constexpr bool intersect_box_polygon_overlap_2d(const Position& center,
                                                                  const Vec2& axis_x,
                                                                  const Vec2& axis_y,
                                                                  const Vec2& half_extent,
                                                                  const Polygon& polygon,
                                                                  float tolerance) noexcept
    {
        const std::size_t count = polygon.vertices.size();
        if (count < 3)
        {
            return false;
        }
        const Vec2 local_minimum{ -half_extent[0] - tolerance, -half_extent[1] - tolerance };
        const Vec2 local_maximum{ half_extent[0] + tolerance, half_extent[1] + tolerance };

        for (std::size_t index = 0; index < count; ++index)
        {
            const Vec2 offset = polygon.vertices[index] - center;
            const float local_x = offset.dot(axis_x);
            const float local_y = offset.dot(axis_y);
            if (local_x >= local_minimum[0] && local_x <= local_maximum[0]
                && local_y >= local_minimum[1] && local_y <= local_maximum[1])
            {
                return true;
            }
        }
        for (std::size_t corner = 0; corner < 4; ++corner)
        {
            const float sign_x = (corner & 1u) == 0u ? 1.0f : -1.0f;
            const float sign_y = (corner & 2u) == 0u ? 1.0f : -1.0f;
            const Position corner_point = center + axis_x * (sign_x * half_extent[0]) + axis_y * (sign_y * half_extent[1]);
            if (contains(polygon, corner_point))
            {
                return true;
            }
        }
        for (std::size_t index = 0; index < count; ++index)
        {
            const Position& start_point = polygon.vertices[index];
            const Position& end_point = polygon.vertices[(index + 1) % count];
            const Vec2 start_offset = start_point - center;
            const Vec2 end_offset = end_point - center;
            const Vec2 local_start{ start_offset.dot(axis_x), start_offset.dot(axis_y) };
            const Vec2 local_end{ end_offset.dot(axis_x), end_offset.dot(axis_y) };
            const Vec2 edge{ local_end[0] - local_start[0], local_end[1] - local_start[1] };
            if (!(edge.length_squared() > kGeometryZeroToleranceSquared))
            {
                continue;
            }
            float t_near = 0.0f;
            float t_far = 0.0f;
            if (!intersect_slab_2d(local_start, edge, local_minimum, local_maximum, t_near, t_far))
            {
                continue;
            }
            if (::ID::Math::Detail::geo_clip_interval(t_near, t_far, 0.0f, 1.0f))
            {
                return true;
            }
        }
        return false;
    }

    /**
     *  @brief 2D 三角形 × 多边形填充区域的重叠判定
     *  @param triangle 三角形（任意表示）
     *  @param a0 / a1 / a2 该三角形的三个顶点（调用方已还原）
     *  @param polygon 多边形
     *  @return 区域重叠或容差内相切时为 `true`
     *  @note 判据三选一：多边形某个顶点落在三角形内（`TriangleCalc::contains`）；三角形某个顶点落在
     *        多边形填充内（`PolygonCalc::contains`，奇偶规则带容差）；多边形某条边与三角形相交
     *        （半空间裁剪核，与线性 × 三角形同一口径，交集限制在线段参数 `[0, 1]` 内）。
     *        三个判据各自的容差都由被调用的图元运算按自己的 `scale` 口径给出（`contains` 与
     *        `intersect(Linear, Triangle)` 自带 `geometry_tolerance(scale)`），本函数不另算容差。
     *        复杂度 O(n)，无分配
     */
    template <TriangleDataStructure DataStructure>
    constexpr bool intersect_triangle_polygon_overlap_2d(const Triangle<DataStructure>& triangle,
                                                                       const Position& a0,
                                                                       const Position& a1,
                                                                       const Position& a2,
                                                                       const Polygon& polygon) noexcept
    {
        const std::size_t count = polygon.vertices.size();
        if (count < 3)
        {
            return false;
        }
        for (std::size_t index = 0; index < count; ++index)
        {
            if (contains(triangle, polygon.vertices[index]))
            {
                return true;
            }
        }
        if (contains(polygon, a0) || contains(polygon, a1) || contains(polygon, a2))
        {
            return true;
        }
        for (std::size_t index = 0; index < count; ++index)
        {
            const Segment<SegmentDataStructure::TwoPoints> edge{ polygon.vertices[index], polygon.vertices[(index + 1) % count] };
            if (is_degenerate(edge))
            {
                continue;
            }
            LinearInterval interval{};
            if (intersect_linear_triangle_2d(intersect_extract(edge), triangle, &interval))
            {
                return true;
            }
        }
        return false;
    }

    /**
     *  @brief 2D 多边形 × 多边形的重叠判定（奇偶填充语义 + 边与边相交）
     *  @param polygon_a 第一个多边形
     *  @param polygon_b 第二个多边形
     *  @param tolerance 世界距离单位下的容差
     *  @return 区域重叠或容差内相切时为 `true`
     *  @note 判据三选一：A 的某个顶点落在 B 的填充内（`PolygonCalc::contains`，奇偶规则带容差）；B 的
     *        某个顶点落在 A 的填充内；某条 A 边与某条 B 边的最近距离不超过 `tolerance`
     *        （`ProximityCalc` 的线段 × 线段最近距离平方，相交为 0，同时覆盖容差内近接触）。
     *        复杂度 O(n·m)，无分配
     */
    constexpr bool intersect_polygon_polygon_overlap_2d(const Polygon& polygon_a,
                                                                       const Polygon& polygon_b,
                                                                       float tolerance) noexcept
    {
        const std::size_t count_a = polygon_a.vertices.size();
        const std::size_t count_b = polygon_b.vertices.size();
        if (count_a < 3 || count_b < 3)
        {
            return false;
        }
        for (std::size_t index = 0; index < count_a; ++index)
        {
            if (contains(polygon_b, polygon_a.vertices[index]))
            {
                return true;
            }
        }
        for (std::size_t index = 0; index < count_b; ++index)
        {
            if (contains(polygon_a, polygon_b.vertices[index]))
            {
                return true;
            }
        }
        const float tolerance_squared = tolerance * tolerance;
        for (std::size_t index_a = 0; index_a < count_a; ++index_a)
        {
            const Segment<SegmentDataStructure::TwoPoints> edge_a{ polygon_a.vertices[index_a],
                                                                  polygon_a.vertices[(index_a + 1) % count_a] };
            if (is_degenerate(edge_a))
            {
                continue;
            }
            for (std::size_t index_b = 0; index_b < count_b; ++index_b)
            {
                const Segment<SegmentDataStructure::TwoPoints> edge_b{ polygon_b.vertices[index_b],
                                                                      polygon_b.vertices[(index_b + 1) % count_b] };
                if (is_degenerate(edge_b))
                {
                    continue;
                }
                if (distance_squared(edge_a, edge_b) <= tolerance_squared)
                {
                    return true;
                }
            }
        }
        return false;
    }

    /**
     *  @brief 2D 线性图元与多边形填充区域的相交判定（奇偶填充精确判定，不用包络）
     *  @param linear_primitive 原始线性图元（`Line` / `Ray` / `Segment`，调用方已排除退化与非有限输入）
     *  @param linear 该线性图元的规范参数（取 `scale` 用）
     *  @param polygon 多边形（偶数-奇数填充；调用方已排除退化与非有限顶点）
     *  @return 线性图元与其参数定义域内的点与闭合填充区域的距离不超过 `tol` 时为 `true`
     *  @note 判据 `closest_points(linear_primitive, polygon).distance_squared <= tol²`：线性图元的规范原点
     *        落在填充内（`contains`，奇偶规则）时距离为 `0`；否则距离是到闭合边界的最近距离（逐边 O(n)）。
     *        线性图元与其定义域内点连通，因此仅在原点不在填充内且距离闭合边界超过 `tol` 时才判定为 false，
     *        凹多边形缺口内的线段不会被误判。`intersect(..., LinearInterval&)` 走包络语义（凹多边形多个
     *        内部段不区分间隙），两者口径不同，各自文档均已写明
     */
    template <typename LinearType>
    constexpr bool intersect_linear_polygon_2d_overlap(const LinearType& linear_primitive,
                                                       const intersect_linear_2d& linear,
                                                       const Polygon& polygon) noexcept
    {
        const float scale = max(::ID::Math::Detail::geo_calc_scale(linear.origin, linear.direction),
                                intersect_polygon_scale(polygon));
        const float tolerance = geometry_tolerance(scale);
        return closest_points(linear_primitive, polygon).distance_squared <= tolerance * tolerance;
    }

    /**
     *  @brief 2D 线性图元 × 多边形填充区域的参数包络区间
     *  @param linear_primitive 原始线性图元（`Line` / `Ray` / `Segment`，仅用于容差内近接触时的最近点查询）
     *  @param linear 该线性图元的规范参数（调用方已排除退化与非有限输入）
     *  @param polygon 多边形（偶数-奇数填充；调用方已排除退化与非有限顶点）
     *  @param out_t_near 区间下端（成功时写回）
     *  @param out_t_far 区间上端（成功时写回）
     *  @return 线性图元与多边形填充区域相交或容差内近接触时为 `true`；失败时不修改两个出参
     *  @note 1) 沿所在直线逐边收集与闭合边界相交的参数：普通跨越按半开奇偶规则（一侧闭 `<= 0`、
     *        另一侧开 `> 0`）；与所在直线共线的边（两端均 `side == 0`，半开规则不产生跨越）把两端参数
     *        都计入，使同一直线的正反向给出同一区间；取全部参数的外包 `[t_low, t_high]`。该外包是填充内
     *        参数集合的超集：凸多边形下与填充参数集合一致，凹多边形有多个内部段时不区分间隙（需要精确
     *        判定时用 `intersects`）；
     *        2) 外包两端各沿参数轴外扩 `tol / |d|`（容差在直线方向上的投影），容差内相切算相交；外扩后
     *        两端非有限（极小非退化方向配极大有限顶点时 `tol / |d|` 溢出）按失败处理；
     *        3) 没有任何跨越参数时退回 `closest_points(linear_primitive, polygon)`：最近距离平方不超过
     *        `tol²` 时以最近点参数给退化区间，否则失败；
     *        4) 再与线性图元的参数定义域求交（`kGeometryZeroTolerance` 夹取）。
     *        `tol = geometry_tolerance(scale)`，`scale` 取线性图元原点 / 方向与多边形全部顶点全部分量
     *        绝对值最大者。复杂度 O(n)（n 为顶点数），无分配
     */
    template <typename LinearType>
    constexpr bool intersect_linear_polygon_2d_interval(const LinearType& linear_primitive,
                                                        const intersect_linear_2d& linear,
                                                        const Polygon& polygon,
                                                        float& out_t_near,
                                                        float& out_t_far) noexcept
    {
        const std::size_t count = polygon.vertices.size();
        if (count < 3)
        {
            return false;
        }
        const float scale = max(::ID::Math::Detail::geo_calc_scale(linear.origin, linear.direction),
                                intersect_polygon_scale(polygon));
        const float tolerance = geometry_tolerance(scale);
        const float direction_length_squared = linear.direction.length_squared();
        if (!(direction_length_squared > 0.0f) || !::ID::Math::Detail::geo_scalar_is_finite(direction_length_squared))
        {
            return false;
        }

        const auto side_of = [&linear](const Position& point) constexpr noexcept
        {
            const float offset_x = point.x() - linear.origin.x();
            const float offset_y = point.y() - linear.origin.y();
            return linear.direction[0] * offset_y - linear.direction[1] * offset_x;
        };
        const auto parameter_of = [&linear, direction_length_squared](const Position& point) constexpr noexcept
        {
            const Vec2 offset = point - linear.origin;
            return offset.dot(linear.direction) / direction_length_squared;
        };

        bool has_crossing = false;
        bool crossing_valid = true;
        float t_low = 0.0f;
        float t_high = 0.0f;
        const auto offer = [&](float parameter) constexpr noexcept
        {
            if (!::ID::Math::Detail::geo_scalar_is_finite(parameter))
            {
                crossing_valid = false;
                return;
            }
            if (!has_crossing)
            {
                t_low = parameter;
                t_high = parameter;
                has_crossing = true;
            }
            else if (parameter < t_low)
            {
                t_low = parameter;
            }
            else if (parameter > t_high)
            {
                t_high = parameter;
            }
        };

        Position previous = polygon.vertices[count - 1];
        float previous_side = side_of(previous);
        for (std::size_t index = 0; index < count; ++index)
        {
            const Position current = polygon.vertices[index];
            const float current_side = side_of(current);
            if (previous_side == 0.0f && current_side == 0.0f)
            {
                // 与所在直线共线的边：整条边都在直线上，两端参数都计入外包（正反向直线据此给出同一区间）
                offer(parameter_of(previous));
                offer(parameter_of(current));
            }
            else if ((previous_side <= 0.0f && current_side > 0.0f)
                     || (previous_side > 0.0f && current_side <= 0.0f))
            {
                const Vec2 edge = current - previous;
                const Vec2 start_offset = previous - linear.origin;
                // t = cross(a - o, b - a) / cross(d, b - a) = cross(a - o, b - a) / (s_b - s_a)
                offer((start_offset[0] * edge[1] - start_offset[1] * edge[0]) / (current_side - previous_side));
            }
            if (!crossing_valid)
            {
                break;
            }
            previous = current;
            previous_side = current_side;
        }

        if (crossing_valid && has_crossing)
        {
            const float margin = tolerance / sqrt(direction_length_squared);
            float t_near = t_low - margin;
            float t_far = t_high + margin;
            if (!::ID::Math::Detail::geo_all_finite(t_near, t_far))
            {
                return false;
            }
            if (!::ID::Math::Detail::geo_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
            {
                return false;
            }
            out_t_near = t_near;
            out_t_far = t_far;
            return true;
        }

        const ProximityResult proximity = closest_points(linear_primitive, polygon);
        if (!(proximity.distance_squared <= tolerance * tolerance))
        {
            return false;
        }
        float t_near = proximity.parameter_a;
        float t_far = t_near;
        if (!::ID::Math::Detail::geo_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }
        out_t_near = t_near;
        out_t_far = t_far;
        return true;
    }

    /**
     *  @brief 共线线性对的公共参数区间与三态判定
     *  @param linear_a 第一个线性图元（公共区间以 A 的参数空间为基准）
     *  @param linear_b 第二个线性图元
     *  @param t_offset B 参数到 A 参数的映射常数项：`t(s) = t_offset + t_slope * s`
     *  @param t_slope B 参数到 A 参数的映射斜率（共线且非退化，故非零）
     *  @param s_offset A 参数到 B 参数的映射常数项：`s(t) = s_offset + s_slope * t`
     *  @param s_slope A 参数到 B 参数的映射斜率
     *  @param out 成功时写 `state` / 双方参数区间 / 见证点；失败时不修改
     *  @return 公共集合非空（含 `kGeometryZeroTolerance` 内相切）时为 `true`；共线但分离超出容差时为 `false`
     *  @note 公共集合退化为单点（`t_far == t_near`）为 `Point`；否则按双方参数域是否完全相同区分
     *        `Coincident` 与 `Overlap`；见证取公共集合上最靠近 A 参数 `0` 的点
     */
    ID_FORCEINLINE constexpr bool intersect_collinear_interval_2d(const intersect_linear_2d& linear_a,
                                                                  const intersect_linear_2d& linear_b,
                                                                  float t_offset,
                                                                  float t_slope,
                                                                  float s_offset,
                                                                  float s_slope,
                                                                  LinearPairIntersection& out) noexcept
    {
        const float mapped_first = t_offset + linear_b.t_min * t_slope;
        const float mapped_second = t_offset + linear_b.t_max * t_slope;
        const float b_min = mapped_first < mapped_second ? mapped_first : mapped_second;
        const float b_max = mapped_first < mapped_second ? mapped_second : mapped_first;

        float t_near = linear_a.t_min > b_min ? linear_a.t_min : b_min;
        float t_far = linear_a.t_max < b_max ? linear_a.t_max : b_max;
        if (t_far < t_near)
        {
            if (!(t_near - t_far <= kGeometryZeroTolerance))
            {
                return false;
            }
            t_far = t_near;
        }

        out.t_near = t_near;
        out.t_far = t_far;
        const float s_first = s_offset + t_near * s_slope;
        const float s_second = s_offset + t_far * s_slope;
        out.s_near = s_first < s_second ? s_first : s_second;
        out.s_far = s_first < s_second ? s_second : s_first;
        out.distance_squared = 0.0f;
        if (t_far > t_near)
        {
            out.state = (::ID::Math::Detail::geo_bound_equal(linear_a.t_min, b_min)
                         && ::ID::Math::Detail::geo_bound_equal(linear_a.t_max, b_max))
                      ? IntersectionState::Coincident
                      : IntersectionState::Overlap;
        }
        else
        {
            out.state = IntersectionState::Point;
        }

        const float t_witness = t_near > 0.0f ? t_near : (t_far < 0.0f ? t_far : 0.0f);
        out.point_a = linear_a.origin + linear_a.direction * t_witness;
        out.point_b = linear_b.origin + linear_b.direction * (s_offset + t_witness * s_slope);
        return true;
    }

    /**
     *  @brief 两条 2D 线性图元的三态相交分析
     *  @param linear_a 第一个线性图元的规范参数
     *  @param linear_b 第二个线性图元的规范参数
     *  @param out `Point` / `Overlap` / `Coincident` 时写全部字段；`None` 时只保证 `state == None`
     *             （最近点对由调用方按 `ProximityCalc` 补）
     *  @note 与布尔入口共用 `intersect_linear_pair_info` 的平行判据与 `intersect_linear_solve_2d` 的
     *        求解口径（唯一交点只解一次，不重复计算平行判据与行列式）；平行分支先按
     *        `tol = geometry_tolerance(scale)` 判共线，再求公共参数区间
     */
    constexpr void intersect_linear_pair_2d(const intersect_linear_2d& linear_a,
                                            const intersect_linear_2d& linear_b,
                                            LinearPairIntersection& out) noexcept
    {
        const intersect_linear_pair_info_2d info = intersect_linear_pair_info(linear_a, linear_b);
        if (!info.is_parallel)
        {
            float t = 0.0f;
            float s = 0.0f;
            intersect_linear_solve_2d(linear_a, linear_b, info, t, s);
            if (!::ID::Math::Detail::geo_clamp_parameter(t, linear_a.t_min, linear_a.t_max)
                || !::ID::Math::Detail::geo_clamp_parameter(s, linear_b.t_min, linear_b.t_max))
            {
                return;
            }
            out.state = IntersectionState::Point;
            out.t_near = t;
            out.t_far = t;
            out.s_near = s;
            out.s_far = s;
            out.distance_squared = 0.0f;
            out.point_a = linear_a.origin + linear_a.direction * t;
            out.point_b = linear_b.origin + linear_b.direction * s;
            return;
        }

        // 平行：第二条原点到底一条所在直线的垂直距离不超过容差才算共线
        const float cross_offset = linear_a.direction[0] * info.offset[1] - linear_a.direction[1] * info.offset[0];
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(
            linear_a.origin, linear_b.origin, linear_a.direction, linear_b.direction));
        if (!(cross_offset * cross_offset <= tolerance * tolerance * info.length_sq_a))
        {
            return;
        }

        const float direction_dot = linear_a.direction.dot(linear_b.direction);
        const float t_slope = direction_dot / info.length_sq_a;
        const float t_offset = linear_a.direction.dot(info.offset) / info.length_sq_a;
        const float s_slope = direction_dot / info.length_sq_b;
        const float s_offset = -linear_b.direction.dot(info.offset) / info.length_sq_b;
        if (!intersect_collinear_interval_2d(linear_a, linear_b, t_offset, t_slope, s_offset, s_slope, out))
        {
            return;
        }
    }

    // 退化 / 非有限输入的富结果失败值：state == None 且其余字段全为 NaN
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_invalid_pair_2d() noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        LinearPairIntersection result{};
        result.state = IntersectionState::None;
        result.t_near = nan_value;
        result.t_far = nan_value;
        result.s_near = nan_value;
        result.s_far = nan_value;
        result.distance_squared = nan_value;
        result.point_a = Position{ nan_value, nan_value };
        result.point_b = Position{ nan_value, nan_value };
        return result;
    }

    // None 状态：复用 ProximityCalc 的线性对最近点补参数、见证与距离平方
    template <typename PrimitiveA, typename PrimitiveB>
    ID_FORCEINLINE constexpr void intersect_fill_nearest_pair_2d(const PrimitiveA& primitive_a,
                                                                 const PrimitiveB& primitive_b,
                                                                 LinearPairIntersection& out) noexcept
    {
        const ProximityResult proximity = closest_points(primitive_a, primitive_b);
        out.t_near = proximity.parameter_a;
        out.t_far = proximity.parameter_a;
        out.s_near = proximity.parameter_b;
        out.s_far = proximity.parameter_b;
        out.distance_squared = proximity.distance_squared;
        out.point_a = proximity.point_a;
        out.point_b = proximity.point_b;
    }
} // namespace ID::Math::Geometry2D::Detail

namespace ID::Math::Geometry2D
{
    // ---------------------------------------------------------------- 2D 线性 × 线性
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        if (is_degenerate(line_a) || is_degenerate(line_b))
        {
            return false;
        }
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract(line_b),
            t, s);
    }

    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line_a) || is_degenerate(line_b))
        {
            return false;
        }
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_a =
            ::ID::Math::Geometry2D::Detail::intersect_extract(line_a);
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_b =
            ::ID::Math::Geometry2D::Detail::intersect_extract(line_b);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(linear_a, linear_b, t, s))
        {
            return false;
        }
        out.t = t;
        out.s = s;
        out.point = linear_a.origin + linear_a.direction * t;
        return true;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        if (is_degenerate(line) || is_degenerate(ray))
        {
            return false;
        }
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line),
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray),
            t, s);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Ray& ray, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(ray))
        {
            return false;
        }
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_a =
            ::ID::Math::Geometry2D::Detail::intersect_extract(line);
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_b =
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(linear_a, linear_b, t, s))
        {
            return false;
        }
        out.t = t;
        out.s = s;
        out.point = linear_a.origin + linear_a.direction * t;
        return true;
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(line) || is_degenerate(segment))
        {
            return false;
        }
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line),
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment),
            t, s);
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Segment<DataStructure>& segment, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(segment))
        {
            return false;
        }
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_a =
            ::ID::Math::Geometry2D::Detail::intersect_extract(line);
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_b =
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(linear_a, linear_b, t, s))
        {
            return false;
        }
        out.t = t;
        out.s = s;
        out.point = linear_a.origin + linear_a.direction * t;
        return true;
    }

    ID_FORCEINLINE constexpr bool intersects(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        if (is_degenerate(ray_a) || is_degenerate(ray_b))
        {
            return false;
        }
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray_b),
            t, s);
    }

    ID_FORCEINLINE constexpr bool intersect(const Ray& ray_a, const Ray& ray_b, LinearIntersection& out) noexcept
    {
        if (is_degenerate(ray_a) || is_degenerate(ray_b))
        {
            return false;
        }
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_a =
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray_a);
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_b =
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray_b);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(linear_a, linear_b, t, s))
        {
            return false;
        }
        out.t = t;
        out.s = s;
        out.point = linear_a.origin + linear_a.direction * t;
        return true;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(segment))
        {
            return false;
        }
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray),
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment),
            t, s);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Segment<DataStructure>& segment, LinearIntersection& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(segment))
        {
            return false;
        }
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_a =
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray);
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_b =
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(linear_a, linear_b, t, s))
        {
            return false;
        }
        out.t = t;
        out.s = s;
        out.point = linear_a.origin + linear_a.direction * t;
        return true;
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        if (is_degenerate(segment_a) || is_degenerate(segment_b))
        {
            return false;
        }
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment_b),
            t, s);
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b, LinearIntersection& out) noexcept
    {
        if (is_degenerate(segment_a) || is_degenerate(segment_b))
        {
            return false;
        }
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_a =
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment_a);
        const ::ID::Math::Geometry2D::Detail::intersect_linear_2d linear_b =
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment_b);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry2D::Detail::intersect_linear_linear_2d(linear_a, linear_b, t, s))
        {
            return false;
        }
        out.t = t;
        out.s = s;
        out.point = linear_a.origin + linear_a.direction * t;
        return true;
    }

    // ---------------------------------------------------------------- 2D 线性 × 圆
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Circle& circle) noexcept
    {
        if (is_degenerate(line) || is_degenerate(circle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_circle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line), circle, nullptr);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Circle& circle, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(circle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_circle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line), circle, &out);
    }

    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Circle& circle) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(circle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_circle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray), circle, nullptr);
    }

    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Circle& circle, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(circle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_circle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray), circle, &out);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Circle& circle) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(circle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_circle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment), circle, nullptr);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Circle& circle, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(circle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_circle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment), circle, &out);
    }

    // ---------------------------------------------------------------- 2D 圆 × 圆
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle_a, const Circle& circle_b) noexcept
    {
        if (is_degenerate(circle_a) || is_degenerate(circle_b))
        {
            return false;
        }
        float distance = 0.0f;
        float distance_squared = 0.0f;
        return ::ID::Math::Geometry2D::Detail::intersect_circle_circle_2d_overlap(
            circle_a, circle_b, distance, distance_squared);
    }

    ID_FORCEINLINE constexpr bool intersect(const Circle& circle_a, const Circle& circle_b, CircleIntersection& out) noexcept
    {
        if (is_degenerate(circle_a) || is_degenerate(circle_b))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_circle_circle_2d(circle_a, circle_b, out);
    }

    // ---------------------------------------------------------------- 2D 圆 × 区域
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(circle) || is_degenerate(box))
        {
            return false;
        }
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(circle.center, circle.radius),
                                ::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max));
        const float radius = circle.radius + geometry_tolerance(scale);
        return ::ID::Math::Geometry2D::Detail::intersect_point_aabb_distance_squared_2d(bounds, circle.center) <= radius * radius;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(circle) || is_degenerate(obb))
        {
            return false;
        }
        const float scale = max(::ID::Math::Detail::geo_calc_scale(circle.center, circle.radius),
                                ::ID::Math::Geometry2D::Detail::intersect_obb_scale(obb));
        const float radius = circle.radius + geometry_tolerance(scale);
        return ::ID::Math::Geometry2D::Detail::intersect_point_obb_distance_squared_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract_obb(obb), circle.center) <= radius * radius;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Circle& circle, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(circle) || is_degenerate(triangle))
        {
            return false;
        }
        Position vertex_a{};
        Position vertex_b{};
        Position vertex_c{};
        ::ID::Math::Detail::geo_extract_triangle(triangle, vertex_a, vertex_b, vertex_c);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(circle.center, circle.radius),
                                ::ID::Math::Detail::geo_calc_scale(vertex_a, vertex_b, vertex_c));
        const float radius = circle.radius + geometry_tolerance(scale);
        return distance_squared(triangle, circle.center) <= radius * radius;
    }

    ID_FORCEINLINE constexpr bool intersects(const Circle& circle, const Polygon& polygon) noexcept
    {
        if (is_degenerate(circle) || is_degenerate(polygon))
        {
            return false;
        }
        const float scale = max(::ID::Math::Detail::geo_calc_scale(circle.center, circle.radius),
                                ::ID::Math::Geometry2D::Detail::intersect_polygon_scale(polygon));
        const float radius = circle.radius + geometry_tolerance(scale);
        return distance_squared(polygon, circle.center) <= radius * radius;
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
            ::ID::Math::Detail::geo_calc_scale(bounds_a.min, bounds_a.max, bounds_b.min, bounds_b.max));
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
        ::ID::Math::Detail::geo_extract_triangle(triangle_a, a0, a1, a2);
        ::ID::Math::Detail::geo_extract_triangle(triangle_b, b0, b1, b2);
        const float tolerance = geometry_tolerance(
            ::ID::Math::Detail::geo_calc_scale(a0, a1, a2, b0, b1, b2));
        return ::ID::Math::Geometry2D::Detail::intersect_triangle_overlap_2d(a0, a1, a2, b0, b1, b2, tolerance);
    }

    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept
    {
        if (is_degenerate(triangle) || is_degenerate(box))
        {
            return false;
        }
        Position a0{};
        Position a1{};
        Position a2{};
        ::ID::Math::Detail::geo_extract_triangle(triangle, a0, a1, a2);
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(a0, a1, a2),
                                ::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max));
        return ::ID::Math::Geometry2D::Detail::intersect_triangle_aabb_overlap_2d(a0, a1, a2, bounds, geometry_tolerance(scale));
    }

    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept
    {
        if (is_degenerate(triangle) || is_degenerate(obb))
        {
            return false;
        }
        Position a0{};
        Position a1{};
        Position a2{};
        ::ID::Math::Detail::geo_extract_triangle(triangle, a0, a1, a2);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(a0, a1, a2),
                                ::ID::Math::Geometry2D::Detail::intersect_obb_scale(obb));
        return ::ID::Math::Geometry2D::Detail::intersect_triangle_obb_overlap_2d(
            a0, a1, a2, ::ID::Math::Geometry2D::Detail::intersect_extract_obb(obb), geometry_tolerance(scale));
    }

    template <AABBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructureA>& box, const OBB<DataStructureB>& obb) noexcept
    {
        if (is_degenerate(box) || is_degenerate(obb))
        {
            return false;
        }
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max),
                                ::ID::Math::Geometry2D::Detail::intersect_obb_scale(obb));
        return ::ID::Math::Geometry2D::Detail::intersect_aabb_obb_overlap_2d(
            bounds, ::ID::Math::Geometry2D::Detail::intersect_extract_obb(obb), geometry_tolerance(scale));
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructure>& box, const Polygon& polygon) noexcept
    {
        if (is_degenerate(box) || is_degenerate(polygon))
        {
            return false;
        }
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max),
                                ::ID::Math::Geometry2D::Detail::intersect_polygon_scale(polygon));
        const Position center = bounds.min + (bounds.max - bounds.min) * 0.5f;
        const Vec2 half_extent{ (bounds.max.x() - bounds.min.x()) * 0.5f, (bounds.max.y() - bounds.min.y()) * 0.5f };
        return ::ID::Math::Geometry2D::Detail::intersect_box_polygon_overlap_2d(
            center, Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, half_extent, polygon, geometry_tolerance(scale));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const OBB<DataStructure>& obb, const Polygon& polygon) noexcept
    {
        if (is_degenerate(obb) || is_degenerate(polygon))
        {
            return false;
        }
        const ::ID::Math::Geometry2D::Detail::intersect_obb_2d axes =
            ::ID::Math::Geometry2D::Detail::intersect_extract_obb(obb);
        const float scale = max(::ID::Math::Geometry2D::Detail::intersect_obb_scale(obb),
                                ::ID::Math::Geometry2D::Detail::intersect_polygon_scale(polygon));
        return ::ID::Math::Geometry2D::Detail::intersect_box_polygon_overlap_2d(
            axes.center, axes.axis_x, axes.axis_y, axes.half_extent, polygon, geometry_tolerance(scale));
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<DataStructure>& triangle, const Polygon& polygon) noexcept
    {
        if (is_degenerate(triangle) || is_degenerate(polygon))
        {
            return false;
        }
        Position a0{};
        Position a1{};
        Position a2{};
        ::ID::Math::Detail::geo_extract_triangle(triangle, a0, a1, a2);
        return ::ID::Math::Geometry2D::Detail::intersect_triangle_polygon_overlap_2d(triangle, a0, a1, a2, polygon);
    }

    ID_FORCEINLINE constexpr bool intersects(const Polygon& polygon_a, const Polygon& polygon_b) noexcept
    {
        if (is_degenerate(polygon_a) || is_degenerate(polygon_b))
        {
            return false;
        }
        const float scale = max(::ID::Math::Geometry2D::Detail::intersect_polygon_scale(polygon_a),
                                ::ID::Math::Geometry2D::Detail::intersect_polygon_scale(polygon_b));
        return ::ID::Math::Geometry2D::Detail::intersect_polygon_polygon_overlap_2d(polygon_a, polygon_b, geometry_tolerance(scale));
    }

    // ---------------------------------------------------------------- 2D 线性 × 多边形
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Polygon& polygon) noexcept
    {
        if (is_degenerate(line) || is_degenerate(polygon))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_polygon_2d_overlap(
            line, ::ID::Math::Geometry2D::Detail::intersect_extract(line), polygon);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Polygon& polygon, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(polygon))
        {
            return false;
        }
        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!::ID::Math::Geometry2D::Detail::intersect_linear_polygon_2d_interval(
                line, ::ID::Math::Geometry2D::Detail::intersect_extract(line), polygon, t_near, t_far))
        {
            return false;
        }
        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Polygon& polygon) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(polygon))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_polygon_2d_overlap(
            ray, ::ID::Math::Geometry2D::Detail::intersect_extract(ray), polygon);
    }

    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Polygon& polygon, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(polygon))
        {
            return false;
        }
        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!::ID::Math::Geometry2D::Detail::intersect_linear_polygon_2d_interval(
                ray, ::ID::Math::Geometry2D::Detail::intersect_extract(ray), polygon, t_near, t_far))
        {
            return false;
        }
        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Polygon& polygon) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(polygon))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_polygon_2d_overlap(
            segment, ::ID::Math::Geometry2D::Detail::intersect_extract(segment), polygon);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Polygon& polygon, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(polygon))
        {
            return false;
        }
        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!::ID::Math::Geometry2D::Detail::intersect_linear_polygon_2d_interval(
                segment, ::ID::Math::Geometry2D::Detail::intersect_extract(segment), polygon, t_near, t_far))
        {
            return false;
        }
        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    // ---------------------------------------------------------------- 2D 线性两两（富结果）
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        if (is_degenerate(line_a) || is_degenerate(line_b))
        {
            return ::ID::Math::Geometry2D::Detail::intersect_invalid_pair_2d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry2D::Detail::intersect_linear_pair_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract(line_b),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry2D::Detail::intersect_fill_nearest_pair_2d(line_a, line_b, result);
        }
        return result;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        if (is_degenerate(line) || is_degenerate(ray))
        {
            return ::ID::Math::Geometry2D::Detail::intersect_invalid_pair_2d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry2D::Detail::intersect_linear_pair_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line),
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry2D::Detail::intersect_fill_nearest_pair_2d(line, ray, result);
        }
        return result;
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(line) || is_degenerate(segment))
        {
            return ::ID::Math::Geometry2D::Detail::intersect_invalid_pair_2d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry2D::Detail::intersect_linear_pair_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line),
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry2D::Detail::intersect_fill_nearest_pair_2d(line, segment, result);
        }
        return result;
    }

    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        if (is_degenerate(ray_a) || is_degenerate(ray_b))
        {
            return ::ID::Math::Geometry2D::Detail::intersect_invalid_pair_2d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry2D::Detail::intersect_linear_pair_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray_b),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry2D::Detail::intersect_fill_nearest_pair_2d(ray_a, ray_b, result);
        }
        return result;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(segment))
        {
            return ::ID::Math::Geometry2D::Detail::intersect_invalid_pair_2d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry2D::Detail::intersect_linear_pair_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray),
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry2D::Detail::intersect_fill_nearest_pair_2d(ray, segment, result);
        }
        return result;
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        if (is_degenerate(segment_a) || is_degenerate(segment_b))
        {
            return ::ID::Math::Geometry2D::Detail::intersect_invalid_pair_2d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry2D::Detail::intersect_linear_pair_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment_a),
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment_b),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry2D::Detail::intersect_fill_nearest_pair_2d(segment_a, segment_b, result);
        }
        return result;
    }

    // ---------------------------------------------------------------- 2D 线性 × 三角形
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(line) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_triangle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line), triangle, nullptr);
    }

    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Triangle<DataStructure>& triangle, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_triangle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line), triangle, &out);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_triangle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray), triangle, nullptr);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Triangle<DataStructure>& triangle, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_triangle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray), triangle, &out);
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_triangle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment), triangle, nullptr);
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_triangle_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment), triangle, &out);
    }

    // ---------------------------------------------------------------- 2D 线性 × AABB
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(line) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_aabb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line), box, nullptr);
    }

    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const AABB<DataStructure>& box, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_aabb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line), box, &out);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_aabb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray), box, nullptr);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const AABB<DataStructure>& box, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_aabb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray), box, &out);
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_aabb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment), box, nullptr);
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_aabb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment), box, &out);
    }

    // ---------------------------------------------------------------- 2D 线性 × OBB
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(line) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_obb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line), obb, nullptr);
    }

    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const OBB<DataStructure>& obb, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_obb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(line), obb, &out);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_obb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray), obb, nullptr);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const OBB<DataStructure>& obb, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_obb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(ray), obb, &out);
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_obb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment), obb, nullptr);
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry2D::Detail::intersect_linear_obb_2d(
            ::ID::Math::Geometry2D::Detail::intersect_extract(segment), obb, &out);
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D::Detail
{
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

    // Position → 底层 Vec3 视图（点积用：Position 不提供成员 dot，转发到的向量基类也没有成员继承）
    ID_FORCEINLINE constexpr const Vec3& intersect_as_vector(const Position& point) noexcept
    {
        return static_cast<const Vec3&>(point);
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
            return ::ID::Math::Detail::geo_calc_scale(plane.normal, plane.point);
        }
        else
        {
            return ::ID::Math::Detail::geo_calc_scale(plane.normal, plane.offset);
        }
    }

    /**
     *  @brief 3D 线性图元 × 平面的交点参数（共享判据，不重建见证点）
     *  @param linear 线性图元（调用方已排除退化与非有限输入）
     *  @param plane 平面
     *  @param out_t 成功时写回沿线性图元的参数（已按定义域夹取）
     *  @return 不平行且参数在定义域内（容差内夹取）时为 `true`
     *  @note `intersects` 只调本辅助；交点见证 `origin + direction * t` 只在 `intersect(..., LinearIntersection&)` 重建
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_plane_3d_parameter(const intersect_linear_3d& linear,
                                                                      const Plane<DataStructure>& plane,
                                                                      float& out_t) noexcept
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
        if (!::ID::Math::Detail::geo_clamp_parameter(t, linear.t_min, linear.t_max))
        {
            return false;
        }

        out_t = t;
        return true;
    }

    // 线性 × 平面富结果：判据取共享参数辅助，见证点在此处重建
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_plane_3d(const intersect_linear_3d& linear,
                                                            const Plane<DataStructure>& plane,
                                                            LinearIntersection& out) noexcept
    {
        float t = 0.0f;
        if (!intersect_linear_plane_3d_parameter(linear, plane, t))
        {
            return false;
        }

        out.t = t;
        out.point = linear.origin + linear.direction * t;
        return true;
    }

    // 线性 × 三角形：Möller–Trumbore，双面、不剔除背面（只写 `t` / `u` / `v`，见证点由公开入口按需重建；
    // out 为空时只判交、不写结果，判据与写入同一份实现）。三角形退化判定已经合并进本函数：
    // 三顶点表示下退化判据与求交共用同一份边向量与边长（两处本来是同一式 `vertex_b - vertex_a`），
    // 不再重复算边、边叉积与 2 次开方；点 + 两边表示的退化判据按原始边字段、求交侧按提取出的顶点做差，
    // 两处舍入不同，保留各自原先的算法
#if ID_MATH_SIMD_SSE2
    // 一次 4 通道 `sqrtps` 的四个结果（按值返回的小 POD；Detail 内部类型，不进公开面）
    struct intersect_sqrt4_result
    {
        float value0 = 0.0f;
        float value1 = 0.0f;
        float value2 = 0.0f;
        float value3 = 0.0f;
    };

    // 4 个非负模平方一次 4 通道 `sqrtps` 算出：逐通道 IEEE 正确舍入，与逐个 `sqrtss`
    // 逐位一致；把 4 次开方合并成一条 `sqrtps`（4 次 `sqrtss` 串行占满除法器）。
    // 结果按值返回：4 个 float 落在 16 字节的返回寄存器里，热路径没有额外复制或内存往返。
    ID_FORCEINLINE intersect_sqrt4_result intersect_sqrt4_f32(float value0, float value1, float value2, float value3) noexcept
    {
        const __m128 packed = _mm_sqrt_ps(_mm_set_ps(value3, value2, value1, value0));
        return intersect_sqrt4_result{
            _mm_cvtss_f32(packed),
            _mm_cvtss_f32(_mm_shuffle_ps(packed, packed, _MM_SHUFFLE(1, 1, 1, 1))),
            _mm_cvtss_f32(_mm_shuffle_ps(packed, packed, _MM_SHUFFLE(2, 2, 2, 2))),
            _mm_cvtss_f32(_mm_shuffle_ps(packed, packed, _MM_SHUFFLE(3, 3, 3, 3))),
        };
    }
#endif

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_triangle_3d(const intersect_linear_3d& linear,
                                                              const Triangle<DataStructure>& triangle,
                                                              LinearTriangleIntersection* out) noexcept
    {
        const Position vertex_a = triangle.vertex_a;
        Vec3 edge_ab{};
        Vec3 edge_ac{};
        float cross_length_sq = 1.0f;
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            if (!::ID::Math::Detail::geo_all_finite(triangle.vertex_a, triangle.vertex_b, triangle.vertex_c))
            {
                return false;
            }
            edge_ab = triangle.vertex_b - triangle.vertex_a;
            edge_ac = triangle.vertex_c - triangle.vertex_a;
            cross_length_sq = edge_ab.cross(edge_ac).length_squared();
        }
        else
        {
            if (::ID::Math::Geometry3D::is_degenerate(triangle))
            {
                return false;
            }
            Position extracted_a{};
            Position extracted_b{};
            Position extracted_c{};
            ::ID::Math::Detail::geo_extract_triangle(triangle, extracted_a, extracted_b, extracted_c);
            edge_ab = extracted_b - extracted_a;
            edge_ac = extracted_c - extracted_a;
        }

        // 两条边长、边叉积模（三顶点表示）与方向模长：同一份 4 通道开方
        float ab_length = 0.0f;
        float ac_length = 0.0f;
        float cross_length = 0.0f;
        float direction_length = 0.0f;
#if ID_MATH_SIMD_SSE2
        if (!std::is_constant_evaluated())
        {
            const intersect_sqrt4_result roots = intersect_sqrt4_f32(edge_ab.length_squared(), edge_ac.length_squared(),
                                                                     cross_length_sq, linear.direction.length_squared());
            ab_length = roots.value0;
            ac_length = roots.value1;
            cross_length = roots.value2;
            direction_length = roots.value3;
        }
        else
#endif
        {
            ab_length = ::ID::Math::Detail::geo_sqrt_f32(edge_ab.length_squared());
            ac_length = ::ID::Math::Detail::geo_sqrt_f32(edge_ac.length_squared());
            cross_length = ::ID::Math::Detail::geo_sqrt_f32(cross_length_sq);
            direction_length = ::ID::Math::Detail::geo_sqrt_f32(linear.direction.length_squared());
        }
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            // 尺度无关相对判据：|cross| <= eps * |ab| * |ac|；NaN 分量使比较为 false，按退化处理
            if (!(cross_length > kGeometryRelativeEpsilon * ab_length * ac_length))
            {
                return false;
            }
        }

        const Vec3 pvec = linear.direction.cross(edge_ac);
        const float determinant = edge_ab.dot(pvec);
        const float parallel_limit = kGeometryRelativeEpsilon
                                   * ab_length
                                   * ac_length
                                   * direction_length;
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
        if (!::ID::Math::Detail::geo_clamp_parameter(t, linear.t_min, linear.t_max))
        {
            return false;
        }

        if (out != nullptr)
        {
            out->t = t;
            out->u = u;
            out->v = v;
        }
        return true;
    }

    /**
     *  @brief slab 核的单轴更新：平行轴退化为边界包含判定，非平行轴求交并更新参数区间
     *  @param t_near 区间下端（原地更新）
     *  @param t_far 区间上端（原地更新）
     *  @param parallel_limit 平行阈值（`kGeometryRelativeEpsilon * |direction|`）
     *  @param origin / direction 该轴上的原点与方向分量
     *  @param minimum / maximum 该轴上已含容差扩张的边界
     *  @return 该轴与盒有交（含平行轴落在边界内）且区间仍非空时为 `true`；容差外分离返回 `false`
     *  @note 与 `intersect_slab_3d` 的循环体逐式相同（同一平行判据、两次除法、交换上下界、更新区间）。
     *        独立成 `ID_FORCEINLINE` 自由函数而不是局部 lambda：MSVC 32 位目标会把捕获 lambda 的
     *        `operator()` 单独出 COMDAT 并让三轴各调一次，等于每次求交多三次函数调用
     */
    ID_FORCEINLINE constexpr bool intersect_slab_axis_update(float& t_near, float& t_far, float parallel_limit,
                                                             float origin, float direction,
                                                             float minimum, float maximum) noexcept
    {
        if (::ID::Math::Detail::geo_abs_magnitude(direction) <= parallel_limit)
        {
            return !(origin < minimum || origin > maximum);
        }
        float t1 = (minimum - origin) / direction;
        float t2 = (maximum - origin) / direction;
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
        return !(t_near > t_far);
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
     *  @note 该轴方向分量 `|d_i| <= kGeometryRelativeEpsilon * |d|` 视为平行，此时用边界包含判定。
     *        入口先判全部输入有限：NaN 与 ±Inf 一律返回 `false`（不进入“比较不成立即不更新”的
     *        失败开放路径）；出口再确认两个端点有限（有界盒的裁剪结果必须是有限参数）
     */
    ID_FORCEINLINE constexpr bool intersect_slab_3d(const Vec3& origin,
                                                    const Vec3& direction,
                                                    const Vec3& minimum,
                                                    const Vec3& maximum,
                                                    float& t_near,
                                                    float& t_far) noexcept
    {
        if (!::ID::Math::Detail::geo_all_finite(origin, direction, minimum, maximum))
        {
            return false;
        }
        const float infinity = std::numeric_limits<float>::infinity();
        t_near = -infinity;
        t_far = infinity;

        const float direction_length = sqrt(direction.length_squared());
        // 平行阈值与轴无关，循环外算一次（同一乘积，逐轴重算与提外逐位一致）
        const float parallel_limit = kGeometryRelativeEpsilon * direction_length;
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            if (abs(direction[axis]) <= parallel_limit)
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
        return ::ID::Math::Detail::geo_all_finite(t_near, t_far);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_aabb_3d(const intersect_linear_3d& linear,
                                                           const AABB<DataStructure>& box,
                                                           LinearInterval* out) noexcept
    {
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        // 调用方（公开的 `intersects` / `intersect` 包装）已用 `is_degenerate` 排除退化与非有限输入：
        // scale 走定点展开归约（有限输入下与 `geo_calc_scale` 同值），容差走 `geo_finite_tolerance` 的
        // 同值快路径；扩边后仍检查一次有限性，与 `intersect_slab_3d` 入口的判据相同（极端量级下
        // `min - tolerance` 可溢出为 ±Inf）；开方走 `geo_sqrt_f32`（MSVC x86 上 std::sqrt(float) 是库调用）
        const float tolerance = ::ID::Math::Detail::geo_finite_tolerance(
            ::ID::Math::Detail::geo_calc_scale_finite(bounds.min, bounds.max, linear.origin));
        const float minimum_x = bounds.min.x() - tolerance;
        const float minimum_y = bounds.min.y() - tolerance;
        const float minimum_z = bounds.min.z() - tolerance;
        const float maximum_x = bounds.max.x() + tolerance;
        const float maximum_y = bounds.max.y() + tolerance;
        const float maximum_z = bounds.max.z() + tolerance;
        if (!::ID::Math::Detail::geo_all_finite(linear.origin, linear.direction)
            || !::ID::Math::Detail::geo_all_finite(minimum_x, minimum_y, minimum_z, maximum_x, maximum_y, maximum_z))
        {
            return false;
        }

        const float infinity = std::numeric_limits<float>::infinity();
        float t_near = -infinity;
        float t_far = infinity;
        // 平行阈值与轴无关，循环外算一次（同一乘积，逐轴重算与提外逐位一致）
        const float parallel_limit = kGeometryRelativeEpsilon
                                   * ::ID::Math::Detail::geo_sqrt_f32(linear.direction.length_squared());

        // 三轴展开的 slab 核：与 `intersect_slab_3d` 的循环体同式——平行判据
        // `|d_i| <= kGeometryRelativeEpsilon * |d|` 保持原式（不做平方近似），非平行轴两次除法、
        // 交换上下界、更新区间并早退。展开省掉循环控制与逐轴下标寻址
        if (!intersect_slab_axis_update(t_near, t_far, parallel_limit, linear.origin[0], linear.direction[0],
                                        minimum_x, maximum_x)
            || !intersect_slab_axis_update(t_near, t_far, parallel_limit, linear.origin[1], linear.direction[1],
                                           minimum_y, maximum_y)
            || !intersect_slab_axis_update(t_near, t_far, parallel_limit, linear.origin[2], linear.direction[2],
                                           minimum_z, maximum_z))
        {
            return false;
        }
        if (!::ID::Math::Detail::geo_all_finite(t_near, t_far))
        {
            return false;
        }
        if (!::ID::Math::Detail::geo_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }

        if (out != nullptr)
        {
            out->t_near = t_near;
            out->t_far = t_far;
        }
        return true;
    }

    /**
     *  @brief 3D `Ray` × `AABB` 的标量直线路径（`ID_MATH_NO_SIMD`、常量求值与 SIMD 不可用时的回落）
     *  @param ray 射线
     *  @param box 轴对齐盒（两种表示）
     *  @param out 非空时成功写回参数区间
     *  @return 与 `is_degenerate(ray) || is_degenerate(box)` + `intersect_linear_aabb_3d(intersect_extract(ray), box, out)`
     *          逐判据相同的结果
     *  @note 与 SSE2 路径同一套判据，只是用标量写法（可在常量表达式里求值）：
     *        - 有限性用 `v - v` 探测（有限分量恒为 `+0`，NaN / ±Inf 得 NaN，相加后判零）并合并成一次判定，
     *          不再经 `geo_all_finite` 的逐分量折叠；盒的有序性 `min <= max` 同时拦下 NaN 分量
     *        - 方向模平方按 `((0 + x²) + y²) + z²` 左结合（与 `length_squared()` 逐位同值）
     *        - `scale` 取 `min` / `max` / `origin` 九个分量绝对值的最大者（`geo_max_finite` 折叠），
     *          容差走 `geo_finite_tolerance`；扩边后再用同一探测判一次有限性
     *        - 平行判据保持 `|d_i| <= kGeometryRelativeEpsilon * sqrt(|d|²)`，平行轴只做边界包含判定，
     *          非平行轴两次除法 `(min_i - o_i) / d_i`、`(max_i - o_i) / d_i`、交换上下界并更新区间，
     *          三轴按 0→1→2 的顺序早退
     *        - 区间端点有限性与射线定义域 `[0, +inf)` 的夹取保持原 `geo_clip_interval` 的逐条判据
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_ray_aabb_scalar(const Ray& ray,
                                                            const AABB<DataStructure>& box,
                                                            LinearInterval* out) noexcept
    {
        using ::ID::Math::Detail::geo_abs_magnitude;
        using ::ID::Math::Detail::geo_finite_tolerance;
        using ::ID::Math::Detail::geo_max_finite;
        float minimum_x = 0.0f;
        float minimum_y = 0.0f;
        float minimum_z = 0.0f;
        float maximum_x = 0.0f;
        float maximum_y = 0.0f;
        float maximum_z = 0.0f;
        if constexpr (DataStructure == AABBDataStructure::MinMax)
        {
            minimum_x = box.min[0];
            minimum_y = box.min[1];
            minimum_z = box.min[2];
            maximum_x = box.max[0];
            maximum_y = box.max[1];
            maximum_z = box.max[2];
        }
        else
        {
            minimum_x = box.center[0] - box.half_extent[0];
            minimum_y = box.center[1] - box.half_extent[1];
            minimum_z = box.center[2] - box.half_extent[2];
            maximum_x = box.center[0] + box.half_extent[0];
            maximum_y = box.center[1] + box.half_extent[1];
            maximum_z = box.center[2] + box.half_extent[2];
        }
        const float origin_x = ray.origin[0];
        const float origin_y = ray.origin[1];
        const float origin_z = ray.origin[2];
        const float direction_x = ray.direction[0];
        const float direction_y = ray.direction[1];
        const float direction_z = ray.direction[2];

        // 盒的有序性与 12 个分量的有限性（`v - v` 探测）合并成一次判定
        const float probe = ((minimum_x - minimum_x) + (minimum_y - minimum_y)) + (minimum_z - minimum_z)
                          + ((maximum_x - maximum_x) + (maximum_y - maximum_y)) + (maximum_z - maximum_z)
                          + ((origin_x - origin_x) + (origin_y - origin_y)) + (origin_z - origin_z)
                          + ((direction_x - direction_x) + (direction_y - direction_y)) + (direction_z - direction_z);
        const bool ordered = static_cast<bool>(
            (::ID::Math::Detail::less_equal(minimum_x, maximum_x) & ::ID::Math::Detail::less_equal(minimum_y, maximum_y))
            & ::ID::Math::Detail::less_equal(minimum_z, maximum_z));
        if (!static_cast<bool>(ordered & (probe == 0.0f)))
        {
            return false;
        }

        const float direction_length_sq = ((0.0f + direction_x * direction_x) + direction_y * direction_y)
                                        + direction_z * direction_z;
        if (!(direction_length_sq > kGeometryZeroToleranceSquared))
        {
            return false;
        }

        // scale = max(|min|, |max|, |origin|)；容差走非负有限 scale 的同值快路径
        const float scale_x = geo_max_finite(geo_max_finite(geo_abs_magnitude(minimum_x), geo_abs_magnitude(maximum_x)),
                                             geo_abs_magnitude(origin_x));
        const float scale_y = geo_max_finite(geo_max_finite(geo_abs_magnitude(minimum_y), geo_abs_magnitude(maximum_y)),
                                             geo_abs_magnitude(origin_y));
        const float scale_z = geo_max_finite(geo_max_finite(geo_abs_magnitude(minimum_z), geo_abs_magnitude(maximum_z)),
                                             geo_abs_magnitude(origin_z));
        const float tolerance = geo_finite_tolerance(geo_max_finite(geo_max_finite(scale_x, scale_y), scale_z));
        minimum_x -= tolerance;
        minimum_y -= tolerance;
        minimum_z -= tolerance;
        maximum_x += tolerance;
        maximum_y += tolerance;
        maximum_z += tolerance;
        // 扩边后仍判一次有限性（极端量级下 `min - tolerance` 可溢出为 ±Inf）
        const float expanded_probe = ((minimum_x - minimum_x) + (minimum_y - minimum_y)) + (minimum_z - minimum_z)
                                   + ((maximum_x - maximum_x) + (maximum_y - maximum_y)) + (maximum_z - maximum_z);
        if (!(expanded_probe == 0.0f))
        {
            return false;
        }

        const float parallel_limit = kGeometryRelativeEpsilon * ::ID::Math::Detail::geo_sqrt_f32(direction_length_sq);
        const float infinity = std::numeric_limits<float>::infinity();
        float t_near = -infinity;
        float t_far = infinity;
        // 三轴展开的 slab 核：与 `intersect_slab_3d` 的循环体同式（同一平行判据、两次除法、交换上下界、
        // 更新区间并早退）。复用 `intersect_slab_axis_update` 自由函数而不是捕获 lambda：
        // MSVC 32 位目标会把捕获 lambda 的 `operator()` 单独出 COMDAT 并让三轴各调一次
        if (!intersect_slab_axis_update(t_near, t_far, parallel_limit, origin_x, direction_x, minimum_x, maximum_x)
            || !intersect_slab_axis_update(t_near, t_far, parallel_limit, origin_y, direction_y, minimum_y, maximum_y)
            || !intersect_slab_axis_update(t_near, t_far, parallel_limit, origin_z, direction_z, minimum_z, maximum_z))
        {
            return false;
        }
        if (!::ID::Math::Detail::geo_all_finite(t_near, t_far))
        {
            return false;
        }
        // 射线定义域 `[0, +inf)` 的夹取（`geo_clip_interval(t_near, t_far, 0, +inf)` 的展开）
        if (t_far < -kGeometryZeroTolerance)
        {
            return false;
        }
        if (t_near < 0.0f)
        {
            t_near = 0.0f;
        }
        if (t_near > t_far)
        {
            // 两端已确认有限且夹取前有序，倒置只可能来自 `t_far ∈ [-eps, 0)`：区间并到 `t = 0`
            t_near = 0.0f;
            t_far = 0.0f;
        }

        if (out != nullptr)
        {
            out->t_near = t_near;
            out->t_far = t_far;
        }
        return true;
    }

#if ID_MATH_SIMD_SSE2
    /**
     *  @brief 3D `Ray` × `AABB` 的 SSE2 专用直线路径（`intersects(ray, box)` / `intersect(ray, box, out)` 的运行期快路径）
     *  @param ray 射线
     *  @param box 轴对齐盒（两种表示）
     *  @param out 非空时成功写回参数区间
     *  @return 与 `is_degenerate(ray) || is_degenerate(box)` + `intersect_linear_aabb_3d(intersect_extract(ray), box, out)`
     *          逐判据相同的结果
     *  @note 与通用路径逐式同值，只是把分散在 `geo_all_finite` 折叠、`geo_calc_scale_finite`、
     *        `geo_finite_tolerance` 与三轴 slab 展开里的判定合成一次装载与一次掩码：
     *        - 盒：有序性 `min <= max`（同时拦下盒中 NaN）与有限性（`|v| <= FLT_MAX`，±Inf 由合并最大者拦下）；
     *          半尺寸表示先在寄存器里按 `center - half` / `center + half` 换算成 `MinMax`（与 `bounds_of` 同值）
     *        - 射线：6 个分量有限；方向模平方按 `((0 + x²) + y²) + z²` 左结合（与 `length_squared()` 逐位同值），
     *          不大于 `kGeometryZeroToleranceSquared` 判退化
     *        - `scale` 取 `min` / `max` / `origin` 九个分量绝对值的最大者，容差走 `geo_finite_tolerance`；
     *          扩边后仍检查一次有限性（极端量级下 `min - tolerance` 可溢出为 ±Inf）
     *        - 平行判据保持 `|d_i| <= kGeometryRelativeEpsilon * sqrt(|d|²)`（不改平方近似），平行轴只做
     *          边界包含判定；非平行轴两次除法 `(min_i - o_i) / d_i`、`(max_i - o_i) / d_i`（不用倒数乘），
     *          三轴按通道并行算完后再按 0→1→2 的顺序归约（并列时保留先出现的通道，与逐轴 `if` 同序）
     *        - 区间端点有限性与射线定义域 `[0, +inf)` 的夹取保持原判据：`t_far < -kGeometryZeroTolerance`
     *          判分离、`t_near < 0` 夹到 `0`、夹取后端点倒置只可能来自 `t_far ∈ [-eps, 0)` 的相切情形，
     *          此时区间并到 `t = 0`
     *        第 4 通道恒为 `0`（平行判据恒真、边界判定恒不越界），不参与结果。
     *  @note 浮点环境标志（fenv）差异：两条除法 `(min - o) / d`、`(max - o) / d` 对全部 4 个通道无条件执行，
     *        不做逐轴分支；因此平行轴（含 `d_i == 0`）上会算出 `非零 / 0`（置 MXCSR 的 `FE_DIVBYZERO`）或
     *        `0 / 0`（置 `FE_INVALID`），第 4 通道的 `(0 - 0) / 0` 同样置 `FE_INVALID`，而通用标量路径在
     *        平行轴上先判平行、不做除法。返回值、失败通道与写回值不受影响（平行轴的商在掩码里被丢弃），
     *        消费者可用 `fetestexcept` 观察到的只有这些异常标志。
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE bool intersect_ray_aabb_f32_simd(const Ray& ray,
                                                    const AABB<DataStructure>& box,
                                                    LinearInterval* out) noexcept
    {
        const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        const __m128 limit = _mm_set1_ps(std::numeric_limits<float>::max());
        __m128 minimum{};
        __m128 maximum{};
        if constexpr (DataStructure == AABBDataStructure::MinMax)
        {
            minimum = ::ID::Math::Detail::simd_load3_geometry_f32(box.min.data());
            maximum = ::ID::Math::Detail::simd_load3_geometry_f32(box.max.data());
        }
        else
        {
            const __m128 center = ::ID::Math::Detail::simd_load3_geometry_f32(box.center.data());
            const __m128 half_extent = ::ID::Math::Detail::simd_load3_geometry_f32(box.half_extent.data());
            minimum = _mm_sub_ps(center, half_extent);
            maximum = _mm_add_ps(center, half_extent);
        }
        const __m128 origin = ::ID::Math::Detail::simd_load3_geometry_f32(ray.origin.data());
        const __m128 direction = ::ID::Math::Detail::simd_load3_geometry_f32(ray.direction.data());
        const __m128 abs_min = _mm_and_ps(minimum, abs_mask);
        const __m128 abs_max = _mm_and_ps(maximum, abs_mask);
        const __m128 abs_origin = _mm_and_ps(origin, abs_mask);
        const __m128 abs_direction = _mm_and_ps(direction, abs_mask);

        // 盒：有序性（同时拦下 min / max 的 NaN）与有限性；射线：6 个分量有限
        const __m128 box_ok = _mm_and_ps(_mm_cmple_ps(minimum, maximum),
                                         _mm_cmple_ps(_mm_max_ps(abs_min, abs_max), limit));
        const __m128 ray_ok = _mm_and_ps(_mm_cmple_ps(abs_origin, limit), _mm_cmple_ps(abs_direction, limit));
        if (_mm_movemask_ps(_mm_and_ps(box_ok, ray_ok)) != 0xF)
        {
            return false;
        }

        // 方向模平方：`((0 + x²) + y²) + z²` 左结合，与 `Vec3::length_squared()` 逐位同值
        const __m128 squared_direction = _mm_mul_ps(direction, direction);
        __m128 direction_sum = _mm_add_ss(squared_direction,
                                          _mm_shuffle_ps(squared_direction, squared_direction, _MM_SHUFFLE(1, 1, 1, 1)));
        direction_sum = _mm_add_ss(direction_sum,
                                   _mm_shuffle_ps(squared_direction, squared_direction, _MM_SHUFFLE(2, 2, 2, 2)));
        const float direction_length_sq = _mm_cvtss_f32(direction_sum);
        if (!(direction_length_sq > kGeometryZeroToleranceSquared))
        {
            return false;
        }

        // scale = max(|min|, |max|, |origin|)；容差走非负有限 scale 的同值快路径；扩边后再判有限性
        const __m128 merged_abs = _mm_max_ps(_mm_max_ps(abs_min, abs_max), abs_origin);
        const __m128 scale_lanes = _mm_max_ps(merged_abs, _mm_shuffle_ps(merged_abs, merged_abs, _MM_SHUFFLE(1, 1, 1, 1)));
        const float scale = _mm_cvtss_f32(
            _mm_max_ps(scale_lanes, _mm_shuffle_ps(merged_abs, merged_abs, _MM_SHUFFLE(2, 2, 2, 2))));
        const __m128 tolerance_lanes = _mm_set1_ps(::ID::Math::Detail::geo_finite_tolerance(scale));
        const __m128 expanded_min = _mm_sub_ps(minimum, tolerance_lanes);
        const __m128 expanded_max = _mm_add_ps(maximum, tolerance_lanes);
        if (_mm_movemask_ps(_mm_and_ps(_mm_cmple_ps(_mm_and_ps(expanded_min, abs_mask), limit),
                                       _mm_cmple_ps(_mm_and_ps(expanded_max, abs_mask), limit))) != 0xF)
        {
            return false;
        }

        const float parallel_limit = kGeometryRelativeEpsilon
                                   * ::ID::Math::Detail::geo_sqrt_f32(direction_length_sq);
        const __m128 parallel_mask = _mm_cmple_ps(abs_direction, _mm_set1_ps(parallel_limit));
        // 平行轴：原点必须落在（已扩边的）边界内，否则分离
        const __m128 parallel_outside = _mm_and_ps(parallel_mask,
            _mm_or_ps(_mm_cmplt_ps(origin, expanded_min), _mm_cmpgt_ps(origin, expanded_max)));
        if (_mm_movemask_ps(parallel_outside) != 0)
        {
            return false;
        }

        // 非平行轴：每轴两次除法，交换上下界（与 `t1 > t2 ? swap` 的并列 / NaN 选择一致）
        const __m128 t1 = _mm_div_ps(_mm_sub_ps(expanded_min, origin), direction);
        const __m128 t2 = _mm_div_ps(_mm_sub_ps(expanded_max, origin), direction);
        const __m128 swap_mask = _mm_cmpgt_ps(t1, t2);
        const __m128 low = _mm_or_ps(_mm_and_ps(swap_mask, t2), _mm_andnot_ps(swap_mask, t1));
        const __m128 high = _mm_or_ps(_mm_and_ps(swap_mask, t1), _mm_andnot_ps(swap_mask, t2));
        // 平行轴不更新区间：给下界 −inf、上界 +inf 作归约的单位元
        const __m128 all_ones = _mm_castsi128_ps(_mm_set1_epi32(-1));
        const __m128 active_mask = _mm_andnot_ps(parallel_mask, all_ones);
        const __m128 inf_negative = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int>(0xff800000u)));
        const __m128 inf_positive = _mm_castsi128_ps(_mm_set1_epi32(0x7f800000));
        const __m128 near_lanes = _mm_or_ps(_mm_and_ps(active_mask, low), _mm_andnot_ps(active_mask, inf_negative));
        const __m128 far_lanes = _mm_or_ps(_mm_and_ps(active_mask, high), _mm_andnot_ps(active_mask, inf_positive));

        // 按 0 → 1 → 2 的通道顺序归约（逐轴 `if (t1 > t_near) t_near = t1` 的同序版本）
        const float near_0 = _mm_cvtss_f32(near_lanes);
        const float near_1 = _mm_cvtss_f32(_mm_shuffle_ps(near_lanes, near_lanes, _MM_SHUFFLE(1, 1, 1, 1)));
        const float near_2 = _mm_cvtss_f32(_mm_shuffle_ps(near_lanes, near_lanes, _MM_SHUFFLE(2, 2, 2, 2)));
        const float far_0 = _mm_cvtss_f32(far_lanes);
        const float far_1 = _mm_cvtss_f32(_mm_shuffle_ps(far_lanes, far_lanes, _MM_SHUFFLE(1, 1, 1, 1)));
        const float far_2 = _mm_cvtss_f32(_mm_shuffle_ps(far_lanes, far_lanes, _MM_SHUFFLE(2, 2, 2, 2)));
        const float infinity = std::numeric_limits<float>::infinity();
        float t_near = -infinity;
        float t_far = infinity;
        if (near_0 > t_near)
        {
            t_near = near_0;
        }
        if (far_0 < t_far)
        {
            t_far = far_0;
        }
        if (near_1 > t_near)
        {
            t_near = near_1;
        }
        if (far_1 < t_far)
        {
            t_far = far_1;
        }
        if (near_2 > t_near)
        {
            t_near = near_2;
        }
        if (far_2 < t_far)
        {
            t_far = far_2;
        }
        if (t_near > t_far)
        {
            return false;
        }
        if (!::ID::Math::Detail::geo_all_finite(t_near, t_far))
        {
            return false;
        }
        // 射线定义域 `[0, +inf)` 的夹取（`geo_clip_interval(t_near, t_far, 0, +inf)` 的展开）
        if (t_far < -kGeometryZeroTolerance)
        {
            return false;
        }
        if (t_near < 0.0f)
        {
            t_near = 0.0f;
        }
        if (t_near > t_far)
        {
            // 两端已确认有限且夹取前有序，倒置只可能来自 `t_far ∈ [-eps, 0)`：区间并到 `t = 0`
            t_near = 0.0f;
            t_far = 0.0f;
        }

        if (out != nullptr)
        {
            out->t_near = t_near;
            out->t_far = t_far;
        }
        return true;
    }
#endif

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

    // 3D OBB 的 `scale`：调用方（`intersects(OBB, OBB)` / `intersects(AABB, OBB)` /
    // `intersects(Triangle, OBB)` / `intersect_linear_obb_3d` 的包装）都已先用 `is_degenerate`
    // 排除退化与非有限输入，这里走平衡归约（与 `geo_calc_scale` 在有限输入上同值）
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float intersect_obb_scale(const OBB<DataStructure>& obb) noexcept
    {
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            return ::ID::Math::Detail::geo_calc_scale_finite(obb.center, obb.axis_x, obb.axis_y, obb.axis_z, obb.half_extent);
        }
        else
        {
            return ::ID::Math::Detail::geo_calc_scale_finite(obb.center,
                                                             obb.orientation.x(), obb.orientation.y(), obb.orientation.z(), obb.orientation.w(),
                                                             obb.half_extent);
        }
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_linear_obb_3d(const intersect_linear_3d& linear,
                                                          const OBB<DataStructure>& obb,
                                                          LinearInterval* out) noexcept
    {
        const intersect_obb_3d axes = intersect_extract_obb(obb);
        const float tolerance = geometry_tolerance(max(intersect_obb_scale(obb),
                                                       ::ID::Math::Detail::geo_calc_scale(linear.origin)));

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
        if (!::ID::Math::Detail::geo_clip_interval(t_near, t_far, linear.t_min, linear.t_max))
        {
            return false;
        }

        if (out != nullptr)
        {
            out->t_near = t_near;
            out->t_far = t_far;
        }
        return true;
    }

    // 线性 × 球：二次求根与相切分支统一在 `geo_linear_ball_interval`（相切判定与 Circle×Circle /
    // Sphere×Sphere 同一相对容差口径：球心到线性图元点集的距离不超过 radius + tol，等价于
    // disc >= -4 * a * tol * (2 * radius + tol)，disc == 4 * a * (radius² - 距离²)）
    ID_FORCEINLINE constexpr bool intersect_linear_sphere_3d(const intersect_linear_3d& linear,
                                                             const Sphere& sphere,
                                                             LinearInterval* out) noexcept
    {
        const Vec3 offset = linear.origin - sphere.center;
        const float a = linear.direction.dot(linear.direction);
        const float b = 2.0f * offset.dot(linear.direction);
        const float c = offset.dot(offset) - sphere.radius * sphere.radius;
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(
            linear.origin, linear.direction, sphere.center, sphere.radius));
        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!::ID::Math::Detail::geo_linear_ball_interval(a, b, c, sphere.radius, tolerance,
                                                          linear.t_min, linear.t_max, t_near, t_far))
        {
            return false;
        }

        if (out != nullptr)
        {
            out->t_near = t_near;
            out->t_far = t_far;
        }
        return true;
    }

    // 一组 3D 点在未单位化轴上的投影区间
    template <std::size_t Count>
    ID_FORCEINLINE constexpr void intersect_project_range_3d(const Position (&points)[Count],
                                                             const Vec3& axis,
                                                             float& out_min,
                                                             float& out_max) noexcept
    {
        float minimum = axis.dot(intersect_as_vector(points[0]));
        float maximum = minimum;
        for (std::size_t index = 1; index < Count; ++index)
        {
            const float projection = axis.dot(intersect_as_vector(points[index]));
            if (projection < minimum)
            {
                minimum = projection;
            }
            if (projection > maximum)
            {
                maximum = projection;
            }
        }
        out_min = minimum;
        out_max = maximum;
    }

    // AABB（MinMax）在未单位化轴上的投影区间：中心投影 ± 半尺寸支撑和
    ID_FORCEINLINE constexpr void intersect_project_aabb_3d(const AABB<AABBDataStructure::MinMax>& bounds,
                                                           const Vec3& axis,
                                                           float& out_min,
                                                           float& out_max) noexcept
    {
        const float center_x = (bounds.min.x() + bounds.max.x()) * 0.5f;
        const float center_y = (bounds.min.y() + bounds.max.y()) * 0.5f;
        const float center_z = (bounds.min.z() + bounds.max.z()) * 0.5f;
        const float center = axis[0] * center_x + axis[1] * center_y + axis[2] * center_z;
        const float radius = abs(axis[0]) * (bounds.max.x() - bounds.min.x()) * 0.5f
                           + abs(axis[1]) * (bounds.max.y() - bounds.min.y()) * 0.5f
                           + abs(axis[2]) * (bounds.max.z() - bounds.min.z()) * 0.5f;
        out_min = center - radius;
        out_max = center + radius;
    }

    // OBB 在未单位化轴上的投影区间：中心投影 ± Σ 半尺寸 |轴 · 局部轴|
    ID_FORCEINLINE constexpr void intersect_project_obb_3d(const intersect_obb_3d& obb,
                                                           const Vec3& axis,
                                                           float& out_min,
                                                           float& out_max) noexcept
    {
        const float center = axis.dot(intersect_as_vector(obb.center));
        const float radius = abs(axis.dot(obb.axis_x)) * obb.half_extent[0]
                           + abs(axis.dot(obb.axis_y)) * obb.half_extent[1]
                           + abs(axis.dot(obb.axis_z)) * obb.half_extent[2];
        out_min = center - radius;
        out_max = center + radius;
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

    /**
     *  @brief 3D OBB 15 轴 SAT（预计算相对旋转矩阵与面轴投影）
     *  @param obb_a 第一个有向包围盒
     *  @param obb_b 第二个有向包围盒
     *  @param tolerance 世界距离单位下的容差
     *  @return 15 根轴上都未在容差外分离时为 `true`
     *  @note 与“逐轴取叉积、归一化后再比较”的写法逐项等价，但把重复工作提到轴循环外：
     *        - 相对旋转 `R[i][j] = dot(a_i, b_j)` 只算 9 次点积（面轴上的投影半径直接由 `|R|` 组合，
     *          不再对每根轴重算 6 次点积），中心偏移在 A 局部坐标下只算 3 次点积 `t[k]`；
     *        - 9 根叉积轴 `u = a_i × b_j` 不再构造叉积：中心投影为 `|R[p][j] * t[q] - R[q][j] * t[p]|`
     *          （`(i, p, q)` 为 `(0, 1, 2)` 的循环排列），两侧投影半径为
     *          `a_p * |R[q][j]| + a_q * |R[p][j]|` 与 `b_{j+1} * |R[i][j+2]| + b_{j+2} * |R[i][j+1]|`；
     *        - 叉积轴的模平方用恒等式 `|a_i × b_j|² = |a_i|² |b_j|² - R[i][j]²` 计算（与逐轴叉积的
     *          `length_squared()` 数值等价），退化轴按 `|u|² <= kGeometryZeroToleranceSquared` 跳过；
     *        - 上面两条投影公式用到“两 OBB 的局部轴都是正交单位基”这一既有合法输入前提（与
     *          `OBBCalcImpl` 及 `intersects(OBB, OBB)` 文档里的前提相同）；分离判定交给
     *          `geo_sat_axis_separated`，只在出现正间隙时才开方
     */
    constexpr bool intersect_obb_overlap_3d(const intersect_obb_3d& obb_a,
                                            const intersect_obb_3d& obb_b,
                                            float tolerance) noexcept
    {
        const Vec3 offset = obb_b.center - obb_a.center;
        const Vec3 axes_a[3]{ obb_a.axis_x, obb_a.axis_y, obb_a.axis_z };
        const Vec3 axes_b[3]{ obb_b.axis_x, obb_b.axis_y, obb_b.axis_z };
        const float t[3]{ offset.dot(axes_a[0]), offset.dot(axes_a[1]), offset.dot(axes_a[2]) };
        const float a[3]{ obb_a.half_extent[0], obb_a.half_extent[1], obb_a.half_extent[2] };
        const float b[3]{ obb_b.half_extent[0], obb_b.half_extent[1], obb_b.half_extent[2] };
        const float length_sq_a[3]{ axes_a[0].length_squared(), axes_a[1].length_squared(), axes_a[2].length_squared() };
        const float length_sq_b[3]{ axes_b[0].length_squared(), axes_b[1].length_squared(), axes_b[2].length_squared() };

        float r[3][3]{};
        float abs_r[3][3]{};
        for (std::size_t i = 0; i < 3; ++i)
        {
            for (std::size_t j = 0; j < 3; ++j)
            {
                const float value = axes_a[i].dot(axes_b[j]);
                r[i][j] = value;
                abs_r[i][j] = abs(value);
            }
        }

        // 面轴：A 的三根局部轴（A 的投影区间为 [-a_i, a_i]，B 的投影半径由 |R| 组合）
        for (std::size_t i = 0; i < 3; ++i)
        {
            const float radius_a = a[i];
            const float radius_b = abs_r[i][0] * b[0] + abs_r[i][1] * b[1] + abs_r[i][2] * b[2];
            if (::ID::Math::Detail::geo_sat_axis_separated(-radius_a, radius_a, t[i] - radius_b, t[i] + radius_b,
                                                           length_sq_a[i], tolerance))
            {
                return false;
            }
        }
        // 面轴：B 的三根局部轴（A 的中心投影为 Σ_i R[i][j] * t[i]）
        for (std::size_t j = 0; j < 3; ++j)
        {
            const float radius_a = abs_r[0][j] * a[0] + abs_r[1][j] * a[1] + abs_r[2][j] * a[2];
            const float radius_b = b[j];
            const float center = r[0][j] * t[0] + r[1][j] * t[1] + r[2][j] * t[2];
            if (::ID::Math::Detail::geo_sat_axis_separated(center - radius_a, center + radius_a, -radius_b, radius_b,
                                                           length_sq_b[j], tolerance))
            {
                return false;
            }
        }
        // 叉积轴：u = a_i × b_j（不构造叉积，模平方用恒等式）
        for (std::size_t i = 0; i < 3; ++i)
        {
            const std::size_t p = (i + 1) % 3;
            const std::size_t q = (i + 2) % 3;
            for (std::size_t j = 0; j < 3; ++j)
            {
                const float axis_length_squared = length_sq_a[i] * length_sq_b[j] - r[i][j] * r[i][j];
                if (!(axis_length_squared > kGeometryZeroToleranceSquared))
                {
                    continue;
                }
                const float radius_a = a[p] * abs_r[q][j] + a[q] * abs_r[p][j];
                const float radius_b = b[(j + 1) % 3] * abs_r[i][(j + 2) % 3]
                                     + b[(j + 2) % 3] * abs_r[i][(j + 1) % 3];
                const float center = r[p][j] * t[q] - r[q][j] * t[p];
                if (::ID::Math::Detail::geo_sat_axis_separated(-radius_a, radius_a, center - radius_b, center + radius_b,
                                                               axis_length_squared, tolerance))
                {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     *  @brief 3D 三角形 × 三角形（11 轴 SAT + 共面补充的 6 个面内边法向）
     *  @param triangle_a 第一个三角形的三个顶点
     *  @param triangle_b 第二个三角形的三个顶点
     *  @param tolerance 世界距离单位下的容差
     *  @return 全部测试轴上都未在容差外分离时为 `true`
     *  @note 轴均按未单位化向量使用，容差由 `geo_sat_axis_separated` 折算成 `tolerance * |轴|`（等价于
     *        归一化后按 `tolerance` 比较，避免每轴归一化除法，只在出现正间隙时开方）；退化轴按
     *        `|轴|² <= kGeometryZeroToleranceSquared` 跳过。11 轴（两法向 + 9 根边叉积轴）在两三角形共面
     *        且边平行时全部退化或垂直于分离方向，因此在它们未分离时再补 6 个面内边法向（`n × 边`）
     */
    constexpr bool intersect_triangle_triangle_overlap_3d(const Position (&triangle_a)[3],
                                                          const Position (&triangle_b)[3],
                                                          float tolerance) noexcept
    {
        const Vec3 edges_a[3]{ triangle_a[1] - triangle_a[0], triangle_a[2] - triangle_a[1], triangle_a[0] - triangle_a[2] };
        const Vec3 edges_b[3]{ triangle_b[1] - triangle_b[0], triangle_b[2] - triangle_b[1], triangle_b[0] - triangle_b[2] };

        const Vec3 face_axes[2]{ edges_a[0].cross(edges_a[1]), edges_b[0].cross(edges_b[1]) };
        for (std::size_t index = 0; index < 2; ++index)
        {
            const float length_squared = face_axes[index].length_squared();
            if (!(length_squared > kGeometryZeroToleranceSquared))
            {
                continue;
            }
            float min_a = 0.0f;
            float max_a = 0.0f;
            float min_b = 0.0f;
            float max_b = 0.0f;
            intersect_project_range_3d(triangle_a, face_axes[index], min_a, max_a);
            intersect_project_range_3d(triangle_b, face_axes[index], min_b, max_b);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_a, max_a, min_b, max_b, length_squared, tolerance))
            {
                return false;
            }
        }
        for (std::size_t index_a = 0; index_a < 3; ++index_a)
        {
            for (std::size_t index_b = 0; index_b < 3; ++index_b)
            {
                const Vec3 axis = edges_a[index_a].cross(edges_b[index_b]);
                const float length_squared = axis.length_squared();
                if (!(length_squared > kGeometryZeroToleranceSquared))
                {
                    continue;
                }
                float min_a = 0.0f;
                float max_a = 0.0f;
                float min_b = 0.0f;
                float max_b = 0.0f;
                intersect_project_range_3d(triangle_a, axis, min_a, max_a);
                intersect_project_range_3d(triangle_b, axis, min_b, max_b);
                if (::ID::Math::Detail::geo_sat_axis_separated(min_a, max_a, min_b, max_b, length_squared, tolerance))
                {
                    return false;
                }
            }
        }
        // 共面补充轴：上述 11 轴在两三角形共面且存在平行边时无法分离（叉积轴全退化、面法向垂直于
        // 分离方向），因此在前面的轴都未分离后，再试 6 个面内边法向（n × 边）；这些轴只有在
        // “前 11 轴已无法分离”时才计算，任一根分离即判否，不会漏判也不会多判。面法向直接复用
        // 循环前已算出的 `face_axes`，不重算叉积
        for (std::size_t triangle_index = 0; triangle_index < 2; ++triangle_index)
        {
            const Vec3& face_normal = face_axes[triangle_index];
            const Vec3* edges = triangle_index == 0 ? edges_a : edges_b;
            for (std::size_t edge_index = 0; edge_index < 3; ++edge_index)
            {
                const Vec3 axis = face_normal.cross(edges[edge_index]);
                const float length_squared = axis.length_squared();
                if (!(length_squared > kGeometryZeroToleranceSquared))
                {
                    continue;
                }
                float min_a = 0.0f;
                float max_a = 0.0f;
                float min_b = 0.0f;
                float max_b = 0.0f;
                intersect_project_range_3d(triangle_a, axis, min_a, max_a);
                intersect_project_range_3d(triangle_b, axis, min_b, max_b);
                if (::ID::Math::Detail::geo_sat_axis_separated(min_a, max_a, min_b, max_b, length_squared, tolerance))
                {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     *  @brief 3D 三角形 × AABB（13 轴 SAT：世界三轴 + 三角形法向 + 9 根边 × 世界轴叉积）
     *  @note 轴未单位化，容差折算与退化轴跳过口径同 `intersect_triangle_triangle_overlap_3d`
     */
    constexpr bool intersect_triangle_aabb_overlap_3d(const Position (&triangle)[3],
                                                      const AABB<AABBDataStructure::MinMax>& bounds,
                                                      float tolerance) noexcept
    {
        const Vec3 edges[3]{ triangle[1] - triangle[0], triangle[2] - triangle[1], triangle[0] - triangle[2] };
        const Vec3 world_axes[3]{ Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };

        const Vec3 normal_axis = edges[0].cross(edges[1]);
        const float normal_length_squared = normal_axis.length_squared();
        if (normal_length_squared > kGeometryZeroToleranceSquared)
        {
            float min_triangle = 0.0f;
            float max_triangle = 0.0f;
            float min_box = 0.0f;
            float max_box = 0.0f;
            intersect_project_range_3d(triangle, normal_axis, min_triangle, max_triangle);
            intersect_project_aabb_3d(bounds, normal_axis, min_box, max_box);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box,
                                                           normal_length_squared, tolerance))
            {
                return false;
            }
        }
        for (std::size_t axis_index = 0; axis_index < 3; ++axis_index)
        {
            float min_triangle = 0.0f;
            float max_triangle = 0.0f;
            float min_box = 0.0f;
            float max_box = 0.0f;
            intersect_project_range_3d(triangle, world_axes[axis_index], min_triangle, max_triangle);
            intersect_project_aabb_3d(bounds, world_axes[axis_index], min_box, max_box);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box,
                                                           world_axes[axis_index].length_squared(), tolerance))
            {
                return false;
            }
        }
        for (std::size_t edge_index = 0; edge_index < 3; ++edge_index)
        {
            for (std::size_t axis_index = 0; axis_index < 3; ++axis_index)
            {
                const Vec3 axis = edges[edge_index].cross(world_axes[axis_index]);
                const float length_squared = axis.length_squared();
                if (!(length_squared > kGeometryZeroToleranceSquared))
                {
                    continue;
                }
                float min_triangle = 0.0f;
                float max_triangle = 0.0f;
                float min_box = 0.0f;
                float max_box = 0.0f;
                intersect_project_range_3d(triangle, axis, min_triangle, max_triangle);
                intersect_project_aabb_3d(bounds, axis, min_box, max_box);
                if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box, length_squared, tolerance))
                {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     *  @brief 3D 三角形 × OBB（13 轴 SAT：OBB 的三根局部轴 + 三角形法向 + 9 根边 × OBB 轴叉积）
     *  @note 轴未单位化，容差折算与退化轴跳过口径同 `intersect_triangle_triangle_overlap_3d`
     */
    constexpr bool intersect_triangle_obb_overlap_3d(const Position (&triangle)[3],
                                                     const intersect_obb_3d& obb,
                                                     float tolerance) noexcept
    {
        const Vec3 edges[3]{ triangle[1] - triangle[0], triangle[2] - triangle[1], triangle[0] - triangle[2] };
        const Vec3 obb_axes[3]{ obb.axis_x, obb.axis_y, obb.axis_z };

        const Vec3 normal_axis = edges[0].cross(edges[1]);
        const float normal_length_squared = normal_axis.length_squared();
        if (normal_length_squared > kGeometryZeroToleranceSquared)
        {
            float min_triangle = 0.0f;
            float max_triangle = 0.0f;
            float min_box = 0.0f;
            float max_box = 0.0f;
            intersect_project_range_3d(triangle, normal_axis, min_triangle, max_triangle);
            intersect_project_obb_3d(obb, normal_axis, min_box, max_box);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box,
                                                           normal_length_squared, tolerance))
            {
                return false;
            }
        }
        for (std::size_t axis_index = 0; axis_index < 3; ++axis_index)
        {
            float min_triangle = 0.0f;
            float max_triangle = 0.0f;
            float min_box = 0.0f;
            float max_box = 0.0f;
            intersect_project_range_3d(triangle, obb_axes[axis_index], min_triangle, max_triangle);
            intersect_project_obb_3d(obb, obb_axes[axis_index], min_box, max_box);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box,
                                                           obb_axes[axis_index].length_squared(), tolerance))
            {
                return false;
            }
        }
        for (std::size_t edge_index = 0; edge_index < 3; ++edge_index)
        {
            for (std::size_t axis_index = 0; axis_index < 3; ++axis_index)
            {
                const Vec3 axis = edges[edge_index].cross(obb_axes[axis_index]);
                const float length_squared = axis.length_squared();
                if (!(length_squared > kGeometryZeroToleranceSquared))
                {
                    continue;
                }
                float min_triangle = 0.0f;
                float max_triangle = 0.0f;
                float min_box = 0.0f;
                float max_box = 0.0f;
                intersect_project_range_3d(triangle, axis, min_triangle, max_triangle);
                intersect_project_obb_3d(obb, axis, min_box, max_box);
                if (::ID::Math::Detail::geo_sat_axis_separated(min_triangle, max_triangle, min_box, max_box, length_squared, tolerance))
                {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     *  @brief 3D AABB × OBB（15 轴 SAT：世界三轴 + OBB 三根局部轴 + 9 根世界轴 × OBB 轴叉积）
     *  @note 轴未单位化，容差折算与退化轴跳过口径同 `intersect_triangle_triangle_overlap_3d`
     */
    constexpr bool intersect_aabb_obb_overlap_3d(const AABB<AABBDataStructure::MinMax>& bounds,
                                                 const intersect_obb_3d& obb,
                                                 float tolerance) noexcept
    {
        const Vec3 world_axes[3]{ Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
        const Vec3 obb_axes[3]{ obb.axis_x, obb.axis_y, obb.axis_z };

        for (std::size_t axis_index = 0; axis_index < 6; ++axis_index)
        {
            const Vec3& axis = axis_index < 3 ? world_axes[axis_index] : obb_axes[axis_index - 3];
            float min_box = 0.0f;
            float max_box = 0.0f;
            float min_obb = 0.0f;
            float max_obb = 0.0f;
            intersect_project_aabb_3d(bounds, axis, min_box, max_box);
            intersect_project_obb_3d(obb, axis, min_obb, max_obb);
            if (::ID::Math::Detail::geo_sat_axis_separated(min_box, max_box, min_obb, max_obb, axis.length_squared(), tolerance))
            {
                return false;
            }
        }
        for (std::size_t world_index = 0; world_index < 3; ++world_index)
        {
            for (std::size_t obb_index = 0; obb_index < 3; ++obb_index)
            {
                const Vec3 axis = world_axes[world_index].cross(obb_axes[obb_index]);
                const float length_squared = axis.length_squared();
                if (!(length_squared > kGeometryZeroToleranceSquared))
                {
                    continue;
                }
                float min_box = 0.0f;
                float max_box = 0.0f;
                float min_obb = 0.0f;
                float max_obb = 0.0f;
                intersect_project_aabb_3d(bounds, axis, min_box, max_box);
                intersect_project_obb_3d(obb, axis, min_obb, max_obb);
                if (::ID::Math::Detail::geo_sat_axis_separated(min_box, max_box, min_obb, max_obb, length_squared, tolerance))
                {
                    return false;
                }
            }
        }
        return true;
    }

    // 平面 × OBB：中心到平面的带符号距离不超过盒在法向上的支撑半径加容差（与 Plane×AABB 同口径）
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_plane_obb_3d(const Plane<DataStructure>& plane,
                                                         const intersect_obb_3d& obb,
                                                         float tolerance) noexcept
    {
        const Vec3 normal_value = normal(plane);
        const float support = abs(normal_value.dot(obb.axis_x)) * obb.half_extent[0]
                            + abs(normal_value.dot(obb.axis_y)) * obb.half_extent[1]
                            + abs(normal_value.dot(obb.axis_z)) * obb.half_extent[2];
        const float signed_distance = intersect_plane_signed(plane, obb.center);
        return abs(signed_distance) <= support + tolerance * sqrt(normal_value.length_squared());
    }

    /**
     *  @brief 3D 线性对的公共判据：方向、叉积、平行判定与容差
     *  @note 布尔入口与富结果入口共用这一份判据（叉积只算一次，平行判定不开方）
     */
    struct intersect_linear_pair_info_3d
    {
        Vec3  direction_a;
        Vec3  direction_b;
        Vec3  cross_directions;
        float cross_sq;
        float length_sq_a;
        float length_sq_b;
        float tolerance;
        bool  is_parallel;
    };

    ID_FORCEINLINE constexpr intersect_linear_pair_info_3d intersect_linear_pair_info(const intersect_linear_3d& linear_a,
                                                                                     const intersect_linear_3d& linear_b) noexcept
    {
        const Vec3 direction_a = linear_a.direction;
        const Vec3 direction_b = linear_b.direction;
        const float length_sq_a = direction_a.length_squared();
        const float length_sq_b = direction_b.length_squared();
        const Vec3 cross_directions = direction_a.cross(direction_b);
        const float cross_sq = cross_directions.length_squared();
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(
            linear_a.origin, linear_b.origin, direction_a, direction_b));
        const bool is_parallel = !(cross_sq > kGeometryRelativeEpsilon * kGeometryRelativeEpsilon * length_sq_a * length_sq_b);
        return { direction_a, direction_b, cross_directions, cross_sq, length_sq_a, length_sq_b, tolerance, is_parallel };
    }

    /**
     *  @brief 3D 不平行线性对的唯一交点求解（含共面判据与两侧定义域夹取，不重建见证点）
     *  @param linear_a 第一个线性图元
     *  @param linear_b 第二个线性图元
     *  @param info 由 `intersect_linear_pair_info` 得到的公共判据
     *  @param out_t 沿 A 的参数（输出）
     *  @param out_s 沿 B 的参数（输出）
     *  @return 不平行、两方向共面（异面距离不超过容差）且两参数都在定义域内时为 `true`
     *  @note 异面判据为异面距离 `|dot(o_b - o_a, cross(d_a, d_b))| / |cross(d_a, d_b)|` 不超过 `info.tolerance`
     *        （平方比较，不开方）；比较取反写法使 NaN 走失败关闭
     */
    ID_FORCEINLINE constexpr bool intersect_linear_unique_3d(const intersect_linear_3d& linear_a,
                                                             const intersect_linear_3d& linear_b,
                                                             const intersect_linear_pair_info_3d& info,
                                                             float& out_t,
                                                             float& out_s) noexcept
    {
        if (info.is_parallel)
        {
            return false;
        }
        const float gap = info.cross_directions.dot(linear_b.origin - linear_a.origin);
        if (!(gap * gap <= info.tolerance * info.tolerance * info.cross_sq))
        {
            return false;
        }

        const Vec3 origin_offset = linear_a.origin - linear_b.origin;
        const float direction_ab = info.direction_a.dot(info.direction_b);
        const float term_a = info.direction_a.dot(origin_offset);
        const float term_b = info.direction_b.dot(origin_offset);
        float t = (direction_ab * term_b - info.length_sq_b * term_a) / info.cross_sq;
        float s = (info.length_sq_a * term_b - direction_ab * term_a) / info.cross_sq;
        if (!::ID::Math::Detail::geo_clamp_parameter(t, linear_a.t_min, linear_a.t_max)
            || !::ID::Math::Detail::geo_clamp_parameter(s, linear_b.t_min, linear_b.t_max))
        {
            return false;
        }
        out_t = t;
        out_s = s;
        return true;
    }

    /**
     *  @brief 共线线性对的公共参数区间与三态判定
     *  @param linear_a 第一个线性图元（公共区间以 A 的参数空间为基准）
     *  @param linear_b 第二个线性图元
     *  @param t_offset B 参数到 A 参数的映射常数项：`t(s) = t_offset + t_slope * s`
     *  @param t_slope B 参数到 A 参数的映射斜率（共线且非退化，故非零）
     *  @param s_offset A 参数到 B 参数的映射常数项：`s(t) = s_offset + s_slope * t`
     *  @param s_slope A 参数到 B 参数的映射斜率
     *  @param out 成功时写 `state` / 双方参数区间 / 见证点；失败时不修改
     *  @return 公共集合非空（含 `kGeometryZeroTolerance` 内相切）时为 `true`；共线但分离超出容差时为 `false`
     *  @note 公共集合退化为单点（`t_far == t_near`）为 `Point`；否则按双方参数域是否完全相同区分
     *        `Coincident` 与 `Overlap`；见证取公共集合上最靠近 A 参数 `0` 的点
     */
    ID_FORCEINLINE constexpr bool intersect_collinear_interval_3d(const intersect_linear_3d& linear_a,
                                                                  const intersect_linear_3d& linear_b,
                                                                  float t_offset,
                                                                  float t_slope,
                                                                  float s_offset,
                                                                  float s_slope,
                                                                  LinearPairIntersection& out) noexcept
    {
        const float mapped_first = t_offset + linear_b.t_min * t_slope;
        const float mapped_second = t_offset + linear_b.t_max * t_slope;
        const float b_min = mapped_first < mapped_second ? mapped_first : mapped_second;
        const float b_max = mapped_first < mapped_second ? mapped_second : mapped_first;

        float t_near = linear_a.t_min > b_min ? linear_a.t_min : b_min;
        float t_far = linear_a.t_max < b_max ? linear_a.t_max : b_max;
        if (t_far < t_near)
        {
            if (!(t_near - t_far <= kGeometryZeroTolerance))
            {
                return false;
            }
            t_far = t_near;
        }

        out.t_near = t_near;
        out.t_far = t_far;
        const float s_first = s_offset + t_near * s_slope;
        const float s_second = s_offset + t_far * s_slope;
        out.s_near = s_first < s_second ? s_first : s_second;
        out.s_far = s_first < s_second ? s_second : s_first;
        out.distance_squared = 0.0f;
        if (t_far > t_near)
        {
            out.state = (::ID::Math::Detail::geo_bound_equal(linear_a.t_min, b_min)
                         && ::ID::Math::Detail::geo_bound_equal(linear_a.t_max, b_max))
                      ? IntersectionState::Coincident
                      : IntersectionState::Overlap;
        }
        else
        {
            out.state = IntersectionState::Point;
        }

        const float t_witness = t_near > 0.0f ? t_near : (t_far < 0.0f ? t_far : 0.0f);
        out.point_a = linear_a.origin + linear_a.direction * t_witness;
        out.point_b = linear_b.origin + linear_b.direction * (s_offset + t_witness * s_slope);
        return true;
    }

    /**
     *  @brief 两条 3D 线性图元的三态相交分析
     *  @param linear_a 第一个线性图元的规范参数
     *  @param linear_b 第二个线性图元的规范参数
     *  @param out `Point` / `Overlap` / `Coincident` 时写全部字段；`None` 时只保证 `state == None`
     *             （异面 / 相离 / 平行不共线的最近点对由调用方按 `ProximityCalc` 补）
     *  @note 与布尔入口共用 `intersect_linear_pair_info` 与 `intersect_linear_unique_3d`（同一判据，
     *        叉积与容差只算一次）；平行判据 `|cross(d_a, d_b)|² <= kGeometryRelativeEpsilon² * |d_a|² * |d_b|²`
     *        （不开方）；平行时先按垂直距离判共线，再求公共参数区间
     */
    constexpr void intersect_linear_pair_3d(const intersect_linear_3d& linear_a,
                                            const intersect_linear_3d& linear_b,
                                            LinearPairIntersection& out) noexcept
    {
        const intersect_linear_pair_info_3d info = intersect_linear_pair_info(linear_a, linear_b);
        if (!info.is_parallel)
        {
            float t = 0.0f;
            float s = 0.0f;
            if (!intersect_linear_unique_3d(linear_a, linear_b, info, t, s))
            {
                return;
            }
            out.state = IntersectionState::Point;
            out.t_near = t;
            out.t_far = t;
            out.s_near = s;
            out.s_far = s;
            out.distance_squared = 0.0f;
            out.point_a = linear_a.origin + info.direction_a * t;
            out.point_b = linear_b.origin + info.direction_b * s;
            return;
        }

        // 平行：第二条原点到底一条所在直线的垂直距离不超过容差才算共线
        const Vec3 parallel_offset = linear_b.origin - linear_a.origin;
        const float offset_sq = parallel_offset.cross(info.direction_a).length_squared() / info.length_sq_a;
        if (!(offset_sq <= info.tolerance * info.tolerance))
        {
            return;
        }

        const float direction_ab = info.direction_a.dot(info.direction_b);
        const float t_slope = direction_ab / info.length_sq_a;
        const float t_offset = info.direction_a.dot(parallel_offset) / info.length_sq_a;
        const float s_slope = direction_ab / info.length_sq_b;
        const float s_offset = -info.direction_b.dot(parallel_offset) / info.length_sq_b;
        if (!intersect_collinear_interval_3d(linear_a, linear_b, t_offset, t_slope, s_offset, s_slope, out))
        {
            return;
        }
    }

    /**
     *  @brief 两张 3D 平面的判据：平行不重合 / 重合 / 相交成线（不求交线点与方向，也不开方）
     *  @note 平行判据 `|cross(n_a, n_b)|² <= kGeometryRelativeEpsilon² * |n_a|² * |n_b|²`（不开方）；
     *        重合判据为 `contains(plane_a, closest_point(plane_b, 原点))`（平面容差口径取自 `PlaneCalc`）
     */
    struct intersect_plane_pair_info_3d
    {
        IntersectionState state         = IntersectionState::None;
        Vec3              normal_a      = {};
        Vec3              normal_b      = {};
        Vec3              cross_normals = {};
        float             cross_sq      = 0.0f;
    };

    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    constexpr intersect_plane_pair_info_3d intersect_plane_pair_info(const Plane<DataStructureA>& plane_a,
                                                                    const Plane<DataStructureB>& plane_b) noexcept
    {
        intersect_plane_pair_info_3d info{};
        info.normal_a = normal(plane_a);
        info.normal_b = normal(plane_b);
        const float length_sq_a = info.normal_a.length_squared();
        const float length_sq_b = info.normal_b.length_squared();
        info.cross_normals = info.normal_a.cross(info.normal_b);
        info.cross_sq = info.cross_normals.length_squared();
        if (!(info.cross_sq > kGeometryRelativeEpsilon * kGeometryRelativeEpsilon * length_sq_a * length_sq_b))
        {
            const Position point_on_b = closest_point(plane_b, Position{ 0.0f, 0.0f, 0.0f });
            if (contains(plane_a, point_on_b))
            {
                info.state = IntersectionState::Coincident;
            }
            return info;
        }
        info.state = IntersectionState::Line;
        return info;
    }

    /**
     *  @brief 两张 3D 平面的富结果相交分析（平行不重合 / 重合 / 交线）
     *  @param plane_a 第一个平面（任意表示）
     *  @param plane_b 第二个平面（任意表示）
     *  @param out 成功时（`state != None`）写 `state`；`state == Line` 时另写 `point` / `direction`；
     *             `None` 与 `Coincident` 时 `point` / `direction` 保持调用时的初始值（由外层置 NaN）
     *  @note 交线方向取 `normalize(cross(n_a, n_b))`，交线上的点取原点在交线上的正交投影
     *        （`alpha * n_a + beta * n_b` 的最小长度解，与法向长度无关，确定性选法）
     */
    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    constexpr void intersect_plane_pair_3d(const Plane<DataStructureA>& plane_a,
                                           const Plane<DataStructureB>& plane_b,
                                           PlanePairIntersection& out) noexcept
    {
        const intersect_plane_pair_info_3d info = intersect_plane_pair_info(plane_a, plane_b);
        out.state = info.state;
        if (info.state != IntersectionState::Line)
        {
            return;
        }

        const float offset_a = offset(plane_a);
        const float offset_b = offset(plane_b);
        const float length_sq_a = info.normal_a.length_squared();
        const float length_sq_b = info.normal_b.length_squared();
        const float direction_ab = info.normal_a.dot(info.normal_b);
        const float alpha = (offset_b * direction_ab - offset_a * length_sq_b) / info.cross_sq;
        const float beta = (offset_a * direction_ab - offset_b * length_sq_a) / info.cross_sq;
        const Vec3 line_point = info.normal_a * alpha + info.normal_b * beta;
        const float cross_length = sqrt(info.cross_sq);

        out.point = Position{ line_point };
        out.direction = Vec3{ info.cross_normals[0] / cross_length,
                              info.cross_normals[1] / cross_length,
                              info.cross_normals[2] / cross_length };
    }

    /**
     *  @brief 球与三角形的区域重叠判定
     *  @param sphere 球（填充球体）
     *  @param triangle 三角形（任意表示，填充区域）
     *  @return 球与三角形相交或容差内相切时为 `true`
     *  @note 判据为 `distance_squared(triangle, sphere) <= tol²`，距离平方取自 `ProximityCalc` 的
     *        `Triangle`×`Sphere` 最近距离平方（重叠 / 包含时为 `0`，相离时为间隙平方，其内部已按
     *        `contains` 语义把容差内的近接触算作重叠）；`tol = geometry_tolerance(scale)`，`scale` 取球
     *        `center` / `radius` 与三角形全部顶点全部分量绝对值最大者；调用方已排除退化与非有限输入
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect_sphere_triangle_3d(const Sphere& sphere, const Triangle<DataStructure>& triangle) noexcept
    {
        Position vertex_a{};
        Position vertex_b{};
        Position vertex_c{};
        ::ID::Math::Detail::geo_extract_triangle(triangle, vertex_a, vertex_b, vertex_c);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(sphere.center, sphere.radius),
                                ::ID::Math::Detail::geo_calc_scale(vertex_a, vertex_b, vertex_c));
        const float tolerance = geometry_tolerance(scale);
        return distance_squared(triangle, sphere) <= tolerance * tolerance;
    }

    // 退化 / 非有限输入的线性对富结果失败值：state == None 且其余字段全为 NaN
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_invalid_pair_3d() noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        LinearPairIntersection result{};
        result.state = IntersectionState::None;
        result.t_near = nan_value;
        result.t_far = nan_value;
        result.s_near = nan_value;
        result.s_far = nan_value;
        result.distance_squared = nan_value;
        result.point_a = Position{ nan_value, nan_value, nan_value };
        result.point_b = Position{ nan_value, nan_value, nan_value };
        return result;
    }

    // 退化 / 非有限输入的平面对富结果失败值：state == None 且其余字段全为 NaN
    ID_FORCEINLINE constexpr PlanePairIntersection intersect_invalid_plane_pair_3d() noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        PlanePairIntersection result{};
        result.state = IntersectionState::None;
        result.point = Position{ nan_value, nan_value, nan_value };
        result.direction = Vec3{ nan_value, nan_value, nan_value };
        return result;
    }

    // None 状态：复用 ProximityCalc 的线性对最近点补参数、见证与距离平方
    template <typename PrimitiveA, typename PrimitiveB>
    ID_FORCEINLINE constexpr void intersect_fill_nearest_pair_3d(const PrimitiveA& primitive_a,
                                                                 const PrimitiveB& primitive_b,
                                                                 LinearPairIntersection& out) noexcept
    {
        const ProximityResult proximity = closest_points(primitive_a, primitive_b);
        out.t_near = proximity.parameter_a;
        out.t_far = proximity.parameter_a;
        out.s_near = proximity.parameter_b;
        out.s_far = proximity.parameter_b;
        out.distance_squared = proximity.distance_squared;
        out.point_a = proximity.point_a;
        out.point_b = proximity.point_b;
    }
    // ---------------------------------------------------------------- 视锥 × 线性 / 区域
    /**
     *  @brief 视锥 × 线性图元的参数区间裁剪（共享判据，不重建见证点）
     *  @param frustum 视锥体（调用方已排除退化与非有限输入）
     *  @param linear 线性图元视图（调用方已排除退化与非有限输入）
     *  @param out_t_near 成功时写回裁剪后区间下端（无界视锥下可为 `-infinity`）
     *  @param out_t_far 成功时写回裁剪后区间上端（无界视锥下可为 `+infinity`）
     *  @return 区间非空（含容差内相切）时为 `true`；区间为空或中途出现 NaN 时为 `false`（不修改出参）
     *  @note 把六个面转成 `frustum_halfspace_3d`（`offset = -dot(normal, point)`）后走 `frustum_clip_interval`，
     *        `tol = geometry_tolerance(scale)`，`scale` 取六平面 `normal` / `point` 与线性图元原点 / 方向
     *        全部分量绝对值最大者
     */
    constexpr bool intersect_frustum_linear_3d(const Frustum& frustum, const intersect_linear_3d& linear,
                                              float& out_t_near, float& out_t_far) noexcept
    {
        if (is_degenerate(frustum) || !::ID::Math::Detail::geo_all_finite(linear.origin, linear.direction))
        {
            return false;
        }
        if (!(linear.direction.length_squared() > kGeometryZeroToleranceSquared))
        {
            return false;
        }
        const float scale = max(::ID::Math::Geometry3D::Detail::frustum_scale(frustum),
                                ::ID::Math::Detail::geo_calc_scale(linear.origin, linear.direction));
        const float tolerance = geometry_tolerance(scale);
        ::ID::Math::Geometry3D::Detail::frustum_halfspace_3d halfspaces[::ID::Math::Geometry3D::Detail::kFrustumPlaneCount]{};
        ::ID::Math::Geometry3D::Detail::frustum_halfspaces(frustum, halfspaces);
        return ::ID::Math::Geometry3D::Detail::frustum_clip_interval(halfspaces, ::ID::Math::Geometry3D::Detail::kFrustumPlaneCount,
                                                                     linear.origin, linear.direction, linear.t_min, linear.t_max,
                                                                     tolerance, out_t_near, out_t_far);
    }

    /**
     *  @brief 各区域图元自身的容差尺度（与 `ProximityCalc` 的视锥相关对同一构成）
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float intersect_frustum_shape_scale(const Plane<DataStructure>& plane) noexcept
    {
        return intersect_plane_scale(plane);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float intersect_frustum_shape_scale(const Triangle<DataStructure>& triangle) noexcept
    {
        Position vertex_a{};
        Position vertex_b{};
        Position vertex_c{};
        ::ID::Math::Detail::geo_extract_triangle(triangle, vertex_a, vertex_b, vertex_c);
        return ::ID::Math::Detail::geo_calc_scale(vertex_a, vertex_b, vertex_c);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float intersect_frustum_shape_scale(const AABB<DataStructure>& box) noexcept
    {
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        return ::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float intersect_frustum_shape_scale(const OBB<DataStructure>& obb) noexcept
    {
        return ::ID::Math::Detail::obb3_scale(obb);
    }

    ID_FORCEINLINE constexpr float intersect_frustum_shape_scale(const Sphere& sphere) noexcept
    {
        return ::ID::Math::Detail::geo_calc_scale(sphere.center, sphere.radius);
    }

    ID_FORCEINLINE constexpr float intersect_frustum_shape_scale(const Frustum& frustum) noexcept
    {
        return ::ID::Math::Geometry3D::Detail::frustum_scale(frustum);
    }

    /**
     *  @brief 视锥 × 区域（平面 / 三角形 / `AABB` / `OBB` / 球 / 视锥）的区域重叠判定（共享判据）
     *  @return `distance_squared(frustum, shape) <= tol²`；距离平方取自 `ProximityCalc` 的同名对，
     *          退化 / 无界 / 非有限输入下该值为 NaN，比较不成立即返回 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取六平面全部分量与另一侧图元自身尺度（由
     *        `intersect_frustum_shape_scale` 给出）的较大者
     */
    template <typename ShapeType>
    constexpr bool intersect_frustum_region_3d(const Frustum& frustum, const ShapeType& shape) noexcept
    {
        if (is_degenerate(frustum))
        {
            return false;
        }
        const float scale = max(::ID::Math::Geometry3D::Detail::frustum_scale(frustum), intersect_frustum_shape_scale(shape));
        const float tolerance = geometry_tolerance(scale);
        return distance_squared(frustum, shape) <= tolerance * tolerance;
    }
} // namespace ID::Math::Geometry3D::Detail

namespace ID::Math::Geometry3D
{
    // ---------------------------------------------------------------- 3D 线性 × 平面
    template <LineDataStructure LineDS, PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Plane<DataStructure>& plane) noexcept
    {
        if (is_degenerate(line) || is_degenerate(plane))
        {
            return false;
        }
        float t = 0.0f;
        return ::ID::Math::Geometry3D::Detail::intersect_linear_plane_3d_parameter(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), plane, t);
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
        if (is_degenerate(ray) || is_degenerate(plane))
        {
            return false;
        }
        float t = 0.0f;
        return ::ID::Math::Geometry3D::Detail::intersect_linear_plane_3d_parameter(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), plane, t);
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
        if (is_degenerate(segment) || is_degenerate(plane))
        {
            return false;
        }
        float t = 0.0f;
        return ::ID::Math::Geometry3D::Detail::intersect_linear_plane_3d_parameter(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), plane, t);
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
        if (is_degenerate(line))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_triangle_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), triangle, nullptr);
    }

    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Triangle<DataStructure>& triangle, LinearTriangleIntersection& out) noexcept
    {
        if (is_degenerate(line))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear =
            ::ID::Math::Geometry3D::Detail::intersect_extract(line);
        if (!::ID::Math::Geometry3D::Detail::intersect_linear_triangle_3d(linear, triangle, &out))
        {
            return false;
        }
        out.point = linear.origin + linear.direction * out.t;
        return true;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(ray))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_triangle_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), triangle, nullptr);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Triangle<DataStructure>& triangle, LinearTriangleIntersection& out) noexcept
    {
        if (is_degenerate(ray))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear =
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray);
        if (!::ID::Math::Geometry3D::Detail::intersect_linear_triangle_3d(linear, triangle, &out))
        {
            return false;
        }
        out.point = linear.origin + linear.direction * out.t;
        return true;
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(segment))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_triangle_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), triangle, nullptr);
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle, LinearTriangleIntersection& out) noexcept
    {
        if (is_degenerate(segment))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear =
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment);
        if (!::ID::Math::Geometry3D::Detail::intersect_linear_triangle_3d(linear, triangle, &out))
        {
            return false;
        }
        out.point = linear.origin + linear.direction * out.t;
        return true;
    }

    // ---------------------------------------------------------------- 3D 线性 × AABB
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(line) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_aabb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), box, nullptr);
    }

    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const AABB<DataStructure>& box, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_aabb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), box, &out);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const AABB<DataStructure>& box) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if (!std::is_constant_evaluated())
        {
            return ::ID::Math::Geometry3D::Detail::intersect_ray_aabb_f32_simd(ray, box, nullptr);
        }
#endif
        return ::ID::Math::Geometry3D::Detail::intersect_ray_aabb_scalar(ray, box, nullptr);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const AABB<DataStructure>& box, LinearInterval& out) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if (!std::is_constant_evaluated())
        {
            return ::ID::Math::Geometry3D::Detail::intersect_ray_aabb_f32_simd(ray, box, &out);
        }
#endif
        return ::ID::Math::Geometry3D::Detail::intersect_ray_aabb_scalar(ray, box, &out);
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_aabb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), box, nullptr);
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(box))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_aabb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), box, &out);
    }

    // ---------------------------------------------------------------- 3D 线性 × OBB
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(line) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_obb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), obb, nullptr);
    }

    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const OBB<DataStructure>& obb, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_obb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), obb, &out);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_obb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), obb, nullptr);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const OBB<DataStructure>& obb, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_obb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), obb, &out);
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_obb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), obb, nullptr);
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(obb))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_obb_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), obb, &out);
    }

    // ---------------------------------------------------------------- 3D 线性 × 球
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Sphere& sphere) noexcept
    {
        if (is_degenerate(line) || is_degenerate(sphere))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_sphere_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), sphere, nullptr);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Sphere& sphere, LinearInterval& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(sphere))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_sphere_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line), sphere, &out);
    }

    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Sphere& sphere) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(sphere))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_sphere_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), sphere, nullptr);
    }

    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Sphere& sphere, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(sphere))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_sphere_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray), sphere, &out);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructure>& segment, const Sphere& sphere) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(sphere))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_sphere_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), sphere, nullptr);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructure>& segment, const Sphere& sphere, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment) || is_degenerate(sphere))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_linear_sphere_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment), sphere, &out);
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
            ::ID::Math::Detail::geo_calc_scale(bounds_a.min, bounds_a.max, bounds_b.min, bounds_b.max));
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

    template <AABBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const AABB<DataStructureA>& box, const OBB<DataStructureB>& obb) noexcept
    {
        if (is_degenerate(box) || is_degenerate(obb))
        {
            return false;
        }
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max),
                                ::ID::Math::Geometry3D::Detail::intersect_obb_scale(obb));
        return ::ID::Math::Geometry3D::Detail::intersect_aabb_obb_overlap_3d(
            bounds, ::ID::Math::Geometry3D::Detail::intersect_extract_obb(obb), geometry_tolerance(scale));
    }

    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept
    {
        if (is_degenerate(triangle_a) || is_degenerate(triangle_b))
        {
            return false;
        }
        Position vertices_a[3]{};
        Position vertices_b[3]{};
        ::ID::Math::Detail::geo_extract_triangle(triangle_a, vertices_a[0], vertices_a[1], vertices_a[2]);
        ::ID::Math::Detail::geo_extract_triangle(triangle_b, vertices_b[0], vertices_b[1], vertices_b[2]);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(vertices_a[0], vertices_a[1], vertices_a[2]),
                                ::ID::Math::Detail::geo_calc_scale(vertices_b[0], vertices_b[1], vertices_b[2]));
        return ::ID::Math::Geometry3D::Detail::intersect_triangle_triangle_overlap_3d(vertices_a, vertices_b, geometry_tolerance(scale));
    }

    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept
    {
        if (is_degenerate(triangle) || is_degenerate(box))
        {
            return false;
        }
        Position vertices[3]{};
        ::ID::Math::Detail::geo_extract_triangle(triangle, vertices[0], vertices[1], vertices[2]);
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(vertices[0], vertices[1], vertices[2]),
                                ::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max));
        return ::ID::Math::Geometry3D::Detail::intersect_triangle_aabb_overlap_3d(vertices, bounds, geometry_tolerance(scale));
    }

    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr bool intersects(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept
    {
        if (is_degenerate(triangle) || is_degenerate(obb))
        {
            return false;
        }
        Position vertices[3]{};
        ::ID::Math::Detail::geo_extract_triangle(triangle, vertices[0], vertices[1], vertices[2]);
        const float scale = max(::ID::Math::Detail::geo_calc_scale(vertices[0], vertices[1], vertices[2]),
                                ::ID::Math::Geometry3D::Detail::intersect_obb_scale(obb));
        return ::ID::Math::Geometry3D::Detail::intersect_triangle_obb_overlap_3d(
            vertices, ::ID::Math::Geometry3D::Detail::intersect_extract_obb(obb), geometry_tolerance(scale));
    }

    template <PlaneDataStructure PlaneDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Plane<PlaneDS>& plane, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(plane) || is_degenerate(obb))
        {
            return false;
        }
        const float scale = max(::ID::Math::Geometry3D::Detail::intersect_plane_scale(plane),
                                ::ID::Math::Geometry3D::Detail::intersect_obb_scale(obb));
        return ::ID::Math::Geometry3D::Detail::intersect_plane_obb_3d(
            plane, ::ID::Math::Geometry3D::Detail::intersect_extract_obb(obb), geometry_tolerance(scale));
    }

    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere_a, const Sphere& sphere_b) noexcept
    {
        if (is_degenerate(sphere_a) || is_degenerate(sphere_b))
        {
            return false;
        }
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(
            sphere_a.center, sphere_b.center, sphere_a.radius, sphere_b.radius));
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
            ::ID::Math::Detail::geo_calc_scale(sphere.center, sphere.radius),
            ::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max));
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
            ::ID::Math::Detail::geo_calc_scale(sphere.center, sphere.radius),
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
            ::ID::Math::Detail::geo_calc_scale(sphere.center, sphere.radius),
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
        ::ID::Math::Detail::geo_extract_triangle(triangle, vertex_a, vertex_b, vertex_c);
        const float scale = max(
            ::ID::Math::Geometry3D::Detail::intersect_plane_scale(plane),
            ::ID::Math::Detail::geo_calc_scale(vertex_a, vertex_b, vertex_c));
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
            ::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max));
        const float tolerance = geometry_tolerance(scale);
        const float normal_length = sqrt(plane.normal.length_squared());
        const float support = abs(plane.normal[0]) * half_extent[0]
                            + abs(plane.normal[1]) * half_extent[1]
                            + abs(plane.normal[2]) * half_extent[2];
        const float signed_distance = ::ID::Math::Geometry3D::Detail::intersect_plane_signed(plane, center);
        return abs(signed_distance) <= support + tolerance * normal_length;
    }

    // ---------------------------------------------------------------- 3D 线性 × 线性
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        if (is_degenerate(line_a) || is_degenerate(line_b))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(line_a);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(line_b);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s);
    }

    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line_a) || is_degenerate(line_b))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(line_a);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(line_b);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s))
        {
            return false;
        }
        out.t = t;
        out.point = linear_a.origin + info.direction_a * t;
        return true;
    }

    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        if (is_degenerate(line_a) || is_degenerate(line_b))
        {
            return ::ID::Math::Geometry3D::Detail::intersect_invalid_pair_3d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry3D::Detail::intersect_linear_pair_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line_a),
            ::ID::Math::Geometry3D::Detail::intersect_extract(line_b),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry3D::Detail::intersect_fill_nearest_pair_3d(line_a, line_b, result);
        }
        return result;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        if (is_degenerate(line) || is_degenerate(ray))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(line);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<DataStructure>& line, const Ray& ray, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(ray))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(line);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s))
        {
            return false;
        }
        out.t = t;
        out.point = linear_a.origin + info.direction_a * t;
        return true;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        if (is_degenerate(line) || is_degenerate(ray))
        {
            return ::ID::Math::Geometry3D::Detail::intersect_invalid_pair_3d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry3D::Detail::intersect_linear_pair_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line),
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry3D::Detail::intersect_fill_nearest_pair_3d(line, ray, result);
        }
        return result;
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(line) || is_degenerate(segment))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(line);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s);
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Line<LineDS>& line, const Segment<DataStructure>& segment, LinearIntersection& out) noexcept
    {
        if (is_degenerate(line) || is_degenerate(segment))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(line);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s))
        {
            return false;
        }
        out.t = t;
        out.point = linear_a.origin + info.direction_a * t;
        return true;
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(line) || is_degenerate(segment))
        {
            return ::ID::Math::Geometry3D::Detail::intersect_invalid_pair_3d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry3D::Detail::intersect_linear_pair_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(line),
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry3D::Detail::intersect_fill_nearest_pair_3d(line, segment, result);
        }
        return result;
    }

    ID_FORCEINLINE constexpr bool intersects(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        if (is_degenerate(ray_a) || is_degenerate(ray_b))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray_a);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray_b);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s);
    }

    ID_FORCEINLINE constexpr bool intersect(const Ray& ray_a, const Ray& ray_b, LinearIntersection& out) noexcept
    {
        if (is_degenerate(ray_a) || is_degenerate(ray_b))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray_a);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray_b);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s))
        {
            return false;
        }
        out.t = t;
        out.point = linear_a.origin + info.direction_a * t;
        return true;
    }

    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        if (is_degenerate(ray_a) || is_degenerate(ray_b))
        {
            return ::ID::Math::Geometry3D::Detail::intersect_invalid_pair_3d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry3D::Detail::intersect_linear_pair_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray_a),
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray_b),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry3D::Detail::intersect_fill_nearest_pair_3d(ray_a, ray_b, result);
        }
        return result;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(segment))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Ray& ray, const Segment<DataStructure>& segment, LinearIntersection& out) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(segment))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s))
        {
            return false;
        }
        out.t = t;
        out.point = linear_a.origin + info.direction_a * t;
        return true;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(ray) || is_degenerate(segment))
        {
            return ::ID::Math::Geometry3D::Detail::intersect_invalid_pair_3d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry3D::Detail::intersect_linear_pair_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(ray),
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry3D::Detail::intersect_fill_nearest_pair_3d(ray, segment, result);
        }
        return result;
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        if (is_degenerate(segment_a) || is_degenerate(segment_b))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment_a);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment_b);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        return ::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s);
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersect(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b, LinearIntersection& out) noexcept
    {
        if (is_degenerate(segment_a) || is_degenerate(segment_b))
        {
            return false;
        }
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_a =
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment_a);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_3d linear_b =
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment_b);
        const ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info_3d info =
            ::ID::Math::Geometry3D::Detail::intersect_linear_pair_info(linear_a, linear_b);
        float t = 0.0f;
        float s = 0.0f;
        if (!::ID::Math::Geometry3D::Detail::intersect_linear_unique_3d(linear_a, linear_b, info, t, s))
        {
            return false;
        }
        out.t = t;
        out.point = linear_a.origin + info.direction_a * t;
        return true;
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr LinearPairIntersection intersect_pair(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        if (is_degenerate(segment_a) || is_degenerate(segment_b))
        {
            return ::ID::Math::Geometry3D::Detail::intersect_invalid_pair_3d();
        }
        LinearPairIntersection result{};
        ::ID::Math::Geometry3D::Detail::intersect_linear_pair_3d(
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment_a),
            ::ID::Math::Geometry3D::Detail::intersect_extract(segment_b),
            result);
        if (result.state == IntersectionState::None)
        {
            ::ID::Math::Geometry3D::Detail::intersect_fill_nearest_pair_3d(segment_a, segment_b, result);
        }
        return result;
    }

    // ---------------------------------------------------------------- 3D 平面 × 平面
    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr bool intersects(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept
    {
        if (is_degenerate(plane_a) || is_degenerate(plane_b))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_plane_pair_info(plane_a, plane_b).state != IntersectionState::None;
    }

    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr PlanePairIntersection intersect_pair(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept
    {
        if (is_degenerate(plane_a) || is_degenerate(plane_b))
        {
            return ::ID::Math::Geometry3D::Detail::intersect_invalid_plane_pair_3d();
        }
        PlanePairIntersection result{};
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        result.point = Position{ nan_value, nan_value, nan_value };
        result.direction = Vec3{ nan_value, nan_value, nan_value };
        ::ID::Math::Geometry3D::Detail::intersect_plane_pair_3d(plane_a, plane_b, result);
        return result;
    }

    // ---------------------------------------------------------------- 3D 球 × 三角形
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Sphere& sphere, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(sphere) || is_degenerate(triangle))
        {
            return false;
        }
        return ::ID::Math::Geometry3D::Detail::intersect_sphere_triangle_3d(sphere, triangle);
    }

    // ---------------------------------------------------------------- 3D 视锥 × 线性
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Frustum& frustum, const Line<DataStructure>& line, LinearInterval& out) noexcept
    {
        if (is_degenerate(line))
        {
            return false;
        }
        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!Detail::intersect_frustum_linear_3d(frustum, Detail::intersect_extract(line), t_near, t_far))
        {
            return false;
        }
        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Line<DataStructure>& line) noexcept
    {
        if (is_degenerate(line))
        {
            return false;
        }
        float t_near = 0.0f;
        float t_far = 0.0f;
        return Detail::intersect_frustum_linear_3d(frustum, Detail::intersect_extract(line), t_near, t_far);
    }

    ID_FORCEINLINE constexpr bool intersect(const Frustum& frustum, const Ray& ray, LinearInterval& out) noexcept
    {
        if (is_degenerate(ray))
        {
            return false;
        }
        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!Detail::intersect_frustum_linear_3d(frustum, Detail::intersect_extract(ray), t_near, t_far))
        {
            return false;
        }
        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Ray& ray) noexcept
    {
        if (is_degenerate(ray))
        {
            return false;
        }
        float t_near = 0.0f;
        float t_far = 0.0f;
        return Detail::intersect_frustum_linear_3d(frustum, Detail::intersect_extract(ray), t_near, t_far);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersect(const Frustum& frustum, const Segment<DataStructure>& segment, LinearInterval& out) noexcept
    {
        if (is_degenerate(segment))
        {
            return false;
        }
        float t_near = 0.0f;
        float t_far = 0.0f;
        if (!Detail::intersect_frustum_linear_3d(frustum, Detail::intersect_extract(segment), t_near, t_far))
        {
            return false;
        }
        out.t_near = t_near;
        out.t_far = t_far;
        return true;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(segment))
        {
            return false;
        }
        float t_near = 0.0f;
        float t_far = 0.0f;
        return Detail::intersect_frustum_linear_3d(frustum, Detail::intersect_extract(segment), t_near, t_far);
    }

    // ---------------------------------------------------------------- 3D 视锥 × 区域
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Plane<DataStructure>& plane) noexcept
    {
        if (is_degenerate(plane))
        {
            return false;
        }
        return Detail::intersect_frustum_region_3d(frustum, plane);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return false;
        }
        return Detail::intersect_frustum_region_3d(frustum, triangle);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(box))
        {
            return false;
        }
        return Detail::intersect_frustum_region_3d(frustum, box);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(obb))
        {
            return false;
        }
        return Detail::intersect_frustum_region_3d(frustum, obb);
    }

    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum, const Sphere& sphere) noexcept
    {
        if (is_degenerate(sphere))
        {
            return false;
        }
        return Detail::intersect_frustum_region_3d(frustum, sphere);
    }

    ID_FORCEINLINE constexpr bool intersects(const Frustum& frustum_a, const Frustum& frustum_b) noexcept
    {
        if (is_degenerate(frustum_b))
        {
            return false;
        }
        return Detail::intersect_frustum_region_3d(frustum_a, frustum_b);
    }
} // namespace ID::Math::Geometry3D

