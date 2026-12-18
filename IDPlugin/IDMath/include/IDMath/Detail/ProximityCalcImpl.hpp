#pragma once

/**
 *  二维 / 三维图元两两最近点与距离查询的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  2D 内部结构（命名空间 `Geometry2D::Detail`，函数名统一带 `proximity_` 前缀，避免与
 *  `ID::Math::Detail` 的既有实现辅助冲突）：
 *  - `proximity_linear_2d`：`Line` / `Ray` / `Segment` 统一的「原点 + 方向 + 参数定义域」视图，
 *    原点与方向取自 `origin_of` / `direction_of`，因此规范参数与各图元 `point_at` / `parameter_of`
 *    完全一致（直线 `(-∞, +∞)`、射线 `[0, +∞)`、线段 `[0, 1]`）；
 *  - `proximity_convex_2d` + `proximity_vertex_view_2d`：`Triangle` / `AABB` / `OBB` 的 3 / 4 个顶点与
 *    `Polygon` 的顶点区间统一成「顶点视图」，顶点包含判定与边对扫描共用一套循环，不构造临时
 *    `Segment` 对象、不重复构造 `std::span`；
 *  - 核心核 `proximity_linear_linear`：非平行时先查唯一交点是否落在两个参数域内（命中直接返回
 *    距离 0），否则按固定顺序枚举候选（A 的有限参数边界、B 的有限参数边界、两侧都无界时的原点投影）；
 *  - 见证累加统一走 `proximity_offer_pair` / `proximity_merge`：`distance_squared` 只由最终见证点
 *    算出（恒有 `distance_squared == |point_a - point_b|²`），严格更小时替换、并列保留先枚举到的候选，
 *    因此重叠 / 相交时的公共点是确定性的（规则同步写在公开头的文档块里）。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：线性平行的相对判据用 `kGeometryRelativeEpsilon` 按两侧方向长度
 *  尺度化；包含 / 重叠判定沿用各图元公开 `contains` 的 `geometry_tolerance(scale)`；圆与形状之间用精确
 *  判据 `|q - center| <= radius`（圆不套用 `geometry_tolerance`）。
 *
 *  3D 内部结构（命名空间 `Geometry3D::Detail`，同样带 `proximity_` 前缀）：
 *  - `proximity_linear_3d`：与 2D 同构的线性视图；核 `proximity_linear_linear` 非平行时先取无约束驻点
 *    （落在两个参数定义域内即最近点对，含距离 0 的相交情形），否则按固定顺序枚举定义域边界候选；
 *    平行时同一候选表给出确定性最近对；判为相交（两侧驻点距离平方不超过 `geometry_tolerance(scale)`
 *    平方）时统一取两侧中点作为同一公共见证点；
 *  - `proximity_linear_local_box`：线性 × 局部轴对齐盒的精确求解——先做 slab 相交判定（命中取满足相交的
 *    最小参数，并用该进入点作为双侧公共见证），否则枚举 27 个活动轴状态组合、逐个分片解一维二次最小化
 *    （并列取参数更小者）；
 *  - `proximity_box_frame_3d` 与 `proximity_extract_frame`：盒的中心 + 三条正交单位轴 + 半尺寸标架，`OBB`
 *    的朝向四元数只在这里经 `Detail::obb3_axes` 转换一次，顶点 / 边展开、包含判定与最近点查都复用同一
 *    份标架；
 *  - `proximity_convex_3d` 与 `proximity_region_pair`：`Triangle`（3 顶点 3 边）与盒（8 角点 12 边）统一成
 *    「顶点 + 边表」视图，凸区域两两的顶点包含、顶点到对方最近点与边对扫描共用一套循环；候选距离仍为正
 *    时再做穿透 / 面相交判定（盒 × 盒 15 轴 SAT、三角 × 盒 13 轴 SAT、三角 × 三角 11 轴 SAT 加共面边
 *    法向补充轴），判为重叠时构造同一公共见证点返回 0；
 *  - `proximity_plane_convex`：平面 × 凸区域的「顶点容差命中 → 边跨越扫描 → 最近顶点」三段规则；
 *  - 其余解析对：线性 × 平面 / 球、平面 × 平面 / 球、`AABB` × `AABB`（逐轴）、球 × 球；区域 × 球只做
 *    一次区域最近点查询，球心是否在区域内由该最近点距离判定；
 *  - 视锥相关对（`Frustum` × 线性 / 平面 / `Triangle` / `AABB` / `OBB` / 球 / `Frustum`）：半空间表示、
 *    有界判定、线性区间裁剪与顶点 / 棱枚举全部复用 `FrustumCalcImpl` 的 `frustum_*` 内部辅助；
 *    `proximity_polytope_pair` 是凸多面体区域两两的通用特征枚举核（顶点对区域 + 棱对棱 + 穿越点），
 *    `Triangle` / 盒 / 视锥都先转成 `proximity_polytope_3d`（顶点 + 棱 + 半空间）；
 *
 *  3D 容差口径：线性 / 平面平行的相对判据用 `kGeometryRelativeEpsilon` 按两侧方向与法向长度尺度化；
 *  线性 × `Triangle` / `AABB` / `OBB` 与形状 × `Plane` / `Sphere` 的包含判定沿用公开 `contains` 的
 *  `geometry_tolerance(scale)`（盒的容差尺度由 `proximity_box_scale` 按公开 `contains` 的同一构成给出）；
 *  凸区域两两的 SAT 区间重叠与公共见证构造、线性 × 线性判为相交的驻点合并、重合平面判定同样用
 *  `geometry_tolerance(scale)`（`scale` 取参与计算的图元输入分量绝对值最大者）；线性 × `AABB` / `OBB`
 *  的 slab 相交、`Sphere` 的 `|q - center| <= radius` 与 `AABB` × `AABB` 逐轴判定用精确比较
 *  （不套 `geometry_tolerance`）。视锥相关对的容差尺度、见证与失败语义见公开头 `ProximityCalc.hpp`
 *  的「`Frustum` 相关的 9 对」段落，本文件不重复口径。
 *
 *  谁能包含它：只允许对应公开头 `IDMath/Calculation/Geometry/ProximityCalc.hpp` 在**末尾**包含。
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

#include "IDMath/Calculation/Geometry/ProximityCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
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
#include "IDMath/Detail/ScalarMath.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace ID::Math::Geometry2D::Detail
{
    /**
     *  @brief 线性图元（`Line` / `Ray` / `Segment`）的统一内部视图
     *  @note `origin` / `direction` 与 `origin_of` / `direction_of` 同源；`t_min` / `t_max` 是规范参数
     *        定义域（直线 `(-∞, +∞)`、射线 `[0, +∞)`、线段 `[0, 1]`）；`direction` 不要求单位长度
     */
    struct proximity_linear_2d
    {
        Position origin;
        Vec2     direction;
        float    t_min;
        float    t_max;
    };

    /**
     *  @brief 凸多边形（`Triangle` / `AABB` / `OBB`）的顶点存储（3 或 4 个顶点，环绕顺序）
     */
    struct proximity_convex_2d
    {
        Position    vertices[4];
        std::size_t count;
    };

    /**
     *  @brief 连续存储的只读顶点视图（凸多边形的顶点存储或 `Polygon` 的顶点区间）
     */
    struct proximity_vertex_view_2d
    {
        const Position* data;
        std::size_t     count;
    };

    ID_FORCEINLINE constexpr proximity_vertex_view_2d proximity_view_of(const proximity_convex_2d& convex) noexcept
    {
        return proximity_vertex_view_2d{ convex.vertices, convex.count };
    }

    ID_FORCEINLINE constexpr proximity_vertex_view_2d proximity_view_of(const Polygon& polygon) noexcept
    {
        return proximity_vertex_view_2d{ polygon.vertices.data(), polygon.vertices.size() };
    }

    ID_FORCEINLINE constexpr float proximity_nan() noexcept
    {
        return std::numeric_limits<float>::quiet_NaN();
    }

    /**
     *  @brief 退化 / 非有限输入的统一失败结果（五个字段全为 NaN）
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_invalid() noexcept
    {
        const float nan_value = proximity_nan();
        return ProximityResult{ Position{ nan_value, nan_value }, Position{ nan_value, nan_value }, nan_value, nan_value, nan_value };
    }

    /**
     *  @brief 由两侧见证点构造结果：`distance_squared` 由见证点算出，两侧参数留 NaN 给调用方填
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_make(const Position& point_a, const Position& point_b) noexcept
    {
        const float nan_value = proximity_nan();
        return ProximityResult{ point_a, point_b, (point_b - point_a).length_squared(), nan_value, nan_value };
    }

    /**
     *  @brief 见证累加器初值：距离平方为 `+∞`，任何有限候选都会替换它
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_best_initial() noexcept
    {
        const float nan_value = proximity_nan();
        return ProximityResult{ Position{}, Position{}, std::numeric_limits<float>::infinity(), nan_value, nan_value };
    }

    /**
     *  @brief 提交一个候选见证对：严格更小时替换，并列时保留先枚举到的候选
     */
    ID_FORCEINLINE constexpr void proximity_offer_pair(ProximityResult& best, const Position& point_a, const Position& point_b) noexcept
    {
        const float candidate = (point_b - point_a).length_squared();
        if (candidate == candidate && candidate < best.distance_squared)
        {
            best.point_a = point_a;
            best.point_b = point_b;
            best.distance_squared = candidate;
        }
    }

    /**
     *  @brief 合并一个已成型的候选结果：同样只在严格更小时替换（并列保留先枚举到的）
     */
    ID_FORCEINLINE constexpr void proximity_merge(ProximityResult& best, const ProximityResult& candidate) noexcept
    {
        if (candidate.distance_squared == candidate.distance_squared && candidate.distance_squared < best.distance_squared)
        {
            best = candidate;
        }
    }

    /**
     *  @brief 结果两侧互换（见证与参数一起换位）
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_swapped(const ProximityResult& result) noexcept
    {
        return ProximityResult{ result.point_b, result.point_a, result.distance_squared, result.parameter_b, result.parameter_a };
    }

    // ---------------------------------------------------------------- 图元视图提取
    /**
     *  @brief 线性图元视图提取：参数定义域与各图元 `point_at` / `parameter_of` 的规范参数一致
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_linear_2d proximity_extract(const Line<DataStructure>& line) noexcept
    {
        return proximity_linear_2d{ origin_of(line), direction_of(line), -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity() };
    }

    ID_FORCEINLINE constexpr proximity_linear_2d proximity_extract(const Ray& ray) noexcept
    {
        return proximity_linear_2d{ origin_of(ray), direction_of(ray), 0.0f, std::numeric_limits<float>::infinity() };
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_linear_2d proximity_extract(const Segment<DataStructure>& segment) noexcept
    {
        return proximity_linear_2d{ origin_of(segment), direction_of(segment), 0.0f, 1.0f };
    }

    /**
     *  @brief 凸多边形顶点提取：顶点按各图元的边界环绕顺序排列
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_convex_2d proximity_extract_convex(const Triangle<DataStructure>& triangle) noexcept
    {
        proximity_convex_2d convex{};
        convex.count = 3;
        convex.vertices[0] = triangle.vertex_a;
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            convex.vertices[1] = triangle.vertex_b;
            convex.vertices[2] = triangle.vertex_c;
        }
        else
        {
            convex.vertices[1] = triangle.vertex_a + triangle.edge_ab;
            convex.vertices[2] = triangle.vertex_a + triangle.edge_ac;
        }
        return convex;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_convex_2d proximity_extract_convex(const AABB<DataStructure>& box) noexcept
    {
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        proximity_convex_2d convex{};
        convex.count = 4;
        convex.vertices[0] = bounds.min;
        convex.vertices[1] = Position{ bounds.max.x(), bounds.min.y() };
        convex.vertices[2] = bounds.max;
        convex.vertices[3] = Position{ bounds.min.x(), bounds.max.y() };
        return convex;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_convex_2d proximity_extract_convex(const OBB<DataStructure>& obb) noexcept
    {
        OBB<OBBDataStructure::CenterAndAxes> axes{};
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            axes.center = obb.center;
            axes.axis_x = obb.axis_x;
            axes.axis_y = obb.axis_y;
            axes.half_extent = obb.half_extent;
        }
        else
        {
            axes = convert_structure<OBBDataStructure::CenterAndXAxis, OBBDataStructure::CenterAndAxes>(obb);
        }
        const Vec2 offset_x = axes.axis_x * axes.half_extent.x();
        const Vec2 offset_y = axes.axis_y * axes.half_extent.y();
        proximity_convex_2d convex{};
        convex.count = 4;
        convex.vertices[0] = axes.center - offset_x - offset_y;
        convex.vertices[1] = axes.center + offset_x - offset_y;
        convex.vertices[2] = axes.center + offset_x + offset_y;
        convex.vertices[3] = axes.center - offset_x + offset_y;
        return convex;
    }

    // ---------------------------------------------------------------- 线性图元核
    /**
     *  @brief 规范参数（不夹取；与各图元 `parameter_of` 同一公式）
     */
    ID_FORCEINLINE constexpr float proximity_parameter_of(const proximity_linear_2d& linear, const Position& point) noexcept
    {
        return (point - linear.origin).dot(linear.direction) / linear.direction.length_squared();
    }

    /**
     *  @brief 点的投影参数夹到线性图元的定义域内
     *  @return 夹取后的参数；零长度方向（多边形零长度边）退化到定义域下界
     */
    ID_FORCEINLINE constexpr float proximity_clamped_parameter(const proximity_linear_2d& linear, const Position& point) noexcept
    {
        const float length_sq = linear.direction.length_squared();
        if (!(length_sq > 0.0f))
        {
            return linear.t_min;
        }
        return clamp((point - linear.origin).dot(linear.direction) / length_sq, linear.t_min, linear.t_max);
    }

    /**
     *  @brief 候选：固定 A 的参数为 `t`（把 A(t) 投到 B）
     *  @note 参数为无穷（无界侧面）时不产生候选
     */
    ID_FORCEINLINE constexpr void proximity_offer_parameter_a(ProximityResult& best, const proximity_linear_2d& linear_a, const proximity_linear_2d& linear_b, float t) noexcept
    {
        if (!::ID::Math::Detail::geo_scalar_is_finite(t))
        {
            return;
        }
        const Position point_a = linear_a.origin + linear_a.direction * t;
        const Position point_b = linear_b.origin + linear_b.direction * proximity_clamped_parameter(linear_b, point_a);
        proximity_offer_pair(best, point_a, point_b);
    }

    /**
     *  @brief 候选：固定 B 的参数为 `s`（把 B(s) 投到 A）
     *  @note 参数为无穷（无界侧面）时不产生候选
     */
    ID_FORCEINLINE constexpr void proximity_offer_parameter_b(ProximityResult& best, const proximity_linear_2d& linear_a, const proximity_linear_2d& linear_b, float s) noexcept
    {
        if (!::ID::Math::Detail::geo_scalar_is_finite(s))
        {
            return;
        }
        const Position point_b = linear_b.origin + linear_b.direction * s;
        const Position point_a = linear_a.origin + linear_a.direction * proximity_clamped_parameter(linear_a, point_b);
        proximity_offer_pair(best, point_a, point_b);
    }

    /**
     *  @brief 两个线性图元（含参数定义域）之间的最近点对
     *  @return 见证对；两侧 `parameter_*` 留 NaN，由调用方按获胜见证点用 `proximity_parameter_of` 填
     *  @note 候选按固定顺序枚举：A 的下界、A 的上界、B 的下界、B 的上界，两侧都无界时再取 A / B 原点投影
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_linear_linear(const proximity_linear_2d& linear_a, const proximity_linear_2d& linear_b) noexcept
    {
        const float cross_directions = linear_a.direction.x() * linear_b.direction.y() - linear_a.direction.y() * linear_b.direction.x();
        const float length_product = sqrt(linear_a.direction.length_squared()) * sqrt(linear_b.direction.length_squared());
        if (abs(cross_directions) > kGeometryRelativeEpsilon * length_product)
        {
            const Vec2 offset = linear_b.origin - linear_a.origin;
            const float t = (offset.x() * linear_b.direction.y() - offset.y() * linear_b.direction.x()) / cross_directions;
            const float s = (offset.x() * linear_a.direction.y() - offset.y() * linear_a.direction.x()) / cross_directions;
            if (t >= linear_a.t_min && t <= linear_a.t_max && s >= linear_b.t_min && s <= linear_b.t_max)
            {
                const Position intersection = linear_a.origin + linear_a.direction * t;
                return proximity_make(intersection, intersection);
            }
        }

        ProximityResult best = proximity_best_initial();
        proximity_offer_parameter_a(best, linear_a, linear_b, linear_a.t_min);
        proximity_offer_parameter_a(best, linear_a, linear_b, linear_a.t_max);
        proximity_offer_parameter_b(best, linear_a, linear_b, linear_b.t_min);
        proximity_offer_parameter_b(best, linear_a, linear_b, linear_b.t_max);
        if (!::ID::Math::Detail::geo_scalar_is_finite(linear_a.t_min) && !::ID::Math::Detail::geo_scalar_is_finite(linear_a.t_max)
            && !::ID::Math::Detail::geo_scalar_is_finite(linear_b.t_min) && !::ID::Math::Detail::geo_scalar_is_finite(linear_b.t_max))
        {
            // 两条直线都无界（参数域上界下界都是无穷）：平行情形下取两侧原点互投，保证有确定性候选
            proximity_offer_parameter_a(best, linear_a, linear_b, 0.0f);
            proximity_offer_parameter_b(best, linear_a, linear_b, 0.0f);
        }
        return best;
    }

    /**
     *  @brief 线性图元与顶点视图各条边（下标升序）之间的最近点对
     *  @param linear 线性图元（作为结果 A 侧）
     *  @param view 顶点视图（闭合环，`count >= 3`）
     *  @note 每条边以「起点 + 边向量 + `[0, 1]`」直接进入线性核，不构造临时 `Segment` 对象；距离降到 0 时提前结束
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_linear_view_edges(const proximity_linear_2d& linear, const proximity_vertex_view_2d& view) noexcept
    {
        ProximityResult best = proximity_best_initial();
        const std::size_t count = view.count;
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::size_t next = (i + 1 == count) ? 0 : i + 1;
            const proximity_linear_2d edge{ view.data[i], view.data[next] - view.data[i], 0.0f, 1.0f };
            proximity_merge(best, proximity_linear_linear(linear, edge));
            if (best.distance_squared == 0.0f)
            {
                break;
            }
        }
        return best;
    }

    /**
     *  @brief 两个顶点视图（闭合环）之间的边对最近点对
     *  @note 按 A 边下标升序、B 边下标升序扫描；距离降到 0 时提前结束。复杂度 O(n·m)
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_view_view_edges(const proximity_vertex_view_2d& view_a, const proximity_vertex_view_2d& view_b) noexcept
    {
        ProximityResult best = proximity_best_initial();
        const std::size_t count_a = view_a.count;
        for (std::size_t i = 0; i < count_a; ++i)
        {
            const std::size_t next_a = (i + 1 == count_a) ? 0 : i + 1;
            const proximity_linear_2d edge_a{ view_a.data[i], view_a.data[next_a] - view_a.data[i], 0.0f, 1.0f };
            const std::size_t count_b = view_b.count;
            for (std::size_t j = 0; j < count_b; ++j)
            {
                const std::size_t next_b = (j + 1 == count_b) ? 0 : j + 1;
                const proximity_linear_2d edge_b{ view_b.data[j], view_b.data[next_b] - view_b.data[j], 0.0f, 1.0f };
                proximity_merge(best, proximity_linear_linear(edge_a, edge_b));
                if (best.distance_squared == 0.0f)
                {
                    return best;
                }
            }
        }
        return best;
    }

    /**
     *  @brief 顶点视图上按升序找第一个落在另一图元内的顶点（`contains`，含其容差）
     *  @param vertices 被扫描的顶点视图
     *  @param other 另一图元（`Triangle` / `AABB` / `OBB` / `Polygon`，`contains` 由 ADL 找到）
     *  @param out 命中时写入「两侧见证为该顶点」的零距离结果
     *  @return 命中返回 `true`
     */
    template <typename PrimitiveType>
    ID_FORCEINLINE constexpr bool proximity_first_vertex_inside(const proximity_vertex_view_2d& vertices, const PrimitiveType& other, ProximityResult& out) noexcept
    {
        for (std::size_t i = 0; i < vertices.count; ++i)
        {
            const Position& vertex = vertices.data[i];
            if (contains(other, vertex))
            {
                out = proximity_make(vertex, vertex);
                return true;
            }
        }
        return false;
    }

    // ---------------------------------------------------------------- 各图元对的核
    /**
     *  @brief 线性图元 × 线性图元对（两侧规范参数按获胜见证点填）
     */
    template <typename PrimitiveA, typename PrimitiveB>
    ID_FORCEINLINE constexpr ProximityResult proximity_linear_pair(const PrimitiveA& primitive_a, const PrimitiveB& primitive_b) noexcept
    {
        if (is_degenerate(primitive_a) || is_degenerate(primitive_b))
        {
            return proximity_invalid();
        }
        const proximity_linear_2d linear_a = proximity_extract(primitive_a);
        const proximity_linear_2d linear_b = proximity_extract(primitive_b);
        ProximityResult result = proximity_linear_linear(linear_a, linear_b);
        result.parameter_a = proximity_parameter_of(linear_a, result.point_a);
        result.parameter_b = proximity_parameter_of(linear_b, result.point_b);
        return result;
    }

    /**
     *  @brief 候选：固定 A 的参数 `t`，把 A(t) 投到 B（两线段参数域都是常量 `[0, 1]` 的版本）
     *  @param best 见证累加器（严格更小时替换）
     *  @param length_sq_b B 方向的模平方（调用方已判非退化，故严格为正，不再走零长度保护分支）
     *  @note 与 `proximity_offer_parameter_a` 逐式相同，只是把常量参数域 `[0, 1]` 写死、把已经算过的
     *        `length_sq_b` 传进来（不再每次重算 `direction.length_squared()`）
     */
    ID_FORCEINLINE constexpr void proximity_offer_segment_point_a(ProximityResult& best, const Position& origin_a,
                                                                  const Vec2& direction_a, const Position& origin_b,
                                                                  const Vec2& direction_b, float length_sq_b,
                                                                  float t) noexcept
    {
        const Position point_a = origin_a + direction_a * t;
        const float projection = (point_a - origin_b).dot(direction_b) / length_sq_b;
        const float clamped = clamp(projection, 0.0f, 1.0f);
        const Position point_b = origin_b + direction_b * clamped;
        proximity_offer_pair(best, point_a, point_b);
    }

    /**
     *  @brief 候选：固定 B 的参数 `s`，把 B(s) 投到 A（两线段参数域都是常量 `[0, 1]` 的版本）
     */
    ID_FORCEINLINE constexpr void proximity_offer_segment_point_b(ProximityResult& best, const Position& origin_a,
                                                                  const Vec2& direction_a, float length_sq_a,
                                                                  const Position& origin_b, const Vec2& direction_b,
                                                                  float s) noexcept
    {
        const Position point_b = origin_b + direction_b * s;
        const float projection = (point_b - origin_a).dot(direction_a) / length_sq_a;
        const float clamped = clamp(projection, 0.0f, 1.0f);
        const Position point_a = origin_a + direction_a * clamped;
        proximity_offer_pair(best, point_a, point_b);
    }

    /**
     *  @brief 两个 `Segment` 之间的最近点对（专用直线核）
     *  @param segment_a / segment_b 两条线段（任意表示）
     *  @return 与 `proximity_linear_pair` 逐位相同的见证对与参数；退化或非有限输入返回五字段 NaN
     *  @note 判据与候选枚举顺序（A 的下界、A 的上界、B 的下界、B 的上界，严格更小才替换）都与通用
     *        路径相同，省掉的只是参数域恒为 `[0, 1]` 时通用路径的多余工作：
     *        - 方向只提取一次，退化判据（两端点/起点与方向有限 + 方向模平方）与后续点积共用；
     *        - 两条方向模平方各算一次，供投影夹取与参数回填共用；
     *        - 平行判据 `|cross| <= eps * |d_a| * |d_b|` 在 `cross` 恰为 `±0` 时必定不成立
     *          （右侧非负或 NaN），此时跳过两次开方；
     *        - 参数域是常量，不再有 `t_min` / `t_max` 传参与“两侧都无界”分支
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult proximity_segment_segment_2d(const Segment<DataStructureA>& segment_a,
                                                                         const Segment<DataStructureB>& segment_b) noexcept
    {
        const Position origin_a = origin_of(segment_a);
        const Vec2 direction_a = direction_of(segment_a);
        const Position origin_b = origin_of(segment_b);
        const Vec2 direction_b = direction_of(segment_b);
        const float length_sq_a = direction_a.length_squared();
        const float length_sq_b = direction_b.length_squared();

        // 与 `is_degenerate(Segment)` 同式：TwoPoints 判两个端点有限，PointAndVector 判起点与方向有限
        // （TwoPoints 不额外判派生出的方向：两端点有限而 `end - start` 溢出为 Inf 时原判据仍判非退化）
        bool finite_inputs = false;
        if constexpr (DataStructureA == SegmentDataStructure::TwoPoints)
        {
            finite_inputs = ::ID::Math::Detail::geo_all_finite(segment_a.start, segment_a.end);
        }
        else
        {
            finite_inputs = ::ID::Math::Detail::geo_all_finite(segment_a.start, segment_a.direction);
        }
        if constexpr (DataStructureB == SegmentDataStructure::TwoPoints)
        {
            finite_inputs = static_cast<bool>(finite_inputs & ::ID::Math::Detail::geo_all_finite(segment_b.start, segment_b.end));
        }
        else
        {
            finite_inputs = static_cast<bool>(finite_inputs & ::ID::Math::Detail::geo_all_finite(segment_b.start, segment_b.direction));
        }

        if (!static_cast<bool>(finite_inputs & (length_sq_a > kGeometryZeroToleranceSquared)
                               & (length_sq_b > kGeometryZeroToleranceSquared)))
        {
            return proximity_invalid();
        }

        const float cross_directions = direction_a.x() * direction_b.y() - direction_a.y() * direction_b.x();
        if (cross_directions != 0.0f)
        {
            const float length_product = sqrt(length_sq_a) * sqrt(length_sq_b);
            if (abs(cross_directions) > kGeometryRelativeEpsilon * length_product)
            {
                const Vec2 offset = origin_b - origin_a;
                const float t = (offset.x() * direction_b.y() - offset.y() * direction_b.x()) / cross_directions;
                const float s = (offset.x() * direction_a.y() - offset.y() * direction_a.x()) / cross_directions;
                if (t >= 0.0f && t <= 1.0f && s >= 0.0f && s <= 1.0f)
                {
                    const Position intersection = origin_a + direction_a * t;
                    ProximityResult result = proximity_make(intersection, intersection);
                    result.parameter_a = (result.point_a - origin_a).dot(direction_a) / length_sq_a;
                    result.parameter_b = (result.point_b - origin_b).dot(direction_b) / length_sq_b;
                    return result;
                }
            }
        }

        ProximityResult best = proximity_best_initial();
        proximity_offer_segment_point_a(best, origin_a, direction_a, origin_b, direction_b, length_sq_b, 0.0f);
        proximity_offer_segment_point_a(best, origin_a, direction_a, origin_b, direction_b, length_sq_b, 1.0f);
        proximity_offer_segment_point_b(best, origin_a, direction_a, length_sq_a, origin_b, direction_b, 0.0f);
        proximity_offer_segment_point_b(best, origin_a, direction_a, length_sq_a, origin_b, direction_b, 1.0f);
        best.parameter_a = (best.point_a - origin_a).dot(direction_a) / length_sq_a;
        best.parameter_b = (best.point_b - origin_b).dot(direction_b) / length_sq_b;
        return best;
    }

    /**
     *  @brief 线性图元 × 有界形状（`Triangle` / `AABB` / `OBB` / `Polygon`）对
     *  @note 线性图元的规范原点落在形状内（`contains`）时取原点并早退；否则按边下标升序扫描边对
     */
    template <typename LinearType, typename ShapeType>
    ID_FORCEINLINE constexpr ProximityResult proximity_linear_shape_pair(const LinearType& linear_primitive, const ShapeType& shape) noexcept
    {
        if (is_degenerate(linear_primitive) || is_degenerate(shape))
        {
            return proximity_invalid();
        }
        const proximity_linear_2d linear = proximity_extract(linear_primitive);
        ProximityResult result{};
        if (contains(shape, linear.origin))
        {
            result = proximity_make(linear.origin, linear.origin);
        }
        else if constexpr (std::is_same_v<std::remove_cvref_t<ShapeType>, Polygon>)
        {
            result = proximity_linear_view_edges(linear, proximity_view_of(shape));
        }
        else
        {
            const proximity_convex_2d convex = proximity_extract_convex(shape);
            result = proximity_linear_view_edges(linear, proximity_view_of(convex));
        }
        result.parameter_a = proximity_parameter_of(linear, result.point_a);
        return result;
    }

    /**
     *  @brief 有界形状（`Triangle` / `AABB` / `OBB`）× 圆对
     *  @note 圆心在形状内（`contains`）时取圆心；否则取形状上离圆心最近点 `q`，`|q - center| <= radius`
     *        时取 `q`；否则取圆边界上朝 `q` 的点
     */
    template <typename ShapeType>
    ID_FORCEINLINE constexpr ProximityResult proximity_shape_circle_pair(const ShapeType& shape, const Circle& circle) noexcept
    {
        if (is_degenerate(shape) || is_degenerate(circle))
        {
            return proximity_invalid();
        }
        if (contains(shape, circle.center))
        {
            return proximity_make(circle.center, circle.center);
        }
        const Position nearest = closest_point(shape, circle.center);
        const Vec2 offset = nearest - circle.center;
        const float distance_sq = offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, circle.radius * circle.radius))
        {
            return proximity_make(nearest, nearest);
        }
        const float center_distance = sqrt(distance_sq);
        return proximity_make(nearest, circle.center + offset * (circle.radius / center_distance));
    }

    /**
     *  @brief 线性图元 × 圆（填充圆盘）对
     *  @note 取线性图元上离圆心最近点 `q`（投影参数夹到定义域）：`|q - center| <= radius` 时两图元重叠、
     *        见证取 `q`（它同时在直线上与圆盘内）；否则 B 侧见证取圆边界上朝 `q` 的点
     */
    template <typename LinearType>
    ID_FORCEINLINE constexpr ProximityResult proximity_linear_circle_pair(const LinearType& linear_primitive, const Circle& circle) noexcept
    {
        if (is_degenerate(linear_primitive) || is_degenerate(circle))
        {
            return proximity_invalid();
        }
        const proximity_linear_2d linear = proximity_extract(linear_primitive);
        const Position nearest = linear.origin + linear.direction * proximity_clamped_parameter(linear, circle.center);
        const Vec2 offset = nearest - circle.center;
        const float distance_sq = offset.length_squared();
        ProximityResult result = proximity_best_initial();
        if (::ID::Math::Detail::less_equal(distance_sq, circle.radius * circle.radius))
        {
            result = proximity_make(nearest, nearest);
        }
        else
        {
            const float center_distance = sqrt(distance_sq);
            result = proximity_make(nearest, circle.center + offset * (circle.radius / center_distance));
        }
        result.parameter_a = proximity_parameter_of(linear, result.point_a);
        return result;
    }

    /**
     *  @brief 多边形 × 圆对（见证顺序为「多边形侧、圆侧」，由公开入口按对序换位）
     *  @note 复用 `PolygonCalcImpl` 的查询：内部点直接得圆心本身，外部点再扫边界最近点
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_polygon_circle_pair(const Polygon& polygon, const Circle& circle) noexcept
    {
        if (is_degenerate(polygon) || is_degenerate(circle))
        {
            return proximity_invalid();
        }
        const ::ID::Math::Detail::PolygonQuery2DResult query = ::ID::Math::Detail::polygon_query_2d(polygon, circle.center, false);
        const Position nearest = query.closest;     // 内部为圆心本身，外部为闭合边界最近点
        const Vec2 offset = nearest - circle.center;
        const float distance_sq = offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, circle.radius * circle.radius))
        {
            return proximity_make(nearest, nearest);
        }
        const float center_distance = sqrt(distance_sq);
        return proximity_make(nearest, circle.center + offset * (circle.radius / center_distance));
    }

    /**
     *  @brief 凸多边形 × 凸多边形对
     *  @note 先按顶点下标升序做包含判定（A 的顶点在 B 内、再 B 的顶点在 A 内），否则扫描全部边对
     */
    template <typename ShapeA, typename ShapeB>
    ID_FORCEINLINE constexpr ProximityResult proximity_convex_pair(const ShapeA& shape_a, const ShapeB& shape_b) noexcept
    {
        if (is_degenerate(shape_a) || is_degenerate(shape_b))
        {
            return proximity_invalid();
        }
        const proximity_convex_2d convex_a = proximity_extract_convex(shape_a);
        const proximity_convex_2d convex_b = proximity_extract_convex(shape_b);
        ProximityResult contained{};
        if (proximity_first_vertex_inside(proximity_view_of(convex_a), shape_b, contained))
        {
            return contained;
        }
        if (proximity_first_vertex_inside(proximity_view_of(convex_b), shape_a, contained))
        {
            return contained;
        }
        return proximity_view_view_edges(proximity_view_of(convex_a), proximity_view_of(convex_b));
    }

    /**
     *  @brief 凸多边形 × 多边形对
     */
    template <typename ShapeType>
    ID_FORCEINLINE constexpr ProximityResult proximity_convex_polygon_pair(const ShapeType& shape, const Polygon& polygon) noexcept
    {
        if (is_degenerate(shape) || is_degenerate(polygon))
        {
            return proximity_invalid();
        }
        const proximity_convex_2d convex = proximity_extract_convex(shape);
        ProximityResult contained{};
        if (proximity_first_vertex_inside(proximity_view_of(convex), polygon, contained))
        {
            return contained;
        }
        if (proximity_first_vertex_inside(proximity_view_of(polygon), shape, contained))
        {
            return contained;
        }
        return proximity_view_view_edges(proximity_view_of(convex), proximity_view_of(polygon));
    }

    /**
     *  @brief 多边形 × 多边形对（复杂度 O(n·m)，不分配）
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_polygon_polygon_pair(const Polygon& polygon_a, const Polygon& polygon_b) noexcept
    {
        if (is_degenerate(polygon_a) || is_degenerate(polygon_b))
        {
            return proximity_invalid();
        }
        ProximityResult contained{};
        if (proximity_first_vertex_inside(proximity_view_of(polygon_a), polygon_b, contained))
        {
            return contained;
        }
        if (proximity_first_vertex_inside(proximity_view_of(polygon_b), polygon_a, contained))
        {
            return contained;
        }
        return proximity_view_view_edges(proximity_view_of(polygon_a), proximity_view_of(polygon_b));
    }

    /**
     *  @brief 两 AABB 的最近点对（逐轴解析，不做边对扫描）
     *  @note 逐轴：重叠（含相切）取重叠区间下界并令两侧同坐标；分离取各自朝向对方的边界坐标。
     *        两盒重叠时两侧见证是同一个点（重叠区间的逐轴下界）→ 距离平方为 0
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_aabb_aabb_pair(const AABB<AABBDataStructure::MinMax>& box_a, const AABB<AABBDataStructure::MinMax>& box_b) noexcept
    {
        float coordinate_a[2] = { 0.0f, 0.0f };
        float coordinate_b[2] = { 0.0f, 0.0f };
        for (std::size_t axis = 0; axis < 2; ++axis)
        {
            const float min_a = box_a.min[axis];
            const float max_a = box_a.max[axis];
            const float min_b = box_b.min[axis];
            const float max_b = box_b.max[axis];
            const float overlap_low = max(min_a, min_b);
            const float overlap_high = min(max_a, max_b);
            if (overlap_low <= overlap_high)
            {
                coordinate_a[axis] = overlap_low;
                coordinate_b[axis] = overlap_low;
            }
            else if (max_a < min_b)
            {
                coordinate_a[axis] = max_a;
                coordinate_b[axis] = min_b;
            }
            else
            {
                coordinate_a[axis] = min_a;
                coordinate_b[axis] = max_b;
            }
        }
        return proximity_make(Position{ coordinate_a[0], coordinate_a[1] }, Position{ coordinate_b[0], coordinate_b[1] });
    }

    /**
     *  @brief 两圆（填充圆盘）的最近点对（解析式）
     *  @note 圆心逐位重合取 A 圆心；B 圆心在 A 内取 B 圆心、A 圆心在 B 内取 A 圆心、相交取 A 边界上朝
     *        B 圆心的点；相离取两圆边界上相向的两个点
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_circle_circle_pair(const Circle& circle_a, const Circle& circle_b) noexcept
    {
        if (is_degenerate(circle_a) || is_degenerate(circle_b))
        {
            return proximity_invalid();
        }
        const Vec2 offset = circle_b.center - circle_a.center;
        const float center_distance_sq = offset.length_squared();
        if (!(center_distance_sq > 0.0f))
        {
            return proximity_make(circle_a.center, circle_a.center);
        }
        const float center_distance = sqrt(center_distance_sq);
        if (::ID::Math::Detail::less_equal(center_distance, circle_a.radius))
        {
            return proximity_make(circle_b.center, circle_b.center);
        }
        if (::ID::Math::Detail::less_equal(center_distance, circle_b.radius))
        {
            return proximity_make(circle_a.center, circle_a.center);
        }
        const Position point_a = circle_a.center + offset * (circle_a.radius / center_distance);
        if (::ID::Math::Detail::less_equal(center_distance, circle_a.radius + circle_b.radius))
        {
            return proximity_make(point_a, point_a);
        }
        const Position point_b = circle_b.center - offset * (circle_b.radius / center_distance);
        return proximity_make(point_a, point_b);
    }
} // namespace ID::Math::Geometry2D::Detail

namespace ID::Math::Geometry2D
{
    // ---------------------------------------------------------------- 线性 × 线性
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        return Detail::proximity_linear_pair(line_a, line_b);
    }

    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        return closest_points(line_a, line_b).distance_squared;
    }

    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        return sqrt(distance_squared(line_a, line_b));
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        return Detail::proximity_linear_pair(line, ray);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        return closest_points(line, ray).distance_squared;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        return sqrt(distance_squared(line, ray));
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        return Detail::proximity_linear_pair(line, segment);
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        return closest_points(line, segment).distance_squared;
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        return sqrt(distance_squared(line, segment));
    }

    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        return Detail::proximity_linear_pair(ray_a, ray_b);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        return closest_points(ray_a, ray_b).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        return sqrt(distance_squared(ray_a, ray_b));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        return Detail::proximity_linear_pair(ray, segment);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        return closest_points(ray, segment).distance_squared;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        return sqrt(distance_squared(ray, segment));
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        return Detail::proximity_segment_segment_2d(segment_a, segment_b);
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        return closest_points(segment_a, segment_b).distance_squared;
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        return sqrt(distance_squared(segment_a, segment_b));
    }

    // ---------------------------------------------------------------- 线性 × 三角形
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept
    {
        return Detail::proximity_linear_shape_pair(line, triangle);
    }

    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept
    {
        return closest_points(line, triangle).distance_squared;
    }

    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept
    {
        return sqrt(distance_squared(line, triangle));
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept
    {
        return Detail::proximity_linear_shape_pair(ray, triangle);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept
    {
        return closest_points(ray, triangle).distance_squared;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept
    {
        return sqrt(distance_squared(ray, triangle));
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept
    {
        return Detail::proximity_linear_shape_pair(segment, triangle);
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept
    {
        return closest_points(segment, triangle).distance_squared;
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept
    {
        return sqrt(distance_squared(segment, triangle));
    }

    // ---------------------------------------------------------------- 线性 × AABB
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept
    {
        return Detail::proximity_linear_shape_pair(line, box);
    }

    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept
    {
        return closest_points(line, box).distance_squared;
    }

    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept
    {
        return sqrt(distance_squared(line, box));
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const AABB<DataStructure>& box) noexcept
    {
        return Detail::proximity_linear_shape_pair(ray, box);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const AABB<DataStructure>& box) noexcept
    {
        return closest_points(ray, box).distance_squared;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const AABB<DataStructure>& box) noexcept
    {
        return sqrt(distance_squared(ray, box));
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept
    {
        return Detail::proximity_linear_shape_pair(segment, box);
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept
    {
        return closest_points(segment, box).distance_squared;
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept
    {
        return sqrt(distance_squared(segment, box));
    }

    // ---------------------------------------------------------------- 线性 × OBB
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept
    {
        return Detail::proximity_linear_shape_pair(line, obb);
    }

    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept
    {
        return closest_points(line, obb).distance_squared;
    }

    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept
    {
        return sqrt(distance_squared(line, obb));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const OBB<DataStructure>& obb) noexcept
    {
        return Detail::proximity_linear_shape_pair(ray, obb);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const OBB<DataStructure>& obb) noexcept
    {
        return closest_points(ray, obb).distance_squared;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const OBB<DataStructure>& obb) noexcept
    {
        return sqrt(distance_squared(ray, obb));
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept
    {
        return Detail::proximity_linear_shape_pair(segment, obb);
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept
    {
        return closest_points(segment, obb).distance_squared;
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept
    {
        return sqrt(distance_squared(segment, obb));
    }

    // ---------------------------------------------------------------- 线性 × 圆
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Circle& circle) noexcept
    {
        return Detail::proximity_linear_circle_pair(line, circle);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Circle& circle) noexcept
    {
        return closest_points(line, circle).distance_squared;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Circle& circle) noexcept
    {
        return sqrt(distance_squared(line, circle));
    }

    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Circle& circle) noexcept
    {
        return Detail::proximity_linear_circle_pair(ray, circle);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Circle& circle) noexcept
    {
        return closest_points(ray, circle).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Circle& circle) noexcept
    {
        return sqrt(distance_squared(ray, circle));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructure>& segment, const Circle& circle) noexcept
    {
        return Detail::proximity_linear_circle_pair(segment, circle);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Circle& circle) noexcept
    {
        return closest_points(segment, circle).distance_squared;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Circle& circle) noexcept
    {
        return sqrt(distance_squared(segment, circle));
    }

    // ---------------------------------------------------------------- 线性 × 多边形
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Polygon& polygon) noexcept
    {
        return Detail::proximity_linear_shape_pair(line, polygon);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Polygon& polygon) noexcept
    {
        return closest_points(line, polygon).distance_squared;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Polygon& polygon) noexcept
    {
        return sqrt(distance_squared(line, polygon));
    }

    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Polygon& polygon) noexcept
    {
        return Detail::proximity_linear_shape_pair(ray, polygon);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Polygon& polygon) noexcept
    {
        return closest_points(ray, polygon).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Polygon& polygon) noexcept
    {
        return sqrt(distance_squared(ray, polygon));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructure>& segment, const Polygon& polygon) noexcept
    {
        return Detail::proximity_linear_shape_pair(segment, polygon);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Polygon& polygon) noexcept
    {
        return closest_points(segment, polygon).distance_squared;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Polygon& polygon) noexcept
    {
        return sqrt(distance_squared(segment, polygon));
    }

    // ---------------------------------------------------------------- 三角形 × 三角形
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept
    {
        return Detail::proximity_convex_pair(triangle_a, triangle_b);
    }

    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept
    {
        return closest_points(triangle_a, triangle_b).distance_squared;
    }

    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept
    {
        return sqrt(distance_squared(triangle_a, triangle_b));
    }

    // ---------------------------------------------------------------- 三角形 × AABB / OBB
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept
    {
        return Detail::proximity_convex_pair(triangle, box);
    }

    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept
    {
        return closest_points(triangle, box).distance_squared;
    }

    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept
    {
        return sqrt(distance_squared(triangle, box));
    }

    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept
    {
        return Detail::proximity_convex_pair(triangle, obb);
    }

    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept
    {
        return closest_points(triangle, obb).distance_squared;
    }

    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept
    {
        return sqrt(distance_squared(triangle, obb));
    }

    // ---------------------------------------------------------------- 三角形 × 圆 / 多边形
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructure>& triangle, const Circle& circle) noexcept
    {
        return Detail::proximity_shape_circle_pair(triangle, circle);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Circle& circle) noexcept
    {
        return closest_points(triangle, circle).distance_squared;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Circle& circle) noexcept
    {
        return sqrt(distance_squared(triangle, circle));
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructure>& triangle, const Polygon& polygon) noexcept
    {
        return Detail::proximity_convex_polygon_pair(triangle, polygon);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Polygon& polygon) noexcept
    {
        return closest_points(triangle, polygon).distance_squared;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Polygon& polygon) noexcept
    {
        return sqrt(distance_squared(triangle, polygon));
    }

    // ---------------------------------------------------------------- AABB × AABB
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        if (is_degenerate(box_a) || is_degenerate(box_b))
        {
            return Detail::proximity_invalid();
        }
        return Detail::proximity_aabb_aabb_pair(bounds_of(box_a), bounds_of(box_b));
    }

    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        return closest_points(box_a, box_b).distance_squared;
    }

    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        return sqrt(distance_squared(box_a, box_b));
    }

    // ---------------------------------------------------------------- AABB × OBB
    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept
    {
        return Detail::proximity_convex_pair(box, obb);
    }

    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept
    {
        return closest_points(box, obb).distance_squared;
    }

    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept
    {
        return sqrt(distance_squared(box, obb));
    }

    // ---------------------------------------------------------------- AABB × 圆 / 多边形
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructure>& box, const Circle& circle) noexcept
    {
        return Detail::proximity_shape_circle_pair(box, circle);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Circle& circle) noexcept
    {
        return closest_points(box, circle).distance_squared;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Circle& circle) noexcept
    {
        return sqrt(distance_squared(box, circle));
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructure>& box, const Polygon& polygon) noexcept
    {
        return Detail::proximity_convex_polygon_pair(box, polygon);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Polygon& polygon) noexcept
    {
        return closest_points(box, polygon).distance_squared;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Polygon& polygon) noexcept
    {
        return sqrt(distance_squared(box, polygon));
    }

    // ---------------------------------------------------------------- OBB × OBB
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept
    {
        return Detail::proximity_convex_pair(obb_a, obb_b);
    }

    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept
    {
        return closest_points(obb_a, obb_b).distance_squared;
    }

    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept
    {
        return sqrt(distance_squared(obb_a, obb_b));
    }

    // ---------------------------------------------------------------- OBB × 圆 / 多边形
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructure>& obb, const Circle& circle) noexcept
    {
        return Detail::proximity_shape_circle_pair(obb, circle);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Circle& circle) noexcept
    {
        return closest_points(obb, circle).distance_squared;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Circle& circle) noexcept
    {
        return sqrt(distance_squared(obb, circle));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructure>& obb, const Polygon& polygon) noexcept
    {
        return Detail::proximity_convex_polygon_pair(obb, polygon);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Polygon& polygon) noexcept
    {
        return closest_points(obb, polygon).distance_squared;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Polygon& polygon) noexcept
    {
        return sqrt(distance_squared(obb, polygon));
    }

    // ---------------------------------------------------------------- 圆 × 圆
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Circle& circle_a, const Circle& circle_b) noexcept
    {
        return Detail::proximity_circle_circle_pair(circle_a, circle_b);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Circle& circle_a, const Circle& circle_b) noexcept
    {
        return closest_points(circle_a, circle_b).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Circle& circle_a, const Circle& circle_b) noexcept
    {
        return sqrt(distance_squared(circle_a, circle_b));
    }

    // ---------------------------------------------------------------- 圆 × 多边形
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Circle& circle, const Polygon& polygon) noexcept
    {
        return Detail::proximity_swapped(Detail::proximity_polygon_circle_pair(polygon, circle));
    }

    ID_FORCEINLINE constexpr float distance_squared(const Circle& circle, const Polygon& polygon) noexcept
    {
        return Detail::proximity_polygon_circle_pair(polygon, circle).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Circle& circle, const Polygon& polygon) noexcept
    {
        return sqrt(distance_squared(circle, polygon));
    }

    // ---------------------------------------------------------------- 多边形 × 多边形
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Polygon& polygon_a, const Polygon& polygon_b) noexcept
    {
        return Detail::proximity_polygon_polygon_pair(polygon_a, polygon_b);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Polygon& polygon_a, const Polygon& polygon_b) noexcept
    {
        return closest_points(polygon_a, polygon_b).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Polygon& polygon_a, const Polygon& polygon_b) noexcept
    {
        return sqrt(distance_squared(polygon_a, polygon_b));
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D::Detail
{
    /**
     *  @brief 3D 线性图元（`Line` / `Ray` / `Segment`）的统一内部视图
     *  @note `origin` / `direction` 与 `origin_of` / `direction_of` 同源；`t_min` / `t_max` 是规范参数
     *        定义域（直线 `(-∞, +∞)`、射线 `[0, +∞)`、线段 `[0, 1]`）；`direction` 不要求单位长度
     */
    struct proximity_linear_3d
    {
        Position origin;
        Vec3     direction;
        float    t_min;
        float    t_max;
    };

    /**
     *  @brief 凸区域（`Triangle` 的 3 个顶点 / 盒的 8 个角点）的顶点 + 边表视图
     *  @note 盒的角点下标位序：bit0 = x、bit1 = y、bit2 = z（0 = 最小侧、1 = 最大侧）；边表固定为
     *        先 x 向 4 条（0-1、2-3、4-5、6-7）、再 y 向 4 条（0-2、1-3、4-6、5-7）、最后 z 向 4 条
     *        （0-4、1-5、2-6、3-7）
     */
    struct proximity_convex_3d
    {
        Position        vertices[8];
        std::uint8_t    edges[12][2];
        std::size_t     vertex_count;
        std::size_t     edge_count;
    };

    /**
     *  @brief 盒的局部标架：中心 + 三条正交单位轴 + 半尺寸（`AABB` 的三轴是单位坐标轴）
     *  @note `OBB` 的朝向四元数只在 `proximity_extract_frame` 里经 `Detail::obb3_axes` 转换一次，
     *        后续顶点 / 边展开、包含判定与最近点查都复用同一份标架，不在循环里重复 `convert_structure`
     */
    struct proximity_box_frame_3d
    {
        Position    center;
        Vec3        axis[3];
        Vec3        half_extent;
    };

    /**
     *  @brief 平面 × 凸区域的见证：共同点，或平面侧点 + 区域侧点
     */
    struct proximity_plane_hit_3d
    {
        Position plane_point;
        Position shape_point;
    };

    /**
     *  @brief 盒的 12 条边（角点下标对）：先 x 向 4 条（0-1、2-3、4-5、6-7）、再 y 向 4 条（0-2、1-3、4-6、5-7）、
     *         最后 z 向 4 条（0-4、1-5、2-6、3-7）
     */
    inline constexpr std::uint8_t kBoxEdgeTable[12][2]{
        { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 },
        { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 },
        { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 },
    };

    ID_FORCEINLINE constexpr float proximity_nan() noexcept
    {
        return std::numeric_limits<float>::quiet_NaN();
    }

    /**
     *  @brief 退化 / 非有限输入的统一失败结果（五个字段全为 NaN）
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_invalid() noexcept
    {
        const float nan_value = proximity_nan();
        return ProximityResult{ Position{ nan_value, nan_value, nan_value }, Position{ nan_value, nan_value, nan_value }, nan_value, nan_value, nan_value };
    }

    /**
     *  @brief 由两侧见证点构造结果：`distance_squared` 由见证点算出，两侧参数留 NaN 给调用方填
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_make(const Position& point_a, const Position& point_b) noexcept
    {
        const float nan_value = proximity_nan();
        return ProximityResult{ point_a, point_b, (point_b - point_a).length_squared(), nan_value, nan_value };
    }

    /**
     *  @brief 见证累加器初值：距离平方为 `+∞`，任何有限候选都会替换它
     */
    ID_FORCEINLINE constexpr ProximityResult proximity_best_initial() noexcept
    {
        const float nan_value = proximity_nan();
        return ProximityResult{ Position{}, Position{}, std::numeric_limits<float>::infinity(), nan_value, nan_value };
    }

    /**
     *  @brief 提交一个候选见证对：严格更小时替换，并列时保留先枚举到的候选
     */
    ID_FORCEINLINE constexpr void proximity_offer_pair(ProximityResult& best, const Position& point_a, const Position& point_b) noexcept
    {
        const float candidate = (point_b - point_a).length_squared();
        if (candidate == candidate && candidate < best.distance_squared)
        {
            best.point_a = point_a;
            best.point_b = point_b;
            best.distance_squared = candidate;
        }
    }

    /**
     *  @brief 合并一个已成型的候选结果：同样只在严格更小时替换（并列保留先枚举到的）
     */
    ID_FORCEINLINE constexpr void proximity_merge(ProximityResult& best, const ProximityResult& candidate) noexcept
    {
        if (candidate.distance_squared == candidate.distance_squared && candidate.distance_squared < best.distance_squared)
        {
            best = candidate;
        }
    }

    // ---------------------------------------------------------------- 3D 图元视图提取
    /**
     *  @brief 线性图元视图提取：参数定义域与各图元 `point_at` / `parameter_of` 的规范参数一致
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_linear_3d proximity_extract(const Line<DataStructure>& line) noexcept
    {
        return proximity_linear_3d{ origin_of(line), direction_of(line), -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity() };
    }

    ID_FORCEINLINE constexpr proximity_linear_3d proximity_extract(const Ray& ray) noexcept
    {
        return proximity_linear_3d{ origin_of(ray), direction_of(ray), 0.0f, std::numeric_limits<float>::infinity() };
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_linear_3d proximity_extract(const Segment<DataStructure>& segment) noexcept
    {
        return proximity_linear_3d{ origin_of(segment), direction_of(segment), 0.0f, 1.0f };
    }

    /**
     *  @brief 盒的局部标架提取（`AABB` 换算到 `MinMax` 后取中心与半尺寸，`OBB` 取中心、局部轴与半尺寸）
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_box_frame_3d proximity_extract_frame(const AABB<DataStructure>& box) noexcept
    {
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        const Vec3 half_extent_value = (bounds.max - bounds.min) * 0.5f;
        return proximity_box_frame_3d{ bounds.min + half_extent_value,
                                       { Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } },
                                       half_extent_value };
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_box_frame_3d proximity_extract_frame(const OBB<DataStructure>& obb) noexcept
    {
        proximity_box_frame_3d frame{};
        frame.center = obb.center;
        ::ID::Math::Detail::obb3_axes(obb, frame.axis[0], frame.axis[1], frame.axis[2]);
        frame.half_extent = obb.half_extent;
        return frame;
    }

    /**
     *  @brief 世界 / 局部位移互换：局部坐标是位移在三条局部轴上的投影
     */
    ID_FORCEINLINE constexpr Vec3 proximity_box_to_local(const proximity_box_frame_3d& frame, const Vec3& displacement) noexcept
    {
        return Vec3{ displacement.dot(frame.axis[0]), displacement.dot(frame.axis[1]), displacement.dot(frame.axis[2]) };
    }

    /**
     *  @brief 局部坐标还原为世界点：`center + Σ local_i * axis_i`
     */
    ID_FORCEINLINE constexpr Position proximity_box_point(const proximity_box_frame_3d& frame, const Vec3& local) noexcept
    {
        return frame.center + frame.axis[0] * local[0] + frame.axis[1] * local[1] + frame.axis[2] * local[2];
    }

    /**
     *  @brief 三角形（3 顶点 3 边）的顶点 + 边表视图
     */
    template <TriangleDataStructure DataStructure>
    constexpr proximity_convex_3d proximity_extract_convex(const Triangle<DataStructure>& triangle) noexcept
    {
        proximity_convex_3d convex{};
        convex.vertex_count = 3;
        convex.edge_count = 3;
        convex.vertices[0] = triangle.vertex_a;
        if constexpr (DataStructure == TriangleDataStructure::ThreePoints)
        {
            convex.vertices[1] = triangle.vertex_b;
            convex.vertices[2] = triangle.vertex_c;
        }
        else
        {
            convex.vertices[1] = triangle.vertex_a + triangle.edge_ab;
            convex.vertices[2] = triangle.vertex_a + triangle.edge_ac;
        }
        convex.edges[0][0] = 0;
        convex.edges[0][1] = 1;
        convex.edges[1][0] = 1;
        convex.edges[1][1] = 2;
        convex.edges[2][0] = 2;
        convex.edges[2][1] = 0;
        return convex;
    }

    /**
     *  @brief 盒（8 角点 12 边）的顶点 + 边表视图，顶点与边由已提取的局部标架展开
     */
    constexpr proximity_convex_3d proximity_box_convex(const proximity_box_frame_3d& frame) noexcept
    {
        proximity_convex_3d convex{};
        convex.vertex_count = 8;
        convex.edge_count = 12;
        for (std::size_t index = 0; index < 8; ++index)
        {
            const Vec3 local{ ((index & 1) != 0) ? frame.half_extent[0] : -frame.half_extent[0],
                              ((index & 2) != 0) ? frame.half_extent[1] : -frame.half_extent[1],
                              ((index & 4) != 0) ? frame.half_extent[2] : -frame.half_extent[2] };
            convex.vertices[index] = proximity_box_point(frame, local);
        }
        for (std::size_t edge = 0; edge < 12; ++edge)
        {
            convex.edges[edge][0] = kBoxEdgeTable[edge][0];
            convex.edges[edge][1] = kBoxEdgeTable[edge][1];
        }
        return convex;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_convex_3d proximity_extract_convex(const AABB<DataStructure>& box) noexcept
    {
        return proximity_box_convex(proximity_extract_frame(box));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr proximity_convex_3d proximity_extract_convex(const OBB<DataStructure>& obb) noexcept
    {
        return proximity_box_convex(proximity_extract_frame(obb));
    }

    // ---------------------------------------------------------------- 盒的局部空间辅助
    ID_FORCEINLINE constexpr Vec3 proximity_box_clamp(const Vec3& local, const Vec3& half_extent) noexcept
    {
        return Vec3{ clamp(local[0], -half_extent[0], half_extent[0]),
                     clamp(local[1], -half_extent[1], half_extent[1]),
                     clamp(local[2], -half_extent[2], half_extent[2]) };
    }

    /**
     *  @brief 盒上离给定点最近的点
     *  @note 与 `AABBCalc` / `OBBCalc` 公开的 `closest_point` 同口径：盒内点直接返回 `point` 本身
     *        （逐位相等），否则局部夹取后还原；复用已提取的标架，不再转换朝向
     */
    constexpr Position proximity_box_closest_point(const proximity_box_frame_3d& frame, const Position& point) noexcept
    {
        const Vec3 local = proximity_box_to_local(frame, point - frame.center);
        bool is_inside = true;
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            if (abs(local[axis]) > frame.half_extent[axis])
            {
                is_inside = false;
            }
        }
        if (is_inside)
        {
            return point;
        }
        return proximity_box_point(frame, proximity_box_clamp(local, frame.half_extent));
    }

    /**
     *  @brief 点是否落在盒内（含边界容差）
     *  @param tolerance 已按 `geometry_tolerance(scale)` 尺度化的绝对容差；`scale` 由调用方按公开 `contains`
     *        的同一构成给出（`AABB` 取换算后的 `min` / `max` 与 `point`，`OBB` 走 `Detail::obb3_scale`）
     */
    constexpr bool proximity_box_contains(const proximity_box_frame_3d& frame, const Position& point, float tolerance) noexcept
    {
        const Vec3 local = proximity_box_to_local(frame, point - frame.center);
        bool is_inside = true;
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            if (abs(local[axis]) > frame.half_extent[axis])
            {
                is_inside = false;
            }
        }
        if (is_inside)
        {
            return true;
        }
        const Position nearest = proximity_box_closest_point(frame, point);
        const float distance_sq = (point - nearest).length_squared();
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

    /**
     *  @brief 公开 `contains` 使用的容差尺度来源（与 `AABBCalcImpl` / `OBBCalcImpl` 的构成逐项一致）
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float proximity_box_scale(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        return ::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max, point);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float proximity_box_scale(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        return ::ID::Math::Detail::obb3_scale(obb, point);
    }

    /**
     *  @brief 凸区域访问器：三角形直接转发公开 `contains` / `closest_point`
     */
    template <TriangleDataStructure DataStructure>
    struct proximity_triangle_region
    {
        Triangle<DataStructure> triangle;

        ID_FORCEINLINE constexpr bool contains(const Position& point) const noexcept
        {
            return ::ID::Math::Geometry3D::contains(triangle, point);
        }

        ID_FORCEINLINE constexpr Position closest_point(const Position& point) const noexcept
        {
            return ::ID::Math::Geometry3D::closest_point(triangle, point);
        }

        /**
         *  @brief 复用已求得的最近点 `nearest` 判定点是否在三角形的 `contains` 容差内
         *  @note 与公开 `contains` 同口径：`|point - nearest|² <= geometry_tolerance(scale)²`，
         *        `scale` 由三个顶点与查询点按 `geo_calc_scale` 构成；不再重复一次最近点查询
         */
        ID_FORCEINLINE constexpr bool contains_from_nearest(const Position& point, const Position& nearest) const noexcept
        {
            const float distance_sq = (point - nearest).length_squared();
            const Position vertex_a = ::ID::Math::Detail::triangle3_vertex(triangle, 0);
            const Position vertex_b = ::ID::Math::Detail::triangle3_vertex(triangle, 1);
            const Position vertex_c = ::ID::Math::Detail::triangle3_vertex(triangle, 2);
            const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(vertex_a, vertex_b, vertex_c, point));
            return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
        }
    };

    /**
     *  @brief 凸区域访问器：盒复用已提取的局部标架（包含判定用公开 `contains` 的同一容差尺度，
     *         最近点查与公开 `closest_point` 同口径）
     */
    template <typename BoxType>
    struct proximity_box_region
    {
        BoxType                 box;
        proximity_box_frame_3d  frame;

        ID_FORCEINLINE constexpr bool contains(const Position& point) const noexcept
        {
            return proximity_box_contains(frame, point, geometry_tolerance(proximity_box_scale(box, point)));
        }

        ID_FORCEINLINE constexpr Position closest_point(const Position& point) const noexcept
        {
            return proximity_box_closest_point(frame, point);
        }

        /**
         *  @brief 复用已求得的最近点 `nearest` 判定点是否在盒的 `contains` 容差内
         *  @note 与公开 `contains` 同口径：`|point - nearest|² <= geometry_tolerance(scale)²`，
         *        `scale` 由 `proximity_box_scale` 按公开 `contains` 的同一构成给出；盒内点最近点是自身
         */
        ID_FORCEINLINE constexpr bool contains_from_nearest(const Position& point, const Position& nearest) const noexcept
        {
            const float distance_sq = (point - nearest).length_squared();
            const float tolerance = geometry_tolerance(proximity_box_scale(box, point));
            return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
        }
    };

    template <typename RegionType>
    struct proximity_is_box_region : std::false_type
    {
    };

    template <typename BoxType>
    struct proximity_is_box_region<proximity_box_region<BoxType>> : std::true_type
    {
    };

    // ---------------------------------------------------------------- 线性图元核
    /**
     *  @brief 规范参数（不夹取；与公开 `parameter_of` 同一公式）
     */
    ID_FORCEINLINE constexpr float proximity_parameter_of(const proximity_linear_3d& linear, const Position& point) noexcept
    {
        return (point - linear.origin).dot(linear.direction) / linear.direction.length_squared();
    }

    /**
     *  @brief 点的投影参数夹到线性图元的定义域内
     *  @return 夹取后的参数；零长度方向（盒的零长边）退化到定义域下界
     */
    ID_FORCEINLINE constexpr float proximity_clamped_parameter(const proximity_linear_3d& linear, const Position& point) noexcept
    {
        const float length_sq = linear.direction.length_squared();
        if (!(length_sq > 0.0f))
        {
            return linear.t_min;
        }
        return clamp((point - linear.origin).dot(linear.direction) / length_sq, linear.t_min, linear.t_max);
    }

    /**
     *  @brief 候选：固定 A 的参数为 `t`（把 A(t) 投到 B）
     *  @note 参数为无穷（无界侧面）时不产生候选
     */
    ID_FORCEINLINE constexpr void proximity_offer_parameter_a(ProximityResult& best, const proximity_linear_3d& linear_a, const proximity_linear_3d& linear_b, float t) noexcept
    {
        if (!::ID::Math::Detail::geo_scalar_is_finite(t))
        {
            return;
        }
        const Position point_a = linear_a.origin + linear_a.direction * t;
        const Position point_b = linear_b.origin + linear_b.direction * proximity_clamped_parameter(linear_b, point_a);
        proximity_offer_pair(best, point_a, point_b);
    }

    /**
     *  @brief 候选：固定 B 的参数为 `s`（把 B(s) 投到 A）
     *  @note 参数为无穷（无界侧面）时不产生候选
     */
    ID_FORCEINLINE constexpr void proximity_offer_parameter_b(ProximityResult& best, const proximity_linear_3d& linear_a, const proximity_linear_3d& linear_b, float s) noexcept
    {
        if (!::ID::Math::Detail::geo_scalar_is_finite(s))
        {
            return;
        }
        const Position point_b = linear_b.origin + linear_b.direction * s;
        const Position point_a = linear_a.origin + linear_a.direction * proximity_clamped_parameter(linear_a, point_b);
        proximity_offer_pair(best, point_a, point_b);
    }

    /**
     *  @brief 线性图元可触达位置的尺度（`geometry_tolerance(scale)` 的 scale 口径）
     *  @note 取规范原点与有限参数端点的分量绝对值最大者；方向向量的模长不单独计入（它不是位置坐标）
     */
    constexpr float proximity_linear_scale(const proximity_linear_3d& linear) noexcept
    {
        float scale = ::ID::Math::Detail::geo_calc_scale(linear.origin);
        if (::ID::Math::Detail::geo_scalar_is_finite(linear.t_min))
        {
            const float magnitude = ::ID::Math::Detail::geo_calc_scale(linear.origin + linear.direction * linear.t_min);
            if (magnitude > scale)
            {
                scale = magnitude;
            }
        }
        if (::ID::Math::Detail::geo_scalar_is_finite(linear.t_max))
        {
            const float magnitude = ::ID::Math::Detail::geo_calc_scale(linear.origin + linear.direction * linear.t_max);
            if (magnitude > scale)
            {
                scale = magnitude;
            }
        }
        return scale;
    }

    /**
     *  @brief 线性 × 线性判为相交时统一为同一公共见证点
     *  @return 两侧驻点距离平方不超过 `geometry_tolerance(scale)²` 时返回 `point_a == point_b` 的中点结果
     *          （`distance_squared` 严格为 0）；否则原样返回
     */
    constexpr ProximityResult proximity_linear_unify(ProximityResult result, const proximity_linear_3d& linear_a, const proximity_linear_3d& linear_b) noexcept
    {
        if (result.distance_squared == result.distance_squared)
        {
            float scale = proximity_linear_scale(linear_a);
            const float scale_b = proximity_linear_scale(linear_b);
            if (scale_b > scale)
            {
                scale = scale_b;
            }
            const float tolerance = geometry_tolerance(scale);
            if (result.distance_squared <= tolerance * tolerance)
            {
                const Position common = result.point_a + (result.point_b - result.point_a) * 0.5f;
                return proximity_make(common, common);
            }
        }
        return result;
    }

    /**
     *  @brief 两个线性图元（含参数定义域）之间的最近点对
     *  @return 见证对；两侧 `parameter_*` 留 NaN，由调用方按获胜见证点用 `proximity_parameter_of` 填
     *  @note 非平行（`|cross(d_a, d_b)| > kGeometryRelativeEpsilon * |d_a| * |d_b|`）时先取无约束驻点
     *        （唯一最小点；落在两个定义域内即包含相交于一点的零距离情形）；否则按固定顺序枚举边界
     *        候选（A 的下界、A 的上界、B 的下界、B 的上界，两侧都无界时再取 A / B 原点投影），
     *        严格更小时替换、并列保留先枚举到的候选；候选判为相交（两侧距离平方不超过
     *        `geometry_tolerance(scale)²`）时统一取两侧中点作为同一公共见证点
     */
    constexpr ProximityResult proximity_linear_linear(const proximity_linear_3d& linear_a, const proximity_linear_3d& linear_b) noexcept
    {
        const Vec3 direction_a = linear_a.direction;
        const Vec3 direction_b = linear_b.direction;
        const float length_sq_a = direction_a.length_squared();
        const float length_sq_b = direction_b.length_squared();
        const float cross_sq = direction_a.cross(direction_b).length_squared();
        if (cross_sq > kGeometryRelativeEpsilon * kGeometryRelativeEpsilon * length_sq_a * length_sq_b)
        {
            const Vec3 origin_offset = linear_a.origin - linear_b.origin;
            const float direction_ab = direction_a.dot(direction_b);
            const float term_a = direction_a.dot(origin_offset);
            const float term_b = direction_b.dot(origin_offset);
            const float t = (direction_ab * term_b - length_sq_b * term_a) / cross_sq;
            const float s = (length_sq_a * term_b - direction_ab * term_a) / cross_sq;
            if (t >= linear_a.t_min && t <= linear_a.t_max && s >= linear_b.t_min && s <= linear_b.t_max)
            {
                const Position point_a = linear_a.origin + direction_a * t;
                const Position point_b = linear_b.origin + direction_b * s;
                return proximity_linear_unify(proximity_make(point_a, point_b), linear_a, linear_b);
            }
        }

        ProximityResult best = proximity_best_initial();
        proximity_offer_parameter_a(best, linear_a, linear_b, linear_a.t_min);
        proximity_offer_parameter_a(best, linear_a, linear_b, linear_a.t_max);
        proximity_offer_parameter_b(best, linear_a, linear_b, linear_b.t_min);
        proximity_offer_parameter_b(best, linear_a, linear_b, linear_b.t_max);
        if (!::ID::Math::Detail::geo_scalar_is_finite(linear_a.t_min) && !::ID::Math::Detail::geo_scalar_is_finite(linear_a.t_max)
            && !::ID::Math::Detail::geo_scalar_is_finite(linear_b.t_min) && !::ID::Math::Detail::geo_scalar_is_finite(linear_b.t_max))
        {
            // 两条直线都无界（平行情形）：取两侧原点互投，保证有确定性候选
            proximity_offer_parameter_a(best, linear_a, linear_b, 0.0f);
            proximity_offer_parameter_b(best, linear_a, linear_b, 0.0f);
        }
        return proximity_linear_unify(best, linear_a, linear_b);
    }

    // ---------------------------------------------------------------- 线性 × 盒（局部轴对齐盒）
    /**
     *  @brief 单轴在三种活动状态下的参数区间（`0` = 低于下界、`1` = 盒内、`2` = 高于上界）
     *  @note 一个轴的 `lower_parameter` / `upper_parameter` 两个除法只算一次，三个状态共用；
     *        27 个分片组合所以只做查表与 `max` / `min` 合并，不再每个组合重算 3 次除法
     */
    struct proximity_axis_interval_3d
    {
        float lo[3];
        float hi[3];
        bool  usable[3];
    };

    /**
     *  @brief 预计算单轴三种状态的参数区间
     *  @note 与原先逐次调用的 `proximity_axis_intersect` 同式同序：`direction == 0` 时区间为全体实数、
     *        `usable` 取原 `is_feasible` 判据；非零时状态 0 / 2 为半直线、状态 1 为 `min` / `max` 夹出的区间
     */
    ID_FORCEINLINE constexpr proximity_axis_interval_3d proximity_axis_intervals(float origin, float direction, float half_extent) noexcept
    {
        const float infinity = std::numeric_limits<float>::infinity();
        proximity_axis_interval_3d table{};
        if (direction == 0.0f)
        {
            table.lo[0] = -infinity;
            table.hi[0] = infinity;
            table.usable[0] = origin <= -half_extent;
            table.lo[1] = -infinity;
            table.hi[1] = infinity;
            table.usable[1] = origin >= -half_extent && origin <= half_extent;
            table.lo[2] = -infinity;
            table.hi[2] = infinity;
            table.usable[2] = origin >= half_extent;
            return table;
        }
        const float lower_parameter = (-half_extent - origin) / direction;
        const float upper_parameter = (half_extent - origin) / direction;
        const bool positive = direction > 0.0f;
        table.lo[0] = positive ? -infinity : lower_parameter;
        table.hi[0] = positive ? lower_parameter : infinity;
        table.lo[1] = lower_parameter < upper_parameter ? lower_parameter : upper_parameter;
        table.hi[1] = lower_parameter > upper_parameter ? lower_parameter : upper_parameter;
        table.lo[2] = positive ? upper_parameter : -infinity;
        table.hi[2] = positive ? infinity : upper_parameter;
        table.usable[0] = true;
        table.usable[1] = true;
        table.usable[2] = true;
        return table;
    }

    /**
     *  @brief 用预计算表做单轴状态对应的参数区间与 `[lo, hi]` 求交
     *  @return 交集非空时返回 `true` 并回写 `lo` / `hi`（不可用状态直接失败，不修改 `lo` / `hi`）
     */
    ID_FORCEINLINE constexpr bool proximity_axis_intersect(const proximity_axis_interval_3d& table, std::uint8_t state, float& lo, float& hi) noexcept
    {
        if (!table.usable[state])
        {
            return false;
        }
        lo = max(lo, table.lo[state]);
        hi = min(hi, table.hi[state]);
        return lo <= hi;
    }

    /**
     *  @brief 线性图元与以原点为中心、半尺寸为 `half_extent` 的局部轴对齐盒之间的最近点求解
     *  @param origin 线性图元原点（局部坐标）
     *  @param direction 线性图元方向（局部坐标）
     *  @param t_min 参数定义域下界（可为 `-∞`）
     *  @param t_max 参数定义域上界（可为 `+∞`）
     *  @param half_extent 盒的逐轴半尺寸（非负）
     *  @param out_parameter 输出：最优见证对应的参数 `t`
     *  @return 线性图元与闭盒相交（含相切）时返回 `true`，`out_parameter` 为满足相交的最小参数（进入点；
     *          线段 / 射线起点已在盒内时为 `t_min`）；否则返回 `false`，`out_parameter` 为最小距离处的
     *          参数，并列取参数更小者
     *  @note 相交判据是精确 slab 判定（不套 `geometry_tolerance`）；不相交时按 27 个活动轴状态组合分片，
     *        在每个分片上解一维二次最小化（覆盖全部分片，无迭代、无分配）。三轴的各状态参数区间在
     *        分片循环之前一次算好（每轴 2 次除法），分片里只做区间查表合并，判定结果与逐次重算一致
     */
    constexpr bool proximity_linear_local_box(const Vec3& origin, const Vec3& direction, float t_min, float t_max,
                                              const Vec3& half_extent, float& out_parameter) noexcept
    {
        const float infinity = std::numeric_limits<float>::infinity();
        const proximity_axis_interval_3d axis_x = proximity_axis_intervals(origin[0], direction[0], half_extent[0]);
        const proximity_axis_interval_3d axis_y = proximity_axis_intervals(origin[1], direction[1], half_extent[1]);
        const proximity_axis_interval_3d axis_z = proximity_axis_intervals(origin[2], direction[2], half_extent[2]);
        {
            float lo = t_min;
            float hi = t_max;
            if (proximity_axis_intersect(axis_x, 1, lo, hi)
                && proximity_axis_intersect(axis_y, 1, lo, hi)
                && proximity_axis_intersect(axis_z, 1, lo, hi)
                && ::ID::Math::Detail::geo_scalar_is_finite(lo))
            {
                out_parameter = lo;
                return true;
            }
        }

        float best_distance_sq = infinity;
        float best_parameter = 0.0f;
        bool is_found = false;
        for (std::size_t state_index = 0; state_index < 27; ++state_index)
        {
            const std::uint8_t states[3]{ static_cast<std::uint8_t>(state_index % 3),
                                          static_cast<std::uint8_t>((state_index / 3) % 3),
                                          static_cast<std::uint8_t>(state_index / 9) };
            float lo = t_min;
            float hi = t_max;
            if (!proximity_axis_intersect(axis_x, states[0], lo, hi)
                || !proximity_axis_intersect(axis_y, states[1], lo, hi)
                || !proximity_axis_intersect(axis_z, states[2], lo, hi))
            {
                continue;
            }
            float quadratic_a = 0.0f;
            float quadratic_b = 0.0f;
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                if (states[axis] == 1)
                {
                    continue;
                }
                const float bound = (states[axis] == 0) ? -half_extent[axis] : half_extent[axis];
                quadratic_a += direction[axis] * direction[axis];
                quadratic_b += direction[axis] * (origin[axis] - bound);
            }
            float candidate = 0.0f;
            if (quadratic_a > 0.0f)
            {
                candidate = clamp(-quadratic_b / quadratic_a, lo, hi);
            }
            else
            {
                // 距离在该分片上恒定（活动轴的方向分量为 0）：取分片左端（有限）保持确定性
                candidate = ::ID::Math::Detail::geo_scalar_is_finite(lo) ? lo : hi;
            }
            const Vec3 local_point = origin + direction * candidate;
            float distance_sq = 0.0f;
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const float delta = local_point[axis] - clamp(local_point[axis], -half_extent[axis], half_extent[axis]);
                distance_sq += delta * delta;
            }
            if (!is_found || distance_sq < best_distance_sq || (distance_sq == best_distance_sq && candidate < best_parameter))
            {
                best_distance_sq = distance_sq;
                best_parameter = candidate;
                is_found = true;
            }
        }
        out_parameter = best_parameter;
        return false;
    }

    // ---------------------------------------------------------------- 各图元对的核
    /**
     *  @brief 线性图元 × 线性图元对（两侧规范参数按获胜见证点填）
     */
    template <typename PrimitiveA, typename PrimitiveB>
    ID_FORCEINLINE constexpr ProximityResult proximity_linear_pair(const PrimitiveA& primitive_a, const PrimitiveB& primitive_b) noexcept
    {
        if (is_degenerate(primitive_a) || is_degenerate(primitive_b))
        {
            return proximity_invalid();
        }
        const proximity_linear_3d linear_a = proximity_extract(primitive_a);
        const proximity_linear_3d linear_b = proximity_extract(primitive_b);
        ProximityResult result = proximity_linear_linear(linear_a, linear_b);
        result.parameter_a = proximity_parameter_of(linear_a, result.point_a);
        result.parameter_b = proximity_parameter_of(linear_b, result.point_b);
        return result;
    }

    /**
     *  @brief 线性图元 × 平面对（见证顺序：A = 线性、B = 平面）
     *  @note 与平面不平行时取交点参数（落在定义域内即公共点，否则夹到定义域并投到平面）；平行时距离处处
     *        相同，规范原点落在平面容差内（`contains`）即公共点，否则取规范原点与其平面投影
     */
    template <typename LinearType, PlaneDataStructure DataStructure>
    constexpr ProximityResult proximity_linear_plane_pair(const LinearType& linear_primitive, const Plane<DataStructure>& plane) noexcept
    {
        if (is_degenerate(linear_primitive) || is_degenerate(plane))
        {
            return proximity_invalid();
        }
        const proximity_linear_3d linear = proximity_extract(linear_primitive);
        const Vec3 plane_normal = normal(plane);
        const float plane_offset = offset(plane);
        const float normal_length_sq = plane_normal.dot(plane_normal);
        const float direction_dot_normal = linear.direction.dot(plane_normal);
        const float origin_term = plane_normal.dot(linear.origin) + plane_offset;

        ProximityResult result{};
        if (abs(direction_dot_normal) > kGeometryRelativeEpsilon * sqrt(linear.direction.length_squared() * normal_length_sq))
        {
            const float t_cross = -origin_term / direction_dot_normal;
            if (t_cross >= linear.t_min && t_cross <= linear.t_max)
            {
                const Position crossing = linear.origin + linear.direction * t_cross;
                result = proximity_make(crossing, crossing);
                result.parameter_a = proximity_parameter_of(linear, result.point_a);
                return result;
            }
            const Position point_a = linear.origin + linear.direction * clamp(t_cross, linear.t_min, linear.t_max);
            const Position point_b = point_a - plane_normal * ((plane_normal.dot(point_a) + plane_offset) / normal_length_sq);
            result = proximity_make(point_a, point_b);
            result.parameter_a = proximity_parameter_of(linear, result.point_a);
            return result;
        }

        if (::ID::Math::Geometry3D::contains(plane, linear.origin))
        {
            result = proximity_make(linear.origin, linear.origin);
        }
        else
        {
            result = proximity_make(linear.origin, linear.origin - plane_normal * (origin_term / normal_length_sq));
        }
        result.parameter_a = proximity_parameter_of(linear, result.point_a);
        return result;
    }

    /**
     *  @brief 线性图元 × 球（填充球）对
     *  @note 取线性上离球心最近点 `q`（投影参数夹到定义域）：`|q - center| <= radius`（精确判据）时两者
     *        重叠、见证取 `q`（它同时在线上与球内）；否则 B 侧见证取球面上朝 `q` 的点
     */
    template <typename LinearType>
    constexpr ProximityResult proximity_linear_sphere_pair(const LinearType& linear_primitive, const Sphere& sphere) noexcept
    {
        if (is_degenerate(linear_primitive) || is_degenerate(sphere))
        {
            return proximity_invalid();
        }
        const proximity_linear_3d linear = proximity_extract(linear_primitive);
        const Position nearest = linear.origin + linear.direction * proximity_clamped_parameter(linear, sphere.center);
        const Vec3 center_offset = nearest - sphere.center;
        const float distance_sq = center_offset.length_squared();
        ProximityResult result{};
        if (::ID::Math::Detail::less_equal(distance_sq, sphere.radius * sphere.radius))
        {
            result = proximity_make(nearest, nearest);
        }
        else
        {
            const float center_distance = sqrt(distance_sq);
            result = proximity_make(nearest, sphere.center + center_offset * (sphere.radius / center_distance));
        }
        result.parameter_a = proximity_parameter_of(linear, result.point_a);
        return result;
    }

    /**
     *  @brief 线性图元 × `Triangle` 对
     *  @note 规范原点在三角形内（`contains`）时取原点；否则先做「线性穿过三角形平面」的交点判定
     *        （交点须落在定义域内且在三角形内，命中即公共点），再枚举定义域端点（有限时）到三角形的
     *        最近点与三条边对（边下标升序），取最小者、并列保留先枚举到的候选
     */
    template <typename LinearType, TriangleDataStructure DataStructure>
    constexpr ProximityResult proximity_linear_triangle_pair(const LinearType& linear_primitive, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(linear_primitive) || is_degenerate(triangle))
        {
            return proximity_invalid();
        }
        const proximity_linear_3d linear = proximity_extract(linear_primitive);
        if (::ID::Math::Geometry3D::contains(triangle, linear.origin))
        {
            ProximityResult result = proximity_make(linear.origin, linear.origin);
            result.parameter_a = proximity_parameter_of(linear, result.point_a);
            return result;
        }

        const Vec3 plane_normal = triangle_normal(triangle);
        const float direction_dot_normal = linear.direction.dot(plane_normal);
        if (abs(direction_dot_normal) > kGeometryRelativeEpsilon * sqrt(linear.direction.length_squared()))
        {
            const float t_cross = (triangle.vertex_a - linear.origin).dot(plane_normal) / direction_dot_normal;
            if (t_cross >= linear.t_min && t_cross <= linear.t_max)
            {
                const Position crossing = linear.origin + linear.direction * t_cross;
                if (::ID::Math::Geometry3D::contains(triangle, crossing))
                {
                    ProximityResult result = proximity_make(crossing, crossing);
                    result.parameter_a = proximity_parameter_of(linear, result.point_a);
                    return result;
                }
            }
        }

        ProximityResult best = proximity_best_initial();
        if (::ID::Math::Detail::geo_scalar_is_finite(linear.t_min))
        {
            const Position point_a = linear.origin + linear.direction * linear.t_min;
            proximity_offer_pair(best, point_a, ::ID::Math::Geometry3D::closest_point(triangle, point_a));
        }
        if (::ID::Math::Detail::geo_scalar_is_finite(linear.t_max))
        {
            const Position point_a = linear.origin + linear.direction * linear.t_max;
            proximity_offer_pair(best, point_a, ::ID::Math::Geometry3D::closest_point(triangle, point_a));
        }
        const proximity_convex_3d convex = proximity_extract_convex(triangle);
        for (std::size_t edge = 0; edge < convex.edge_count; ++edge)
        {
            const std::size_t first = convex.edges[edge][0];
            const std::size_t second = convex.edges[edge][1];
            const proximity_linear_3d edge_linear{ convex.vertices[first], convex.vertices[second] - convex.vertices[first], 0.0f, 1.0f };
            proximity_merge(best, proximity_linear_linear(linear, edge_linear));
            if (best.distance_squared == 0.0f)
            {
                break;
            }
        }
        best.parameter_a = proximity_parameter_of(linear, best.point_a);
        return best;
    }

    /**
     *  @brief 线性图元 × `AABB` 对
     *  @note 规范原点在盒内（`contains`）时取原点；否则在盒的局部坐标（`AABB` 的轴即坐标轴）内求解，
     *        与 `proximity_linear_local_box` 同口径（相交取最小参数，不相交取最小距离、并列取参数更小者）
     */
    template <typename LinearType, AABBDataStructure DataStructure>
    constexpr ProximityResult proximity_linear_aabb_pair(const LinearType& linear_primitive, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(linear_primitive) || is_degenerate(box))
        {
            return proximity_invalid();
        }
        const proximity_box_frame_3d frame = proximity_extract_frame(box);
        const proximity_box_region<AABB<DataStructure>> region{ box, frame };
        const proximity_linear_3d linear = proximity_extract(linear_primitive);
        if (region.contains(linear.origin))
        {
            ProximityResult result = proximity_make(linear.origin, linear.origin);
            result.parameter_a = proximity_parameter_of(linear, result.point_a);
            return result;
        }
        float parameter = 0.0f;
        const bool is_hit = proximity_linear_local_box(linear.origin - frame.center, linear.direction, linear.t_min, linear.t_max, frame.half_extent, parameter);
        const Position point_a = linear.origin + linear.direction * parameter;
        if (is_hit)
        {
            // slab 命中：进入点同时在两侧，见证取同一个点保证距离平方严格为 0
            ProximityResult result = proximity_make(point_a, point_a);
            result.parameter_a = proximity_parameter_of(linear, result.point_a);
            return result;
        }
        const Vec3 local_point = point_a - frame.center;
        const Position point_b = frame.center + proximity_box_clamp(local_point, frame.half_extent);
        ProximityResult result = proximity_make(point_a, point_b);
        result.parameter_a = proximity_parameter_of(linear, result.point_a);
        return result;
    }

    /**
     *  @brief 线性图元 × `OBB` 对
     *  @note 朝向四元数经 `proximity_extract_frame` 只转换一次；线性图元的原点与方向都换算到盒的局部
     *        坐标后再调用 `proximity_linear_local_box`（刚体变换保持参数 `t` 不变）
     */
    template <typename LinearType, OBBDataStructure DataStructure>
    constexpr ProximityResult proximity_linear_obb_pair(const LinearType& linear_primitive, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(linear_primitive) || is_degenerate(obb))
        {
            return proximity_invalid();
        }
        const proximity_box_frame_3d frame = proximity_extract_frame(obb);
        const proximity_box_region<OBB<DataStructure>> region{ obb, frame };
        const proximity_linear_3d linear = proximity_extract(linear_primitive);
        if (region.contains(linear.origin))
        {
            ProximityResult result = proximity_make(linear.origin, linear.origin);
            result.parameter_a = proximity_parameter_of(linear, result.point_a);
            return result;
        }
        float parameter = 0.0f;
        const bool is_hit = proximity_linear_local_box(proximity_box_to_local(frame, linear.origin - frame.center), proximity_box_to_local(frame, linear.direction),
                                                       linear.t_min, linear.t_max, frame.half_extent, parameter);
        const Position point_a = linear.origin + linear.direction * parameter;
        if (is_hit)
        {
            // slab 命中：进入点同时在两侧，见证取同一个点保证距离平方严格为 0
            ProximityResult result = proximity_make(point_a, point_a);
            result.parameter_a = proximity_parameter_of(linear, result.point_a);
            return result;
        }
        const Vec3 local_point = proximity_box_to_local(frame, point_a - frame.center);
        const Position point_b = proximity_box_point(frame, proximity_box_clamp(local_point, frame.half_extent));
        ProximityResult result = proximity_make(point_a, point_b);
        result.parameter_a = proximity_parameter_of(linear, result.point_a);
        return result;
    }

    /**
     *  @brief 两平面的最近点对
     *  @note 非平行时两平面相交于一条直线，见证取交线上离原点最近的点（`p = alpha * n_a + beta * n_b` 的
     *        2x2 最小长度解）；平行时取平面 A 上离原点最近点与其在平面 B 上的投影
     */
    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    constexpr ProximityResult proximity_plane_plane_pair(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept
    {
        if (is_degenerate(plane_a) || is_degenerate(plane_b))
        {
            return proximity_invalid();
        }
        const Vec3 normal_a = normal(plane_a);
        const Vec3 normal_b = normal(plane_b);
        const float cross_sq = normal_a.cross(normal_b).length_squared();
        if (cross_sq > kGeometryRelativeEpsilon * kGeometryRelativeEpsilon * normal_a.length_squared() * normal_b.length_squared())
        {
            const float right_a = -offset(plane_a);
            const float right_b = -offset(plane_b);
            const float dot_aa = normal_a.dot(normal_a);
            const float dot_ab = normal_a.dot(normal_b);
            const float dot_bb = normal_b.dot(normal_b);
            const float alpha = (right_a * dot_bb - right_b * dot_ab) / cross_sq;
            const float beta = (right_b * dot_aa - right_a * dot_ab) / cross_sq;
            const Position common{ normal_a * alpha + normal_b * beta };
            return proximity_make(common, common);
        }
        const Position on_a = ::ID::Math::Geometry3D::closest_point(plane_a, Position{ 0.0f, 0.0f, 0.0f });
        if (::ID::Math::Geometry3D::contains(plane_b, on_a))
        {
            // 平行且 on_a 落在平面 B 的容差内（含重合）：统一为同一公共点
            return proximity_make(on_a, on_a);
        }
        const Position on_b = ::ID::Math::Geometry3D::closest_point(plane_b, on_a);
        return proximity_make(on_a, on_b);
    }

    /**
     *  @brief 平面 × 凸区域（顶点 + 边表）的见证
     *  @note 三段规则：顶点落在平面容差内（`contains`，下标升序取首个）→ 边表顺序取首个跨越平面的边上的
     *        穿越点 → 全部顶点在同一严格侧时取带符号距离绝对值最小的顶点（并列取下标最小者）
     */
    template <PlaneDataStructure DataStructure>
    constexpr proximity_plane_hit_3d proximity_plane_convex(const Plane<DataStructure>& plane, const proximity_convex_3d& convex) noexcept
    {
        const Vec3 plane_normal = normal(plane);
        const float plane_offset = offset(plane);
        for (std::size_t index = 0; index < convex.vertex_count; ++index)
        {
            if (::ID::Math::Geometry3D::contains(plane, convex.vertices[index]))
            {
                return proximity_plane_hit_3d{ convex.vertices[index], convex.vertices[index] };
            }
        }

        float signed_terms[8]{};
        for (std::size_t index = 0; index < convex.vertex_count; ++index)
        {
            signed_terms[index] = plane_normal.dot(convex.vertices[index]) + plane_offset;
        }
        for (std::size_t edge = 0; edge < convex.edge_count; ++edge)
        {
            const std::size_t first = convex.edges[edge][0];
            const std::size_t second = convex.edges[edge][1];
            const float signed_first = signed_terms[first];
            const float signed_second = signed_terms[second];
            if ((signed_first < 0.0f) != (signed_second < 0.0f))
            {
                const float ratio = signed_first / (signed_first - signed_second);
                const Position crossing = convex.vertices[first] + (convex.vertices[second] - convex.vertices[first]) * ratio;
                return proximity_plane_hit_3d{ crossing, crossing };
            }
        }

        std::size_t best_index = 0;
        float best_magnitude = abs(signed_terms[0]);
        for (std::size_t index = 1; index < convex.vertex_count; ++index)
        {
            const float magnitude = abs(signed_terms[index]);
            if (magnitude < best_magnitude)
            {
                best_magnitude = magnitude;
                best_index = index;
            }
        }
        const Position vertex = convex.vertices[best_index];
        return proximity_plane_hit_3d{ ::ID::Math::Geometry3D::closest_point(plane, vertex), vertex };
    }

    /**
     *  @brief 平面 × `Triangle` / `AABB` / `OBB` 对（见证顺序：A = 平面、B = 形状）
     */
    template <PlaneDataStructure PlaneDS, TriangleDataStructure TriangleDS>
    ID_FORCEINLINE constexpr ProximityResult proximity_plane_triangle_pair(const Plane<PlaneDS>& plane, const Triangle<TriangleDS>& triangle) noexcept
    {
        if (is_degenerate(plane) || is_degenerate(triangle))
        {
            return proximity_invalid();
        }
        const proximity_plane_hit_3d hit = proximity_plane_convex(plane, proximity_extract_convex(triangle));
        return proximity_make(hit.plane_point, hit.shape_point);
    }

    template <PlaneDataStructure PlaneDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr ProximityResult proximity_plane_aabb_pair(const Plane<PlaneDS>& plane, const AABB<AABBDS>& box) noexcept
    {
        if (is_degenerate(plane) || is_degenerate(box))
        {
            return proximity_invalid();
        }
        const proximity_plane_hit_3d hit = proximity_plane_convex(plane, proximity_extract_convex(box));
        return proximity_make(hit.plane_point, hit.shape_point);
    }

    template <PlaneDataStructure PlaneDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult proximity_plane_obb_pair(const Plane<PlaneDS>& plane, const OBB<OBBDS>& obb) noexcept
    {
        if (is_degenerate(plane) || is_degenerate(obb))
        {
            return proximity_invalid();
        }
        // 顶点 / 边从提取一次的局部标架展开，不在顶点循环里重复转换朝向
        const proximity_plane_hit_3d hit = proximity_plane_convex(plane, proximity_extract_convex(obb));
        return proximity_make(hit.plane_point, hit.shape_point);
    }

    /**
     *  @brief 平面 × 球（填充球）对
     *  @note 取球心在平面上的投影 `q`；`|q - center| <= radius`（精确判据）或球心落在平面容差内
     *        （`contains`）时重叠、见证取 `q`；否则 B 侧见证取球面上朝 `q` 的点
     */
    template <PlaneDataStructure DataStructure>
    constexpr ProximityResult proximity_plane_sphere_pair(const Plane<DataStructure>& plane, const Sphere& sphere) noexcept
    {
        if (is_degenerate(plane) || is_degenerate(sphere))
        {
            return proximity_invalid();
        }
        const Vec3 plane_normal = normal(plane);
        const float signed_term = plane_normal.dot(sphere.center) + offset(plane);
        const Position on_plane = sphere.center - plane_normal * (signed_term / plane_normal.dot(plane_normal));
        const Vec3 center_offset = on_plane - sphere.center;
        const float distance_sq = center_offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, sphere.radius * sphere.radius) || ::ID::Math::Geometry3D::contains(plane, sphere.center))
        {
            return proximity_make(on_plane, on_plane);
        }
        const float center_distance = sqrt(distance_sq);
        return proximity_make(on_plane, sphere.center + center_offset * (sphere.radius / center_distance));
    }

    // ---------------------------------------------------------------- 凸区域穿透 / 面相交判定与公共见证
    ID_FORCEINLINE constexpr Vec3 proximity_position_vector(const Position& point) noexcept
    {
        return Vec3{ point.x(), point.y(), point.z() };
    }

    /**
     *  @brief 凸区域全部顶点分量的尺度（`geometry_tolerance(scale)` 的 scale 口径）
     */
    constexpr float proximity_convex_scale(const proximity_convex_3d& convex) noexcept
    {
        float scale = 0.0f;
        for (std::size_t index = 0; index < convex.vertex_count; ++index)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const float magnitude = abs(convex.vertices[index][axis]);
                if (magnitude > scale)
                {
                    scale = magnitude;
                }
            }
        }
        return scale;
    }

    /**
     *  @brief 凸区域投影到单位轴上的区间
     */
    constexpr void proximity_project_convex(const proximity_convex_3d& convex, const Vec3& axis, float& out_min, float& out_max) noexcept
    {
        float minimum = axis.dot(proximity_position_vector(convex.vertices[0]));
        float maximum = minimum;
        for (std::size_t index = 1; index < convex.vertex_count; ++index)
        {
            const float projection = axis.dot(proximity_position_vector(convex.vertices[index]));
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
     *  @brief 盒标架投影到单位轴上的区间（中心投影 ± 半尺寸在轴上的投影半径）
     */
    constexpr void proximity_project_frame(const proximity_box_frame_3d& frame, const Vec3& axis, float& out_min, float& out_max) noexcept
    {
        const float center = axis.dot(proximity_position_vector(frame.center));
        const float radius = abs(axis.dot(frame.axis[0])) * frame.half_extent[0]
                           + abs(axis.dot(frame.axis[1])) * frame.half_extent[1]
                           + abs(axis.dot(frame.axis[2])) * frame.half_extent[2];
        out_min = center - radius;
        out_max = center + radius;
    }

    /**
     *  @brief 单位化 SAT 轴；零长度轴返回 `false`
     */
    constexpr bool proximity_unit_axis(const Vec3& axis, Vec3& out_axis) noexcept
    {
        const float length_sq = axis.length_squared();
        if (!(length_sq > 0.0f))
        {
            return false;
        }
        out_axis = axis * (1.0f / sqrt(length_sq));
        return true;
    }

    /**
     *  @brief 叉积得到的 SAT 轴；相对判据下退化（近平行）的轴返回 `false` 并跳过
     */
    constexpr bool proximity_cross_axis(const Vec3& left, const Vec3& right, Vec3& out_axis) noexcept
    {
        const Vec3 cross_value = left.cross(right);
        const float cross_sq = cross_value.length_squared();
        const float threshold = kGeometryRelativeEpsilon * kGeometryRelativeEpsilon * left.length_squared() * right.length_squared();
        if (!(cross_sq > threshold))
        {
            return false;
        }
        out_axis = cross_value * (1.0f / sqrt(cross_sq));
        return true;
    }

    /**
     *  @brief SAT 区间重叠（含容差）：不分离返回 `true`
     */
    ID_FORCEINLINE constexpr bool proximity_axis_overlap(float min_a, float max_a, float min_b, float max_b, float tolerance) noexcept
    {
        const float overlap_low = max(min_a, min_b);
        const float overlap_high = min(max_a, max_b);
        return ::ID::Math::Detail::less_equal(overlap_low, overlap_high + tolerance);
    }

    /**
     *  @brief 三角形与盒的穿透判定见证：把三角形裁切到盒的容差扩张局部半空间，取所得多边形的平均值
     *  @return 裁切结果非空时返回 `true` 并回写世界坐标见证点（位于三角形内、且在盒的容差邻域内）
     */
    constexpr bool proximity_triangle_box_clip_witness(const proximity_convex_3d& triangle_convex, const proximity_box_frame_3d& frame,
                                                       float tolerance, Position& out_witness) noexcept
    {
        Vec3 polygon[16];
        Vec3 buffer[16];
        std::size_t count = 3;
        polygon[0] = proximity_box_to_local(frame, triangle_convex.vertices[0] - frame.center);
        polygon[1] = proximity_box_to_local(frame, triangle_convex.vertices[1] - frame.center);
        polygon[2] = proximity_box_to_local(frame, triangle_convex.vertices[2] - frame.center);
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            for (std::size_t side_index = 0; side_index < 2; ++side_index)
            {
                if (count == 0)
                {
                    return false;
                }
                const float side = (side_index == 0) ? -1.0f : 1.0f;
                const float limit = frame.half_extent[axis] + tolerance;
                std::size_t output_count = 0;
                Vec3 previous = polygon[count - 1];
                float previous_value = side * previous[axis];
                bool previous_inside = previous_value <= limit;
                for (std::size_t index = 0; index < count; ++index)
                {
                    const Vec3 current = polygon[index];
                    const float current_value = side * current[axis];
                    const bool current_inside = current_value <= limit;
                    if (current_inside != previous_inside)
                    {
                        const float ratio = (limit - previous_value) / (current_value - previous_value);
                        buffer[output_count] = previous + (current - previous) * ratio;
                        ++output_count;
                    }
                    if (current_inside)
                    {
                        buffer[output_count] = current;
                        ++output_count;
                    }
                    previous = current;
                    previous_value = current_value;
                    previous_inside = current_inside;
                }
                count = output_count;
                for (std::size_t index = 0; index < count; ++index)
                {
                    polygon[index] = buffer[index];
                }
            }
        }
        if (count == 0)
        {
            return false;
        }
        Vec3 sum{ 0.0f, 0.0f, 0.0f };
        for (std::size_t index = 0; index < count; ++index)
        {
            sum = sum + polygon[index];
        }
        out_witness = proximity_box_point(frame, sum * (1.0f / static_cast<float>(count)));
        return true;
    }

    /**
     *  @brief 三角形 × 盒的穿透 / 面相交判定（13 轴 SAT：盒 3 轴 + 三角形法向 + 3×3 边×盒轴叉积）
     *  @return 未分离且落入容差重叠时返回 `true` 并回写同一公共见证点；见证裁切失败时回退为候选对中点
     */
    constexpr bool proximity_triangle_box_overlap(const proximity_convex_3d& triangle_convex, const proximity_box_frame_3d& frame,
                                                  float tolerance, const ProximityResult& fallback, Position& out_witness) noexcept
    {
        auto axis_separates = [&](const Vec3& axis) constexpr noexcept
        {
            float min_triangle = 0.0f;
            float max_triangle = 0.0f;
            proximity_project_convex(triangle_convex, axis, min_triangle, max_triangle);
            float min_box = 0.0f;
            float max_box = 0.0f;
            proximity_project_frame(frame, axis, min_box, max_box);
            return !proximity_axis_overlap(min_triangle, max_triangle, min_box, max_box, tolerance);
        };

        for (std::size_t index = 0; index < 3; ++index)
        {
            if (axis_separates(frame.axis[index]))
            {
                return false;
            }
        }
        const Vec3 edge_ab = triangle_convex.vertices[1] - triangle_convex.vertices[0];
        const Vec3 edge_bc = triangle_convex.vertices[2] - triangle_convex.vertices[1];
        const Vec3 edge_ca = triangle_convex.vertices[0] - triangle_convex.vertices[2];
        Vec3 axis{};
        if (proximity_unit_axis(edge_ab.cross(edge_bc), axis) && axis_separates(axis))
        {
            return false;
        }
        const Vec3 triangle_edges[3]{ edge_ab, edge_bc, edge_ca };
        for (std::size_t edge = 0; edge < 3; ++edge)
        {
            for (std::size_t box_axis = 0; box_axis < 3; ++box_axis)
            {
                if (proximity_cross_axis(triangle_edges[edge], frame.axis[box_axis], axis) && axis_separates(axis))
                {
                    return false;
                }
            }
        }

        if (proximity_triangle_box_clip_witness(triangle_convex, frame, tolerance, out_witness))
        {
            return true;
        }
        out_witness = fallback.point_a + (fallback.point_b - fallback.point_a) * 0.5f;
        return true;
    }

    /**
     *  @brief 两三角形的穿透 / 面相交判定（11 轴 SAT + 共面时 6 个面内边法向补充轴）
     *  @return 未分离且落入容差重叠时返回 `true` 并回写同一公共见证点
     *  @note 非共面时见证取两平面交线与两侧三角形在该线上的区间的重叠中点；共面时在平面内把三角形 A
     *        裁切到三角形 B 的三条边半平面后取平均值
     */
    constexpr bool proximity_triangle_triangle_overlap(const proximity_convex_3d& convex_a, const proximity_convex_3d& convex_b,
                                                       float tolerance, const ProximityResult& fallback, Position& out_witness) noexcept
    {
        const Vec3 edge_ab_a = convex_a.vertices[1] - convex_a.vertices[0];
        const Vec3 edge_bc_a = convex_a.vertices[2] - convex_a.vertices[1];
        const Vec3 edge_ca_a = convex_a.vertices[0] - convex_a.vertices[2];
        const Vec3 edge_ab_b = convex_b.vertices[1] - convex_b.vertices[0];
        const Vec3 edge_bc_b = convex_b.vertices[2] - convex_b.vertices[1];
        const Vec3 edge_ca_b = convex_b.vertices[0] - convex_b.vertices[2];
        Vec3 normal_a{};
        Vec3 normal_b{};
        if (!proximity_unit_axis(edge_ab_a.cross(edge_bc_a), normal_a) || !proximity_unit_axis(edge_ab_b.cross(edge_bc_b), normal_b))
        {
            return false;
        }

        auto axis_separates = [&](const Vec3& axis) constexpr noexcept
        {
            float min_a = 0.0f;
            float max_a = 0.0f;
            proximity_project_convex(convex_a, axis, min_a, max_a);
            float min_b = 0.0f;
            float max_b = 0.0f;
            proximity_project_convex(convex_b, axis, min_b, max_b);
            return !proximity_axis_overlap(min_a, max_a, min_b, max_b, tolerance);
        };

        if (axis_separates(normal_a) || axis_separates(normal_b))
        {
            return false;
        }
        const Vec3 edges_a[3]{ edge_ab_a, edge_bc_a, edge_ca_a };
        const Vec3 edges_b[3]{ edge_ab_b, edge_bc_b, edge_ca_b };
        Vec3 axis{};
        for (std::size_t edge_a = 0; edge_a < 3; ++edge_a)
        {
            for (std::size_t edge_b = 0; edge_b < 3; ++edge_b)
            {
                if (proximity_cross_axis(edges_a[edge_a], edges_b[edge_b], axis) && axis_separates(axis))
                {
                    return false;
                }
            }
        }
        for (std::size_t edge = 0; edge < 3; ++edge)
        {
            if (proximity_cross_axis(normal_a, edges_a[edge], axis) && axis_separates(axis))
            {
                return false;
            }
            if (proximity_cross_axis(normal_b, edges_b[edge], axis) && axis_separates(axis))
            {
                return false;
            }
        }

        const Vec3 plane_cross = normal_a.cross(normal_b);
        const float plane_cross_length = plane_cross.length();
        if (plane_cross_length > kGeometryRelativeEpsilon)
        {
            const Vec3 direction = plane_cross * (1.0f / plane_cross_length);
            const float offset_a = -normal_a.dot(proximity_position_vector(convex_a.vertices[0]));
            const float offset_b = -normal_b.dot(proximity_position_vector(convex_b.vertices[0]));
            auto collect_interval = [&](const proximity_convex_3d& convex, const Vec3& plane_normal, float plane_offset,
                                        float& out_min, float& out_max, Position& out_min_point, Position& out_max_point) constexpr noexcept -> bool
            {
                float signed_values[8]{};
                for (std::size_t index = 0; index < convex.vertex_count; ++index)
                {
                    signed_values[index] = plane_normal.dot(proximity_position_vector(convex.vertices[index])) + plane_offset;
                }
                bool has_point = false;
                float minimum = 0.0f;
                float maximum = 0.0f;
                Position min_point{};
                Position max_point{};
                auto offer = [&](const Position& point) constexpr noexcept
                {
                    const float value = direction.dot(proximity_position_vector(point));
                    if (!has_point)
                    {
                        minimum = value;
                        maximum = value;
                        min_point = point;
                        max_point = point;
                        has_point = true;
                    }
                    else
                    {
                        if (value < minimum)
                        {
                            minimum = value;
                            min_point = point;
                        }
                        if (value > maximum)
                        {
                            maximum = value;
                            max_point = point;
                        }
                    }
                };
                for (std::size_t index = 0; index < convex.vertex_count; ++index)
                {
                    if (abs(signed_values[index]) <= tolerance)
                    {
                        offer(convex.vertices[index]);
                    }
                }
                for (std::size_t edge = 0; edge < convex.edge_count; ++edge)
                {
                    const std::size_t first = convex.edges[edge][0];
                    const std::size_t second = convex.edges[edge][1];
                    const float signed_first = signed_values[first];
                    const float signed_second = signed_values[second];
                    if ((signed_first > 0.0f && signed_second < 0.0f) || (signed_first < 0.0f && signed_second > 0.0f))
                    {
                        const float ratio = signed_first / (signed_first - signed_second);
                        const Position crossing = convex.vertices[first] + (convex.vertices[second] - convex.vertices[first]) * ratio;
                        offer(crossing);
                    }
                }
                out_min = minimum;
                out_max = maximum;
                out_min_point = min_point;
                out_max_point = max_point;
                return has_point;
            };

            float min_a = 0.0f;
            float max_a = 0.0f;
            float min_b = 0.0f;
            float max_b = 0.0f;
            Position min_point_a{};
            Position max_point_a{};
            Position min_point_b{};
            Position max_point_b{};
            if (collect_interval(convex_a, normal_b, offset_b, min_a, max_a, min_point_a, max_point_a)
                && collect_interval(convex_b, normal_a, offset_a, min_b, max_b, min_point_b, max_point_b))
            {
                const float overlap_low = max(min_a, min_b);
                const float overlap_high = min(max_a, max_b);
                if (::ID::Math::Detail::less_equal(overlap_low, overlap_high + tolerance))
                {
                    const float coordinate = (overlap_low + overlap_high) * 0.5f;
                    const float clamped = coordinate < min_a ? min_a : ((coordinate > max_a) ? max_a : coordinate);
                    if (max_a > min_a)
                    {
                        // 直接在三角形 A 与平面 B 的交线段上插值，避免近平行平面交线离原点过远时的相消误差
                        out_witness = min_point_a + (max_point_a - min_point_a) * ((clamped - min_a) / (max_a - min_a));
                    }
                    else
                    {
                        out_witness = min_point_a;
                    }
                    return true;
                }
            }
        }
        else
        {
            Vec3 polygon[16];
            Vec3 buffer[16];
            std::size_t count = 3;
            polygon[0] = proximity_position_vector(convex_a.vertices[0]);
            polygon[1] = proximity_position_vector(convex_a.vertices[1]);
            polygon[2] = proximity_position_vector(convex_a.vertices[2]);
            for (std::size_t edge_index = 0; edge_index < 3; ++edge_index)
            {
                if (count == 0)
                {
                    break;
                }
                const std::size_t first = convex_b.edges[edge_index][0];
                const std::size_t second = convex_b.edges[edge_index][1];
                const Vec3 edge = convex_b.vertices[second] - convex_b.vertices[first];
                Vec3 edge_axis{};
                if (!proximity_unit_axis(edge, edge_axis))
                {
                    continue;
                }
                const Vec3 origin_point = proximity_position_vector(convex_b.vertices[first]);
                auto signed_value = [&](const Vec3& point) constexpr noexcept
                {
                    return edge_axis.cross(point - origin_point).dot(normal_b);
                };
                std::size_t output_count = 0;
                Vec3 previous = polygon[count - 1];
                float previous_value = signed_value(previous);
                bool previous_inside = previous_value >= -tolerance;
                for (std::size_t index = 0; index < count; ++index)
                {
                    const Vec3 current = polygon[index];
                    const float current_value = signed_value(current);
                    const bool current_inside = current_value >= -tolerance;
                    if (current_inside != previous_inside)
                    {
                        const float ratio = (-tolerance - previous_value) / (current_value - previous_value);
                        buffer[output_count] = previous + (current - previous) * ratio;
                        ++output_count;
                    }
                    if (current_inside)
                    {
                        buffer[output_count] = current;
                        ++output_count;
                    }
                    previous = current;
                    previous_value = current_value;
                    previous_inside = current_inside;
                }
                count = output_count;
                for (std::size_t index = 0; index < count; ++index)
                {
                    polygon[index] = buffer[index];
                }
            }
            if (count > 0)
            {
                Vec3 sum{ 0.0f, 0.0f, 0.0f };
                for (std::size_t index = 0; index < count; ++index)
                {
                    sum = sum + polygon[index];
                }
                out_witness = Position{ 0.0f, 0.0f, 0.0f } + sum * (1.0f / static_cast<float>(count));
                return true;
            }
        }

        out_witness = fallback.point_a + (fallback.point_b - fallback.point_a) * 0.5f;
        return true;
    }

    /**
     *  @brief 盒 × 盒的穿透判定（15 轴 SAT：两盒各 3 轴 + 3×3 轴叉积）与公共见证
     *  @return 未分离时返回 `true` 并回写同一公共见证点
     *  @note 见证确定性顺序：A 中心在 B 内（逐位夹取判定）→ B 中心在 A 内 → A 的 12 条边在 B 的局部
     *        坐标做 slab 命中 → B 的 12 条边在 A 的局部坐标做 slab 命中 → 候选对中点
     */
    constexpr bool proximity_box_box_overlap(const proximity_box_frame_3d& frame_a, const proximity_box_frame_3d& frame_b,
                                             const proximity_convex_3d& convex_a, const proximity_convex_3d& convex_b,
                                             float tolerance, const ProximityResult& fallback, Position& out_witness) noexcept
    {
        auto axis_separates = [&](const Vec3& axis) constexpr noexcept
        {
            float min_a = 0.0f;
            float max_a = 0.0f;
            float min_b = 0.0f;
            float max_b = 0.0f;
            proximity_project_frame(frame_a, axis, min_a, max_a);
            proximity_project_frame(frame_b, axis, min_b, max_b);
            return !proximity_axis_overlap(min_a, max_a, min_b, max_b, tolerance);
        };

        for (std::size_t index = 0; index < 3; ++index)
        {
            if (axis_separates(frame_a.axis[index]) || axis_separates(frame_b.axis[index]))
            {
                return false;
            }
        }
        Vec3 axis{};
        for (std::size_t axis_a = 0; axis_a < 3; ++axis_a)
        {
            for (std::size_t axis_b = 0; axis_b < 3; ++axis_b)
            {
                if (proximity_cross_axis(frame_a.axis[axis_a], frame_b.axis[axis_b], axis) && axis_separates(axis))
                {
                    return false;
                }
            }
        }

        auto inside_frame = [&](const proximity_box_frame_3d& frame, const Position& point) constexpr noexcept
        {
            const Vec3 local = proximity_box_to_local(frame, point - frame.center);
            for (std::size_t index = 0; index < 3; ++index)
            {
                if (abs(local[index]) > frame.half_extent[index])
                {
                    return false;
                }
            }
            return true;
        };
        if (inside_frame(frame_b, frame_a.center))
        {
            out_witness = frame_a.center;
            return true;
        }
        if (inside_frame(frame_a, frame_b.center))
        {
            out_witness = frame_b.center;
            return true;
        }

        auto find_edge_hit = [&](const proximity_convex_3d& convex, const proximity_box_frame_3d& frame) constexpr noexcept -> bool
        {
            for (std::size_t edge = 0; edge < convex.edge_count; ++edge)
            {
                const std::size_t first = convex.edges[edge][0];
                const std::size_t second = convex.edges[edge][1];
                const Position start = convex.vertices[first];
                const Vec3 delta = convex.vertices[second] - convex.vertices[first];
                const Vec3 local_origin = proximity_box_to_local(frame, start - frame.center);
                const Vec3 local_direction = proximity_box_to_local(frame, delta);
                float parameter = 0.0f;
                if (proximity_linear_local_box(local_origin, local_direction, 0.0f, 1.0f, frame.half_extent, parameter))
                {
                    out_witness = start + delta * parameter;
                    return true;
                }
            }
            return false;
        };
        if (find_edge_hit(convex_a, frame_b))
        {
            return true;
        }
        if (find_edge_hit(convex_b, frame_a))
        {
            return true;
        }
        out_witness = fallback.point_a + (fallback.point_b - fallback.point_a) * 0.5f;
        return true;
    }

    /**
     *  @brief 凸区域两两的穿透 / 面相交判定与公共见证分派
     *  @return 判为重叠时返回 `true` 并回写同一公共见证点；未重叠返回 `false`
     */
    template <typename RegionA, typename RegionB>
    constexpr bool proximity_region_overlap(const RegionA& region_a, const proximity_convex_3d& convex_a,
                                            const RegionB& region_b, const proximity_convex_3d& convex_b,
                                            const ProximityResult& fallback, Position& out_witness) noexcept
    {
        float scale = proximity_convex_scale(convex_a);
        const float scale_b = proximity_convex_scale(convex_b);
        if (scale_b > scale)
        {
            scale = scale_b;
        }
        const float tolerance = geometry_tolerance(scale);
        if constexpr (proximity_is_box_region<RegionA>::value && proximity_is_box_region<RegionB>::value)
        {
            return proximity_box_box_overlap(region_a.frame, region_b.frame, convex_a, convex_b, tolerance, fallback, out_witness);
        }
        else if constexpr (proximity_is_box_region<RegionA>::value)
        {
            return proximity_triangle_box_overlap(convex_b, region_a.frame, tolerance, fallback, out_witness);
        }
        else if constexpr (proximity_is_box_region<RegionB>::value)
        {
            return proximity_triangle_box_overlap(convex_a, region_b.frame, tolerance, fallback, out_witness);
        }
        else
        {
            return proximity_triangle_triangle_overlap(convex_a, convex_b, tolerance, fallback, out_witness);
        }
    }

    /**
     *  @brief 凸区域 × 凸区域对（`Triangle` / `AABB` / `OBB` 两两）
     *  @note 固定顺序枚举：A 的顶点落在 B 内（`contains`）→ B 的顶点落在 A 内 → A 的顶点到 B 的最近点 →
     *        B 的顶点到 A 的最近点 → 边对（A 边下标升序 × B 边下标升序）；严格更小时替换、并列保留先枚举
     *        到的候选，距离降到 0 时提前结束；候选仍为正时再做穿透 / 面相交判定（盒 × 盒 15 轴 SAT、
     *        三角 × 盒 13 轴 SAT、三角 × 三角 11 轴 SAT 加共面边法向补充轴），重叠时统一返回同一公共
     *        见证点（`distance_squared` 严格为 0）。无分配。
     */
    template <typename RegionA, typename RegionB>
    constexpr ProximityResult proximity_region_pair(const RegionA& region_a, const proximity_convex_3d& convex_a,
                                                    const RegionB& region_b, const proximity_convex_3d& convex_b) noexcept
    {
        for (std::size_t index = 0; index < convex_a.vertex_count; ++index)
        {
            const Position& vertex = convex_a.vertices[index];
            if (region_b.contains(vertex))
            {
                return proximity_make(vertex, vertex);
            }
        }
        for (std::size_t index = 0; index < convex_b.vertex_count; ++index)
        {
            const Position& vertex = convex_b.vertices[index];
            if (region_a.contains(vertex))
            {
                return proximity_make(vertex, vertex);
            }
        }

        ProximityResult best = proximity_best_initial();
        for (std::size_t index = 0; index < convex_a.vertex_count; ++index)
        {
            const Position& vertex = convex_a.vertices[index];
            proximity_offer_pair(best, vertex, region_b.closest_point(vertex));
            if (best.distance_squared == 0.0f)
            {
                return best;
            }
        }
        for (std::size_t index = 0; index < convex_b.vertex_count; ++index)
        {
            const Position& vertex = convex_b.vertices[index];
            proximity_offer_pair(best, region_a.closest_point(vertex), vertex);
            if (best.distance_squared == 0.0f)
            {
                return best;
            }
        }
        for (std::size_t edge_a = 0; edge_a < convex_a.edge_count; ++edge_a)
        {
            const std::size_t first_a = convex_a.edges[edge_a][0];
            const std::size_t second_a = convex_a.edges[edge_a][1];
            const proximity_linear_3d linear_a{ convex_a.vertices[first_a], convex_a.vertices[second_a] - convex_a.vertices[first_a], 0.0f, 1.0f };
            for (std::size_t edge_b = 0; edge_b < convex_b.edge_count; ++edge_b)
            {
                const std::size_t first_b = convex_b.edges[edge_b][0];
                const std::size_t second_b = convex_b.edges[edge_b][1];
                const proximity_linear_3d linear_b{ convex_b.vertices[first_b], convex_b.vertices[second_b] - convex_b.vertices[first_b], 0.0f, 1.0f };
                proximity_merge(best, proximity_linear_linear(linear_a, linear_b));
                if (best.distance_squared == 0.0f)
                {
                    return best;
                }
            }
        }
        if (best.distance_squared == 0.0f)
        {
            return best;
        }
        Position witness{};
        if (proximity_region_overlap(region_a, convex_a, region_b, convex_b, best, witness))
        {
            return proximity_make(witness, witness);
        }
        return best;
    }

    /**
     *  @brief 两三角形的最近点对
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult proximity_triangle_triangle_pair(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept
    {
        if (is_degenerate(triangle_a) || is_degenerate(triangle_b))
        {
            return proximity_invalid();
        }
        return proximity_region_pair(proximity_triangle_region<DataStructureA>{ triangle_a }, proximity_extract_convex(triangle_a),
                                     proximity_triangle_region<DataStructureB>{ triangle_b }, proximity_extract_convex(triangle_b));
    }

    /**
     *  @brief 三角形 × `AABB` 对（见证顺序：A = 三角形、B = 盒）
     */
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr ProximityResult proximity_triangle_aabb_pair(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept
    {
        if (is_degenerate(triangle) || is_degenerate(box))
        {
            return proximity_invalid();
        }
        const proximity_box_frame_3d frame = proximity_extract_frame(box);
        return proximity_region_pair(proximity_triangle_region<TriangleDS>{ triangle }, proximity_extract_convex(triangle),
                                     proximity_box_region<AABB<AABBDS>>{ box, frame }, proximity_box_convex(frame));
    }

    /**
     *  @brief 三角形 × `OBB` 对（见证顺序：A = 三角形、B = 盒）
     */
    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult proximity_triangle_obb_pair(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept
    {
        if (is_degenerate(triangle) || is_degenerate(obb))
        {
            return proximity_invalid();
        }
        const proximity_box_frame_3d frame = proximity_extract_frame(obb);
        return proximity_region_pair(proximity_triangle_region<TriangleDS>{ triangle }, proximity_extract_convex(triangle),
                                     proximity_box_region<OBB<OBBDS>>{ obb, frame }, proximity_box_convex(frame));
    }

    /**
     *  @brief 凸区域 × 球（填充球）对：只做 1 次区域最近点查询 `q`；`|center - q|` 在区域 `contains`
     *         容差内取球心；否则 `|q - center| <= radius`（精确判据）时取 `q`；否则取球面上朝 `q` 的点
     */
    template <typename RegionType>
    constexpr ProximityResult proximity_region_sphere_pair(const RegionType& region, const Sphere& sphere) noexcept
    {
        const Position nearest = region.closest_point(sphere.center);
        if (region.contains_from_nearest(sphere.center, nearest))
        {
            return proximity_make(sphere.center, sphere.center);
        }
        const Vec3 center_offset = nearest - sphere.center;
        const float distance_sq = center_offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, sphere.radius * sphere.radius))
        {
            return proximity_make(nearest, nearest);
        }
        const float center_distance = sqrt(distance_sq);
        return proximity_make(nearest, sphere.center + center_offset * (sphere.radius / center_distance));
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult proximity_triangle_sphere_pair(const Triangle<DataStructure>& triangle, const Sphere& sphere) noexcept
    {
        if (is_degenerate(triangle) || is_degenerate(sphere))
        {
            return proximity_invalid();
        }
        return proximity_region_sphere_pair(proximity_triangle_region<DataStructure>{ triangle }, sphere);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult proximity_aabb_sphere_pair(const AABB<DataStructure>& box, const Sphere& sphere) noexcept
    {
        if (is_degenerate(box) || is_degenerate(sphere))
        {
            return proximity_invalid();
        }
        return proximity_region_sphere_pair(proximity_box_region<AABB<DataStructure>>{ box, proximity_extract_frame(box) }, sphere);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult proximity_obb_sphere_pair(const OBB<DataStructure>& obb, const Sphere& sphere) noexcept
    {
        if (is_degenerate(obb) || is_degenerate(sphere))
        {
            return proximity_invalid();
        }
        return proximity_region_sphere_pair(proximity_box_region<OBB<DataStructure>>{ obb, proximity_extract_frame(obb) }, sphere);
    }

    /**
     *  @brief 两 AABB 的最近点对（逐轴解析，不做顶点 / 边对扫描）
     *  @note 逐轴：重叠（含相切）取重叠区间下界并令两侧同坐标；分离取各自朝向对方的边界坐标
     */
    constexpr ProximityResult proximity_aabb_aabb_pair(const AABB<AABBDataStructure::MinMax>& box_a, const AABB<AABBDataStructure::MinMax>& box_b) noexcept
    {
        float coordinate_a[3]{ 0.0f, 0.0f, 0.0f };
        float coordinate_b[3]{ 0.0f, 0.0f, 0.0f };
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            const float min_a = box_a.min[axis];
            const float max_a = box_a.max[axis];
            const float min_b = box_b.min[axis];
            const float max_b = box_b.max[axis];
            const float overlap_low = max(min_a, min_b);
            const float overlap_high = min(max_a, max_b);
            if (overlap_low <= overlap_high)
            {
                coordinate_a[axis] = overlap_low;
                coordinate_b[axis] = overlap_low;
            }
            else if (max_a < min_b)
            {
                coordinate_a[axis] = max_a;
                coordinate_b[axis] = min_b;
            }
            else
            {
                coordinate_a[axis] = min_a;
                coordinate_b[axis] = max_b;
            }
        }
        return proximity_make(Position{ coordinate_a[0], coordinate_a[1], coordinate_a[2] },
                              Position{ coordinate_b[0], coordinate_b[1], coordinate_b[2] });
    }

    /**
     *  @brief `AABB` × `OBB` 对（见证顺序：A = `AABB`、B = `OBB`）
     */
    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult proximity_aabb_obb_pair(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept
    {
        if (is_degenerate(box) || is_degenerate(obb))
        {
            return proximity_invalid();
        }
        const proximity_box_frame_3d frame_a = proximity_extract_frame(box);
        const proximity_box_frame_3d frame_b = proximity_extract_frame(obb);
        return proximity_region_pair(proximity_box_region<AABB<AABBDS>>{ box, frame_a }, proximity_box_convex(frame_a),
                                     proximity_box_region<OBB<OBBDS>>{ obb, frame_b }, proximity_box_convex(frame_b));
    }

    /**
     *  @brief 两 `OBB` 的最近点对（两侧的朝向四元数各只转换一次）
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult proximity_obb_obb_pair(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept
    {
        if (is_degenerate(obb_a) || is_degenerate(obb_b))
        {
            return proximity_invalid();
        }
        const proximity_box_frame_3d frame_a = proximity_extract_frame(obb_a);
        const proximity_box_frame_3d frame_b = proximity_extract_frame(obb_b);
        return proximity_region_pair(proximity_box_region<OBB<DataStructureA>>{ obb_a, frame_a }, proximity_box_convex(frame_a),
                                     proximity_box_region<OBB<DataStructureB>>{ obb_b, frame_b }, proximity_box_convex(frame_b));
    }

    /**
     *  @brief 两球（填充球）的最近点对（解析式）
     *  @note 球心逐位重合取 A 球心；B 球心在 A 内取 B 球心、A 球心在 B 内取 A 球心、相交取 A 球面上朝 B 球心
     *        的点；相离取两球面上相向的两个点
     */
    constexpr ProximityResult proximity_sphere_sphere_pair(const Sphere& sphere_a, const Sphere& sphere_b) noexcept
    {
        if (is_degenerate(sphere_a) || is_degenerate(sphere_b))
        {
            return proximity_invalid();
        }
        const Vec3 center_offset = sphere_b.center - sphere_a.center;
        const float center_distance_sq = center_offset.length_squared();
        if (!(center_distance_sq > 0.0f))
        {
            return proximity_make(sphere_a.center, sphere_a.center);
        }
        const float center_distance = sqrt(center_distance_sq);
        if (::ID::Math::Detail::less_equal(center_distance, sphere_a.radius))
        {
            return proximity_make(sphere_b.center, sphere_b.center);
        }
        if (::ID::Math::Detail::less_equal(center_distance, sphere_b.radius))
        {
            return proximity_make(sphere_a.center, sphere_a.center);
        }
        const Position point_a = sphere_a.center + center_offset * (sphere_a.radius / center_distance);
        if (::ID::Math::Detail::less_equal(center_distance, sphere_a.radius + sphere_b.radius))
        {
            return proximity_make(point_a, point_a);
        }
        const Position point_b = sphere_b.center - center_offset * (sphere_b.radius / center_distance);
        return proximity_make(point_a, point_b);
    }
    // ---------------------------------------------------------------- 视锥相关对
    /**
     *  @brief 视锥区域的访问器：直接转发公开 `contains` / `closest_point`
     */
    struct proximity_frustum_region
    {
        Frustum frustum;

        ID_FORCEINLINE constexpr bool contains(const Position& point) const noexcept
        {
            return ::ID::Math::Geometry3D::contains(frustum, point);
        }

        ID_FORCEINLINE constexpr Position closest_point(const Position& point) const noexcept
        {
            return ::ID::Math::Geometry3D::closest_point(frustum, point);
        }
    };

    /**
     *  @brief 凸多面体（视锥区域 / `Triangle` / `AABB` / `OBB`）的顶点、棱与半空间视图
     *  @note `vertices` 上限 20（视锥三平面交点 `C(6,3)`）、`edges` 上限 15（视锥两平面交线 `C(6,2)`）、
     *        `halfspaces` 上限 6（`Triangle` 用 5 个：自身平面正反两侧 + 3 个面内边半空间）
     */
    struct proximity_polytope_3d
    {
        Position                vertices[20];
        proximity_linear_3d     edges[15];
        frustum_halfspace_3d    halfspaces[6];
        std::size_t             vertex_count;
        std::size_t             edge_count;
        std::size_t             halfspace_count;
    };

    /**
     *  @brief 视锥区域的多面体视图（顶点 + 棱 + 六个半空间）
     *  @param frustum 视锥体（调用方已确认有界：无界视锥的棱端点可为 `±infinity`）
     *  @param tolerance 顶点可行性判定与棱裁剪的绝对容差（`geometry_tolerance(scale)`）
     *  @return 多面体视图；顶点取 `frustum_vertices`、棱取 `frustum_edges`、半空间取 `frustum_halfspaces`
     */
    constexpr proximity_polytope_3d proximity_frustum_polytope(const Frustum& frustum, float tolerance) noexcept
    {
        proximity_polytope_3d polytope{};
        ::ID::Math::Geometry3D::Detail::frustum_halfspaces(frustum, polytope.halfspaces);
        polytope.halfspace_count = ::ID::Math::Geometry3D::Detail::kFrustumPlaneCount;
        polytope.vertex_count = ::ID::Math::Geometry3D::Detail::frustum_vertices(frustum, tolerance, polytope.vertices);
        ::ID::Math::Geometry3D::Detail::frustum_edge_3d frustum_edge_list[::ID::Math::Geometry3D::Detail::kFrustumEdgeLimit]{};
        polytope.edge_count = ::ID::Math::Geometry3D::Detail::frustum_edges(frustum, tolerance, frustum_edge_list);
        for (std::size_t index = 0; index < polytope.edge_count; ++index)
        {
            polytope.edges[index] = proximity_linear_3d{ frustum_edge_list[index].origin, frustum_edge_list[index].direction,
                                                         frustum_edge_list[index].t_min, frustum_edge_list[index].t_max };
        }
        return polytope;
    }

    /**
     *  @brief 凸区域视图（`Triangle` / 盒）的顶点与棱拷入多面体视图（半空间由各图元构造器另行填写）
     */
    constexpr proximity_polytope_3d proximity_polytope_from_convex(const proximity_convex_3d& convex) noexcept
    {
        proximity_polytope_3d polytope{};
        polytope.vertex_count = convex.vertex_count;
        for (std::size_t index = 0; index < convex.vertex_count; ++index)
        {
            polytope.vertices[index] = convex.vertices[index];
        }
        polytope.edge_count = convex.edge_count;
        for (std::size_t edge = 0; edge < convex.edge_count; ++edge)
        {
            const std::size_t first = convex.edges[edge][0];
            const std::size_t second = convex.edges[edge][1];
            polytope.edges[edge] = proximity_linear_3d{ convex.vertices[first], convex.vertices[second] - convex.vertices[first], 0.0f, 1.0f };
        }
        return polytope;
    }

    /**
     *  @brief `Triangle` 的多面体视图：顶点与棱取凸区域视图，半空间为自身平面正反两侧 + 3 个面内边半空间
     *  @note 5 个半空间的交集就是填充三角形（含边界）；面内边半空间的法向为 `cross(三角形法向, 边)`，
     *        按第三个顶点定符号
     */
    template <TriangleDataStructure DataStructure>
    constexpr proximity_polytope_3d proximity_triangle_polytope(const Triangle<DataStructure>& triangle) noexcept
    {
        const proximity_convex_3d convex = proximity_extract_convex(triangle);
        proximity_polytope_3d polytope = proximity_polytope_from_convex(convex);
        const Position& vertex_a = convex.vertices[0];
        const Vec3 normal = (convex.vertices[1] - vertex_a).cross(convex.vertices[2] - vertex_a);
        const float plane_term = normal.dot(vertex_a);
        polytope.halfspaces[0] = frustum_halfspace_3d{ normal, -plane_term };
        polytope.halfspaces[1] = frustum_halfspace_3d{ Vec3{ -normal.x(), -normal.y(), -normal.z() }, plane_term };
        for (std::size_t edge = 0; edge < 3; ++edge)
        {
            const std::size_t first = convex.edges[edge][0];
            const std::size_t second = convex.edges[edge][1];
            const std::size_t third = 3 - first - second;
            Vec3 inward = normal.cross(convex.vertices[second] - convex.vertices[first]);
            if (inward.dot(convex.vertices[third] - convex.vertices[first]) < 0.0f)
            {
                inward = Vec3{ -inward.x(), -inward.y(), -inward.z() };
            }
            polytope.halfspaces[2 + edge] = frustum_halfspace_3d{ inward, -inward.dot(convex.vertices[first]) };
        }
        polytope.halfspace_count = 5;
        return polytope;
    }

    /**
     *  @brief 盒（`AABB` / `OBB`）的多面体视图：顶点与棱取凸区域视图，半空间由局部标架的六个面给出
     *  @note 内侧判据 `dot(normal, x) + offset >= 0`：每个局部轴 `axis` 给出 `-axis`（上界）与 `+axis`（下界）
     *        两个半空间；轴正交单位与半尺寸非负是盒的既有输入前提
     */
    constexpr proximity_polytope_3d proximity_box_polytope(const proximity_box_frame_3d& frame) noexcept
    {
        proximity_polytope_3d polytope = proximity_polytope_from_convex(proximity_box_convex(frame));
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            const Vec3 direction = frame.axis[axis];
            const float half = frame.half_extent[axis];
            const Position positive_center = frame.center + direction * half;
            const Position negative_center = frame.center - direction * half;
            polytope.halfspaces[axis * 2] = frustum_halfspace_3d{ Vec3{ -direction.x(), -direction.y(), -direction.z() }, direction.dot(positive_center) };
            polytope.halfspaces[axis * 2 + 1] = frustum_halfspace_3d{ direction, -direction.dot(negative_center) };
        }
        polytope.halfspace_count = 6;
        return polytope;
    }

    /**
     *  @brief 平面 + `PointAndNormal` / `NormalAndOffset` 自身的容差尺度（与公开 `PlaneCalc` 的构成一致）
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float proximity_plane_scale(const Plane<DataStructure>& plane) noexcept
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
     *  @brief 盒自身的容差尺度（不含额外查询点）
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float proximity_polytope_box_scale(const AABB<DataStructure>& box) noexcept
    {
        const AABB<AABBDataStructure::MinMax> bounds = bounds_of(box);
        return ::ID::Math::Detail::geo_calc_scale(bounds.min, bounds.max);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float proximity_polytope_box_scale(const OBB<DataStructure>& obb) noexcept
    {
        return ::ID::Math::Detail::obb3_scale(obb);
    }

    /**
     *  @brief 俩个凸多面体区域的最近点对（通用特征枚举核）
     *  @param region_a / region_b 两侧区域访问器（提供 `contains` / `closest_point`）
     *  @param polytope_a / polytope_b 两侧的顶点、棱与半空间视图
     *  @param tolerance 穿越判定与边对合并的绝对容差（`geometry_tolerance(scale)`）
     *  @return 两侧的最近点对；候选表为空时返回五字段全 NaN 的结果
     *  @note 候选枚举顺序（严格更小时替换、并列保留先枚举到的候选，距离平方降到 0 时提前结束）：
     *        ① A 的顶点到 B 的最近点；② B 的顶点到 A 的最近点；③ 棱对（`proximity_linear_linear`）；
     *        ④ A 的棱对 B 的半空间、B 的棱对 A 的半空间逐面裁剪，命中则取裁剪区间的进入点作为同一公共点。
     *        凸多面体间距的极小点对必落在「顶点对区域」或「棱对棱」两类特征上（面面平行的退化族
     *        总可移到其边界，边界上至少一侧是顶点或棱）；重叠时若既无顶点落入对方也无棱对距离为 0，
     *        则必有一条棱穿过对方区域，由 ④ 覆盖。两侧见证同点时 `distance_squared` 严格为 0
     */
    template <typename RegionA, typename RegionB>
    constexpr ProximityResult proximity_polytope_pair(const RegionA& region_a, const proximity_polytope_3d& polytope_a,
                                                      const RegionB& region_b, const proximity_polytope_3d& polytope_b,
                                                      float tolerance) noexcept
    {
        const float infinity = std::numeric_limits<float>::infinity();
        ProximityResult best = proximity_best_initial();
        for (std::size_t index = 0; index < polytope_a.vertex_count; ++index)
        {
            const Position vertex = polytope_a.vertices[index];
            proximity_offer_pair(best, vertex, region_b.closest_point(vertex));
        }
        for (std::size_t index = 0; index < polytope_b.vertex_count; ++index)
        {
            const Position vertex = polytope_b.vertices[index];
            proximity_offer_pair(best, region_a.closest_point(vertex), vertex);
        }
        if (!(best.distance_squared == 0.0f))
        {
            for (std::size_t index_a = 0; index_a < polytope_a.edge_count && !(best.distance_squared == 0.0f); ++index_a)
            {
                for (std::size_t index_b = 0; index_b < polytope_b.edge_count; ++index_b)
                {
                    proximity_merge(best, proximity_linear_linear(polytope_a.edges[index_a], polytope_b.edges[index_b]));
                    if (best.distance_squared == 0.0f)
                    {
                        break;
                    }
                }
            }
        }
        if (!(best.distance_squared == 0.0f))
        {
            for (std::size_t index = 0; index < polytope_a.edge_count; ++index)
            {
                const proximity_linear_3d& edge = polytope_a.edges[index];
                float t_near = 0.0f;
                float t_far = 0.0f;
                if (!::ID::Math::Geometry3D::Detail::frustum_clip_interval(polytope_b.halfspaces, polytope_b.halfspace_count, edge.origin, edge.direction,
                                                                         edge.t_min, edge.t_max, tolerance, t_near, t_far))
                {
                    continue;
                }
                const float parameter = ::ID::Math::Detail::geo_scalar_is_finite(t_near) ? t_near : t_far;
                if (!::ID::Math::Detail::geo_scalar_is_finite(parameter))
                {
                    continue;
                }
                const Position common = edge.origin + edge.direction * parameter;
                proximity_offer_pair(best, common, common);
                if (best.distance_squared == 0.0f)
                {
                    break;
                }
            }
        }
        if (!(best.distance_squared == 0.0f))
        {
            for (std::size_t index = 0; index < polytope_b.edge_count; ++index)
            {
                const proximity_linear_3d& edge = polytope_b.edges[index];
                float t_near = 0.0f;
                float t_far = 0.0f;
                if (!::ID::Math::Geometry3D::Detail::frustum_clip_interval(polytope_a.halfspaces, polytope_a.halfspace_count, edge.origin, edge.direction,
                                                                         edge.t_min, edge.t_max, tolerance, t_near, t_far))
                {
                    continue;
                }
                const float parameter = ::ID::Math::Detail::geo_scalar_is_finite(t_near) ? t_near : t_far;
                if (!::ID::Math::Detail::geo_scalar_is_finite(parameter))
                {
                    continue;
                }
                const Position common = edge.origin + edge.direction * parameter;
                proximity_offer_pair(best, common, common);
                if (best.distance_squared == 0.0f)
                {
                    break;
                }
            }
        }
        if (!(best.distance_squared < infinity))
        {
            return proximity_invalid();
        }
        return best;
    }

    /**
     *  @brief 视锥 × 线性图元对（见证顺序：A = 视锥、B = 线性图元）
     *  @note 有界视锥与线性图元相交（六半空间裁剪区间非空）时取区间内最靠近参数 0 的点作为同一公共点；
     *        否则枚举候选（顶点投到线性图元、线性图元到各面的驻点投影、有限定义域端点、棱对棱）；
     *        视锥的 `parameter_a` 为 NaN，`parameter_b` 按获胜见证点在 `proximity_parameter_of` 下给出
     */
    template <typename LinearType>
    constexpr ProximityResult proximity_frustum_linear_pair(const Frustum& frustum, const LinearType& linear_primitive) noexcept
    {
        using ::ID::Math::Detail::abs_value;
        using ::ID::Math::Detail::geo_all_finite;
        using ::ID::Math::Detail::geo_calc_scale;
        using ::ID::Math::Detail::geo_scalar_is_finite;
        using ::ID::Math::Detail::sqrt;
        if (is_degenerate(frustum) || is_degenerate(linear_primitive))
        {
            return proximity_invalid();
        }
        if (!::ID::Math::Geometry3D::Detail::frustum_is_bounded(frustum))
        {
            return proximity_invalid();
        }
        const proximity_linear_3d linear = proximity_extract(linear_primitive);
        const float scale = max(::ID::Math::Geometry3D::Detail::frustum_scale(frustum), geo_calc_scale(linear.origin, linear.direction));
        const float tolerance = geometry_tolerance(scale);
        ::ID::Math::Geometry3D::Detail::frustum_halfspace_3d halfspaces[::ID::Math::Geometry3D::Detail::kFrustumPlaneCount]{};
        ::ID::Math::Geometry3D::Detail::frustum_halfspaces(frustum, halfspaces);

        float t_near = 0.0f;
        float t_far = 0.0f;
        if (::ID::Math::Geometry3D::Detail::frustum_clip_interval(halfspaces, ::ID::Math::Geometry3D::Detail::kFrustumPlaneCount,
                                                                 linear.origin, linear.direction, linear.t_min, linear.t_max, tolerance, t_near, t_far))
        {
            const float parameter = clamp(0.0f, t_near, t_far);
            if (geo_scalar_is_finite(parameter))
            {
                const Position common = linear.origin + linear.direction * parameter;
                ProximityResult result = proximity_make(common, common);
                result.parameter_b = proximity_parameter_of(linear, common);
                return result;
            }
        }

        ProximityResult best = proximity_best_initial();
        Position vertices[::ID::Math::Geometry3D::Detail::kFrustumVertexLimit]{};
        const std::size_t vertex_count = ::ID::Math::Geometry3D::Detail::frustum_vertices(frustum, tolerance, vertices);
        for (std::size_t index = 0; index < vertex_count; ++index)
        {
            const float parameter = proximity_clamped_parameter(linear, vertices[index]);
            if (!geo_scalar_is_finite(parameter))
            {
                continue;
            }
            proximity_offer_pair(best, vertices[index], linear.origin + linear.direction * parameter);
        }
        for (std::size_t index = 0; index < ::ID::Math::Geometry3D::Detail::kFrustumPlaneCount; ++index)
        {
            const Plane<PlaneDataStructure::PointAndNormal>& plane = ::ID::Math::Geometry3D::Detail::frustum_plane(frustum, index);
            const float denominator = plane.normal.dot(linear.direction);
            if (!(abs_value(denominator) > kGeometryRelativeEpsilon * sqrt(plane.normal.length_squared() * linear.direction.length_squared())))
            {
                continue;
            }
            const float parameter = clamp(plane.normal.dot(plane.point - linear.origin) / denominator, linear.t_min, linear.t_max);
            if (!geo_scalar_is_finite(parameter))
            {
                continue;
            }
            const Position point = linear.origin + linear.direction * parameter;
            const Position on_plane = ::ID::Math::Geometry3D::closest_point(plane, point);
            if (!geo_all_finite(on_plane) || !::ID::Math::Geometry3D::Detail::frustum_inside(frustum, on_plane, tolerance))
            {
                continue;
            }
            proximity_offer_pair(best, on_plane, point);
        }
        if (geo_scalar_is_finite(linear.t_min))
        {
            const Position point = linear.origin + linear.direction * linear.t_min;
            proximity_offer_pair(best, ::ID::Math::Geometry3D::closest_point(frustum, point), point);
        }
        if (geo_scalar_is_finite(linear.t_max))
        {
            const Position point = linear.origin + linear.direction * linear.t_max;
            proximity_offer_pair(best, ::ID::Math::Geometry3D::closest_point(frustum, point), point);
        }
        ::ID::Math::Geometry3D::Detail::frustum_edge_3d edge_list[::ID::Math::Geometry3D::Detail::kFrustumEdgeLimit]{};
        const std::size_t edge_count = ::ID::Math::Geometry3D::Detail::frustum_edges(frustum, tolerance, edge_list);
        for (std::size_t index = 0; index < edge_count; ++index)
        {
            const proximity_linear_3d edge{ edge_list[index].origin, edge_list[index].direction, edge_list[index].t_min, edge_list[index].t_max };
            proximity_merge(best, proximity_linear_linear(edge, linear));
        }
        if (!(best.distance_squared < std::numeric_limits<float>::infinity()))
        {
            return proximity_invalid();
        }
        best.parameter_b = proximity_parameter_of(linear, best.point_b);
        return best;
    }

    /**
     *  @brief 视锥 × 平面对（见证顺序：A = 视锥、B = 平面）
     *  @note 平面与视锥的带符号距离在凸多面体上的极值取在顶点上；区间含 0（容差内）时重叠，见证按
     *        「顶点枚举序首个满足 `|signed_distance| <= tol` 的顶点 → 最小 / 最大顶点连线上插值出平面点」
     *        选公共点；否则取极值顶点与其平面投影
     */
    template <PlaneDataStructure DataStructure>
    constexpr ProximityResult proximity_frustum_plane_pair(const Frustum& frustum, const Plane<DataStructure>& plane) noexcept
    {
        using ::ID::Math::Detail::abs_value;
        using ::ID::Math::Detail::geo_all_finite;
        if (is_degenerate(frustum) || is_degenerate(plane))
        {
            return proximity_invalid();
        }
        if (!::ID::Math::Geometry3D::Detail::frustum_is_bounded(frustum))
        {
            return proximity_invalid();
        }
        const float scale = max(::ID::Math::Geometry3D::Detail::frustum_scale(frustum), proximity_plane_scale(plane));
        const float tolerance = geometry_tolerance(scale);
        Position vertices[::ID::Math::Geometry3D::Detail::kFrustumVertexLimit]{};
        const std::size_t count = ::ID::Math::Geometry3D::Detail::frustum_vertices(frustum, tolerance, vertices);
        if (count == 0)
        {
            return proximity_invalid();
        }
        float minimum = ::ID::Math::Geometry3D::signed_distance(plane, vertices[0]);
        float maximum = minimum;
        Position vertex_min = vertices[0];
        Position vertex_max = vertices[0];
        for (std::size_t index = 1; index < count; ++index)
        {
            const float value = ::ID::Math::Geometry3D::signed_distance(plane, vertices[index]);
            if (value < minimum)
            {
                minimum = value;
                vertex_min = vertices[index];
            }
            if (value > maximum)
            {
                maximum = value;
                vertex_max = vertices[index];
            }
        }
        if (!geo_all_finite(minimum, maximum))
        {
            return proximity_invalid();
        }
        if (minimum <= tolerance && maximum >= -tolerance)
        {
            for (std::size_t index = 0; index < count; ++index)
            {
                if (abs_value(::ID::Math::Geometry3D::signed_distance(plane, vertices[index])) <= tolerance)
                {
                    return proximity_make(vertices[index], vertices[index]);
                }
            }
            const float ratio = minimum / (minimum - maximum);
            const Position common = vertex_min + (vertex_max - vertex_min) * ratio;
            return proximity_make(common, common);
        }
        if (maximum < -tolerance)
        {
            return proximity_make(vertex_max, ::ID::Math::Geometry3D::closest_point(plane, vertex_max));
        }
        return proximity_make(vertex_min, ::ID::Math::Geometry3D::closest_point(plane, vertex_min));
    }

    /**
     *  @brief 视锥 × `Triangle` / `AABB` / `OBB` / 视锥 的通用对核（A 侧固定为视锥）
     *  @param frustum 视锥体
     *  @param shape_region 另一侧区域的访问器
     *  @param shape_polytope 另一侧的多面体视图
     *  @param shape_scale 另一侧图元的容差尺度（与公开 `contains` 的构成一致）
     *  @return 两侧的最近点对；任务侧退化、非有限或视锥无界时返回五字段全 NaN 的结果
     *  @note 两侧都建凸多面体视图后走 `proximity_polytope_pair`
     */
    template <typename ShapeRegion>
    constexpr ProximityResult proximity_frustum_polytope_pair(const Frustum& frustum, const ShapeRegion& shape_region,
                                                             const proximity_polytope_3d& shape_polytope, float shape_scale) noexcept
    {
        if (is_degenerate(frustum))
        {
            return proximity_invalid();
        }
        if (!::ID::Math::Geometry3D::Detail::frustum_is_bounded(frustum))
        {
            return proximity_invalid();
        }
        const float scale = max(::ID::Math::Geometry3D::Detail::frustum_scale(frustum), shape_scale);
        const float tolerance = geometry_tolerance(scale);
        const proximity_polytope_3d polytope_a = proximity_frustum_polytope(frustum, tolerance);
        return proximity_polytope_pair(proximity_frustum_region{ frustum }, polytope_a, shape_region, shape_polytope, tolerance);
    }

    template <TriangleDataStructure DataStructure>
    constexpr ProximityResult proximity_frustum_triangle_pair(const Frustum& frustum, const Triangle<DataStructure>& triangle) noexcept
    {
        if (is_degenerate(triangle))
        {
            return proximity_invalid();
        }
        const proximity_convex_3d convex = proximity_extract_convex(triangle);
        return proximity_frustum_polytope_pair(frustum, proximity_triangle_region<DataStructure>{ triangle },
                                             proximity_triangle_polytope(triangle), proximity_convex_scale(convex));
    }

    template <AABBDataStructure DataStructure>
    constexpr ProximityResult proximity_frustum_aabb_pair(const Frustum& frustum, const AABB<DataStructure>& box) noexcept
    {
        if (is_degenerate(box))
        {
            return proximity_invalid();
        }
        const proximity_box_frame_3d frame = proximity_extract_frame(box);
        return proximity_frustum_polytope_pair(frustum, proximity_box_region<AABB<DataStructure>>{ box, frame },
                                             proximity_box_polytope(frame), proximity_polytope_box_scale(box));
    }

    template <OBBDataStructure DataStructure>
    constexpr ProximityResult proximity_frustum_obb_pair(const Frustum& frustum, const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(obb))
        {
            return proximity_invalid();
        }
        const proximity_box_frame_3d frame = proximity_extract_frame(obb);
        return proximity_frustum_polytope_pair(frustum, proximity_box_region<OBB<DataStructure>>{ obb, frame },
                                             proximity_box_polytope(frame), proximity_polytope_box_scale(obb));
    }

    /**
     *  @brief 视锥 × 球（填充球）对
     *  @note 球心落在视锥容差内（`contains`）时见证取球心；否则取视锥上离球心最近点 `q`：
     *        `|q - center| <= radius`（精确判据）时取 `q`，否则 B 侧见证取球面上朝 `q` 的点
     */
    constexpr ProximityResult proximity_frustum_sphere_pair(const Frustum& frustum, const Sphere& sphere) noexcept
    {
        if (is_degenerate(frustum) || is_degenerate(sphere))
        {
            return proximity_invalid();
        }
        if (!::ID::Math::Geometry3D::Detail::frustum_is_bounded(frustum))
        {
            return proximity_invalid();
        }
        const Position nearest = ::ID::Math::Geometry3D::closest_point(frustum, sphere.center);
        if (!::ID::Math::Detail::geo_all_finite(nearest))
        {
            return proximity_invalid();
        }
        if (::ID::Math::Geometry3D::contains(frustum, sphere.center))
        {
            return proximity_make(sphere.center, sphere.center);
        }
        const Vec3 center_offset = nearest - sphere.center;
        const float distance_sq = center_offset.length_squared();
        if (::ID::Math::Detail::less_equal(distance_sq, sphere.radius * sphere.radius))
        {
            return proximity_make(nearest, nearest);
        }
        const float center_distance = sqrt(distance_sq);
        return proximity_make(nearest, sphere.center + center_offset * (sphere.radius / center_distance));
    }

    /**
     *  @brief 两视锥（两个凸多面体区域）的最近点对
     *  @note 两侧都建凸多面体视图后走 `proximity_polytope_pair`；任一侧退化、非有限或无界时返回失败
     */
    constexpr ProximityResult proximity_frustum_frustum_pair(const Frustum& frustum_a, const Frustum& frustum_b) noexcept
    {
        if (is_degenerate(frustum_a) || is_degenerate(frustum_b))
        {
            return proximity_invalid();
        }
        if (!::ID::Math::Geometry3D::Detail::frustum_is_bounded(frustum_a) || !::ID::Math::Geometry3D::Detail::frustum_is_bounded(frustum_b))
        {
            return proximity_invalid();
        }
        const float scale = max(::ID::Math::Geometry3D::Detail::frustum_scale(frustum_a), ::ID::Math::Geometry3D::Detail::frustum_scale(frustum_b));
        const float tolerance = geometry_tolerance(scale);
        const proximity_polytope_3d polytope_a = proximity_frustum_polytope(frustum_a, tolerance);
        const proximity_polytope_3d polytope_b = proximity_frustum_polytope(frustum_b, tolerance);
        if (polytope_a.vertex_count == 0 || polytope_b.vertex_count == 0)
        {
            return proximity_invalid();
        }
        return proximity_polytope_pair(proximity_frustum_region{ frustum_a }, polytope_a,
                                       proximity_frustum_region{ frustum_b }, polytope_b, tolerance);
    }
} // namespace ID::Math::Geometry3D::Detail

namespace ID::Math::Geometry3D
{
    // ---------------------------------------------------------------- 线性 × 线性
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        return Detail::proximity_linear_pair(line_a, line_b);
    }

    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        return closest_points(line_a, line_b).distance_squared;
    }

    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept
    {
        return sqrt(distance_squared(line_a, line_b));
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        return Detail::proximity_linear_pair(line, ray);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        return closest_points(line, ray).distance_squared;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Ray& ray) noexcept
    {
        return sqrt(distance_squared(line, ray));
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        return Detail::proximity_linear_pair(line, segment);
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        return closest_points(line, segment).distance_squared;
    }

    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept
    {
        return sqrt(distance_squared(line, segment));
    }

    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        return Detail::proximity_linear_pair(ray_a, ray_b);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        return closest_points(ray_a, ray_b).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Ray& ray_a, const Ray& ray_b) noexcept
    {
        return sqrt(distance_squared(ray_a, ray_b));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        return Detail::proximity_linear_pair(ray, segment);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        return closest_points(ray, segment).distance_squared;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Segment<DataStructure>& segment) noexcept
    {
        return sqrt(distance_squared(ray, segment));
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        return Detail::proximity_linear_pair(segment_a, segment_b);
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        return closest_points(segment_a, segment_b).distance_squared;
    }

    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept
    {
        return sqrt(distance_squared(segment_a, segment_b));
    }

    // ---------------------------------------------------------------- 线性 × 平面
    template <LineDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Plane<PlaneDS>& plane) noexcept
    {
        return Detail::proximity_linear_plane_pair(line, plane);
    }

    template <LineDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Plane<PlaneDS>& plane) noexcept
    {
        return closest_points(line, plane).distance_squared;
    }

    template <LineDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Plane<PlaneDS>& plane) noexcept
    {
        return sqrt(distance_squared(line, plane));
    }

    template <PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Plane<PlaneDS>& plane) noexcept
    {
        return Detail::proximity_linear_plane_pair(ray, plane);
    }

    template <PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Plane<PlaneDS>& plane) noexcept
    {
        return closest_points(ray, plane).distance_squared;
    }

    template <PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Plane<PlaneDS>& plane) noexcept
    {
        return sqrt(distance_squared(ray, plane));
    }

    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane) noexcept
    {
        return Detail::proximity_linear_plane_pair(segment, plane);
    }

    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane) noexcept
    {
        return closest_points(segment, plane).distance_squared;
    }

    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane) noexcept
    {
        return sqrt(distance_squared(segment, plane));
    }

    // ---------------------------------------------------------------- 线性 × 三角形
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept
    {
        return Detail::proximity_linear_triangle_pair(line, triangle);
    }

    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept
    {
        return closest_points(line, triangle).distance_squared;
    }

    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept
    {
        return sqrt(distance_squared(line, triangle));
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept
    {
        return Detail::proximity_linear_triangle_pair(ray, triangle);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept
    {
        return closest_points(ray, triangle).distance_squared;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept
    {
        return sqrt(distance_squared(ray, triangle));
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept
    {
        return Detail::proximity_linear_triangle_pair(segment, triangle);
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept
    {
        return closest_points(segment, triangle).distance_squared;
    }

    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept
    {
        return sqrt(distance_squared(segment, triangle));
    }

    // ---------------------------------------------------------------- 线性 × AABB
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept
    {
        return Detail::proximity_linear_aabb_pair(line, box);
    }

    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept
    {
        return closest_points(line, box).distance_squared;
    }

    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept
    {
        return sqrt(distance_squared(line, box));
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const AABB<DataStructure>& box) noexcept
    {
        return Detail::proximity_linear_aabb_pair(ray, box);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const AABB<DataStructure>& box) noexcept
    {
        return closest_points(ray, box).distance_squared;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const AABB<DataStructure>& box) noexcept
    {
        return sqrt(distance_squared(ray, box));
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept
    {
        return Detail::proximity_linear_aabb_pair(segment, box);
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept
    {
        return closest_points(segment, box).distance_squared;
    }

    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept
    {
        return sqrt(distance_squared(segment, box));
    }

    // ---------------------------------------------------------------- 线性 × OBB
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept
    {
        return Detail::proximity_linear_obb_pair(line, obb);
    }

    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept
    {
        return closest_points(line, obb).distance_squared;
    }

    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept
    {
        return sqrt(distance_squared(line, obb));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const OBB<DataStructure>& obb) noexcept
    {
        return Detail::proximity_linear_obb_pair(ray, obb);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const OBB<DataStructure>& obb) noexcept
    {
        return closest_points(ray, obb).distance_squared;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const OBB<DataStructure>& obb) noexcept
    {
        return sqrt(distance_squared(ray, obb));
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept
    {
        return Detail::proximity_linear_obb_pair(segment, obb);
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept
    {
        return closest_points(segment, obb).distance_squared;
    }

    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept
    {
        return sqrt(distance_squared(segment, obb));
    }

    // ---------------------------------------------------------------- 线性 × 球
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Sphere& sphere) noexcept
    {
        return Detail::proximity_linear_sphere_pair(line, sphere);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Sphere& sphere) noexcept
    {
        return closest_points(line, sphere).distance_squared;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Sphere& sphere) noexcept
    {
        return sqrt(distance_squared(line, sphere));
    }

    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Sphere& sphere) noexcept
    {
        return Detail::proximity_linear_sphere_pair(ray, sphere);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Sphere& sphere) noexcept
    {
        return closest_points(ray, sphere).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Sphere& sphere) noexcept
    {
        return sqrt(distance_squared(ray, sphere));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructure>& segment, const Sphere& sphere) noexcept
    {
        return Detail::proximity_linear_sphere_pair(segment, sphere);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Sphere& sphere) noexcept
    {
        return closest_points(segment, sphere).distance_squared;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Sphere& sphere) noexcept
    {
        return sqrt(distance_squared(segment, sphere));
    }

    // ---------------------------------------------------------------- 平面 × 平面
    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept
    {
        return Detail::proximity_plane_plane_pair(plane_a, plane_b);
    }

    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept
    {
        return closest_points(plane_a, plane_b).distance_squared;
    }

    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept
    {
        return sqrt(distance_squared(plane_a, plane_b));
    }

    // ---------------------------------------------------------------- 平面 × 三角形 / AABB / OBB
    template <PlaneDataStructure PlaneDS, TriangleDataStructure TriangleDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<PlaneDS>& plane, const Triangle<TriangleDS>& triangle) noexcept
    {
        return Detail::proximity_plane_triangle_pair(plane, triangle);
    }

    template <PlaneDataStructure PlaneDS, TriangleDataStructure TriangleDS>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<PlaneDS>& plane, const Triangle<TriangleDS>& triangle) noexcept
    {
        return closest_points(plane, triangle).distance_squared;
    }

    template <PlaneDataStructure PlaneDS, TriangleDataStructure TriangleDS>
    ID_FORCEINLINE constexpr float distance(const Plane<PlaneDS>& plane, const Triangle<TriangleDS>& triangle) noexcept
    {
        return sqrt(distance_squared(plane, triangle));
    }

    template <PlaneDataStructure PlaneDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<PlaneDS>& plane, const AABB<AABBDS>& box) noexcept
    {
        return Detail::proximity_plane_aabb_pair(plane, box);
    }

    template <PlaneDataStructure PlaneDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<PlaneDS>& plane, const AABB<AABBDS>& box) noexcept
    {
        return closest_points(plane, box).distance_squared;
    }

    template <PlaneDataStructure PlaneDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance(const Plane<PlaneDS>& plane, const AABB<AABBDS>& box) noexcept
    {
        return sqrt(distance_squared(plane, box));
    }

    template <PlaneDataStructure PlaneDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<PlaneDS>& plane, const OBB<OBBDS>& obb) noexcept
    {
        return Detail::proximity_plane_obb_pair(plane, obb);
    }

    template <PlaneDataStructure PlaneDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<PlaneDS>& plane, const OBB<OBBDS>& obb) noexcept
    {
        return closest_points(plane, obb).distance_squared;
    }

    template <PlaneDataStructure PlaneDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const Plane<PlaneDS>& plane, const OBB<OBBDS>& obb) noexcept
    {
        return sqrt(distance_squared(plane, obb));
    }

    // ---------------------------------------------------------------- 平面 × 球
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<DataStructure>& plane, const Sphere& sphere) noexcept
    {
        return Detail::proximity_plane_sphere_pair(plane, sphere);
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<DataStructure>& plane, const Sphere& sphere) noexcept
    {
        return closest_points(plane, sphere).distance_squared;
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Plane<DataStructure>& plane, const Sphere& sphere) noexcept
    {
        return sqrt(distance_squared(plane, sphere));
    }

    // ---------------------------------------------------------------- 三角形 × 三角形 / AABB / OBB
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept
    {
        return Detail::proximity_triangle_triangle_pair(triangle_a, triangle_b);
    }

    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept
    {
        return closest_points(triangle_a, triangle_b).distance_squared;
    }

    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept
    {
        return sqrt(distance_squared(triangle_a, triangle_b));
    }

    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept
    {
        return Detail::proximity_triangle_aabb_pair(triangle, box);
    }

    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept
    {
        return closest_points(triangle, box).distance_squared;
    }

    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept
    {
        return sqrt(distance_squared(triangle, box));
    }

    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept
    {
        return Detail::proximity_triangle_obb_pair(triangle, obb);
    }

    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept
    {
        return closest_points(triangle, obb).distance_squared;
    }

    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept
    {
        return sqrt(distance_squared(triangle, obb));
    }

    // ---------------------------------------------------------------- 三角形 × 球
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructure>& triangle, const Sphere& sphere) noexcept
    {
        return Detail::proximity_triangle_sphere_pair(triangle, sphere);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Sphere& sphere) noexcept
    {
        return closest_points(triangle, sphere).distance_squared;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Sphere& sphere) noexcept
    {
        return sqrt(distance_squared(triangle, sphere));
    }

    // ---------------------------------------------------------------- AABB × AABB / OBB / 球
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        if (is_degenerate(box_a) || is_degenerate(box_b))
        {
            return Detail::proximity_invalid();
        }
        return Detail::proximity_aabb_aabb_pair(bounds_of(box_a), bounds_of(box_b));
    }

    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        return closest_points(box_a, box_b).distance_squared;
    }

    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        return sqrt(distance_squared(box_a, box_b));
    }

    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept
    {
        return Detail::proximity_aabb_obb_pair(box, obb);
    }

    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept
    {
        return closest_points(box, obb).distance_squared;
    }

    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept
    {
        return sqrt(distance_squared(box, obb));
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructure>& box, const Sphere& sphere) noexcept
    {
        return Detail::proximity_aabb_sphere_pair(box, sphere);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Sphere& sphere) noexcept
    {
        return closest_points(box, sphere).distance_squared;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Sphere& sphere) noexcept
    {
        return sqrt(distance_squared(box, sphere));
    }

    // ---------------------------------------------------------------- OBB × OBB / 球
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept
    {
        return Detail::proximity_obb_obb_pair(obb_a, obb_b);
    }

    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept
    {
        return closest_points(obb_a, obb_b).distance_squared;
    }

    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept
    {
        return sqrt(distance_squared(obb_a, obb_b));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructure>& obb, const Sphere& sphere) noexcept
    {
        return Detail::proximity_obb_sphere_pair(obb, sphere);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Sphere& sphere) noexcept
    {
        return closest_points(obb, sphere).distance_squared;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Sphere& sphere) noexcept
    {
        return sqrt(distance_squared(obb, sphere));
    }

    // ---------------------------------------------------------------- 球 × 球
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Sphere& sphere_a, const Sphere& sphere_b) noexcept
    {
        return Detail::proximity_sphere_sphere_pair(sphere_a, sphere_b);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Sphere& sphere_a, const Sphere& sphere_b) noexcept
    {
        return closest_points(sphere_a, sphere_b).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Sphere& sphere_a, const Sphere& sphere_b) noexcept
    {
        return sqrt(distance_squared(sphere_a, sphere_b));
    }

    // ---------------------------------------------------------------- 视锥 × 线性
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Line<DataStructure>& line) noexcept
    {
        return Detail::proximity_frustum_linear_pair(frustum, line);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Line<DataStructure>& line) noexcept
    {
        return closest_points(frustum, line).distance_squared;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Line<DataStructure>& line) noexcept
    {
        return sqrt(distance_squared(frustum, line));
    }

    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Ray& ray) noexcept
    {
        return Detail::proximity_frustum_linear_pair(frustum, ray);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Ray& ray) noexcept
    {
        return closest_points(frustum, ray).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Ray& ray) noexcept
    {
        return sqrt(distance_squared(frustum, ray));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Segment<DataStructure>& segment) noexcept
    {
        return Detail::proximity_frustum_linear_pair(frustum, segment);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Segment<DataStructure>& segment) noexcept
    {
        return closest_points(frustum, segment).distance_squared;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Segment<DataStructure>& segment) noexcept
    {
        return sqrt(distance_squared(frustum, segment));
    }

    // ---------------------------------------------------------------- 视锥 × 平面
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Plane<DataStructure>& plane) noexcept
    {
        return Detail::proximity_frustum_plane_pair(frustum, plane);
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Plane<DataStructure>& plane) noexcept
    {
        return closest_points(frustum, plane).distance_squared;
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Plane<DataStructure>& plane) noexcept
    {
        return sqrt(distance_squared(frustum, plane));
    }

    // ---------------------------------------------------------------- 视锥 × 三角形 / AABB / OBB
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Triangle<DataStructure>& triangle) noexcept
    {
        return Detail::proximity_frustum_triangle_pair(frustum, triangle);
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Triangle<DataStructure>& triangle) noexcept
    {
        return closest_points(frustum, triangle).distance_squared;
    }

    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Triangle<DataStructure>& triangle) noexcept
    {
        return sqrt(distance_squared(frustum, triangle));
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const AABB<DataStructure>& box) noexcept
    {
        return Detail::proximity_frustum_aabb_pair(frustum, box);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const AABB<DataStructure>& box) noexcept
    {
        return closest_points(frustum, box).distance_squared;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const AABB<DataStructure>& box) noexcept
    {
        return sqrt(distance_squared(frustum, box));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const OBB<DataStructure>& obb) noexcept
    {
        return Detail::proximity_frustum_obb_pair(frustum, obb);
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const OBB<DataStructure>& obb) noexcept
    {
        return closest_points(frustum, obb).distance_squared;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const OBB<DataStructure>& obb) noexcept
    {
        return sqrt(distance_squared(frustum, obb));
    }

    // ---------------------------------------------------------------- 视锥 × 球
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Sphere& sphere) noexcept
    {
        return Detail::proximity_frustum_sphere_pair(frustum, sphere);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Sphere& sphere) noexcept
    {
        return closest_points(frustum, sphere).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Sphere& sphere) noexcept
    {
        return sqrt(distance_squared(frustum, sphere));
    }

    // ---------------------------------------------------------------- 视锥 × 视锥
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum_a, const Frustum& frustum_b) noexcept
    {
        return Detail::proximity_frustum_frustum_pair(frustum_a, frustum_b);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum_a, const Frustum& frustum_b) noexcept
    {
        return closest_points(frustum_a, frustum_b).distance_squared;
    }

    ID_FORCEINLINE constexpr float distance(const Frustum& frustum_a, const Frustum& frustum_b) noexcept
    {
        return sqrt(distance_squared(frustum_a, frustum_b));
    }
} // namespace ID::Math::Geometry3D
