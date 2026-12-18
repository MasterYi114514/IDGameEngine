#pragma once

/**
 *  二维 / 三维 `Triangle` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  边向量一律从 `vertex_a` 出发：`edge_ab = vertex_b − vertex_a`、`edge_ac = vertex_c − vertex_a`。
 *  实现放在哪里：本头只留声明，特化与运算定义在 `IDMath/Detail/TriangleCalcImpl.hpp`。
 *
 *  D6 语义：退化判据用尺度无关相对判据 `|ab × ac| <= kGeometryRelativeEpsilon * |ab| * |ac|`
 *  （2D 为叉积标量绝对值），并覆盖任一分量含 NaN / ±Inf 的输入；退化或非有限输入下
 *  `contains` 返回 `false`，其余数值 / 图元查询返回 NaN 分量。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用相对判据与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include <cstddef>
#include <type_traits>

#include "IDMath/Geometry/2D/Triangle.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/3D/Plane.hpp"

namespace ID::Math::Geometry2D
{
    /**
     *  三角形的三条边（纯数据小 POD）：`ab` = a → b、`bc` = b → c、`ca` = c → a。
     *  由 `edges(triangle)` 按值返回，不做分配。
     */
    struct TriangleEdges
    {
        Segment<SegmentDataStructure::TwoPoints> ab;
        Segment<SegmentDataStructure::TwoPoints> bc;
        Segment<SegmentDataStructure::TwoPoints> ca;
    };

    static_assert(std::is_trivially_copyable_v<TriangleEdges> && std::is_standard_layout_v<TriangleEdges>,
                  "TriangleEdges 必须是平凡可拷贝的 standard layout 小 POD");

    template <TriangleDataStructure From, TriangleDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Triangle<To> convert_structure(const Triangle<From>& triangle) noexcept;

    /**
     *  @brief 三角形是否退化
     *  @param triangle 待判定三角形
     *  @return 任一分量含 NaN / ±Inf，或 `|cross_z(edge_ab, edge_ac)| <= kGeometryRelativeEpsilon * |edge_ab| * |edge_ac|`
     *          时返回 `true`（尺度无关相对判据；共线与重合顶点都算退化）
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的轴对齐包围盒
     *  @param triangle 任意表示的三角形
     *  @return 三个顶点逐轴 min / max 构造的 `AABB<MinMax>`；退化三角形不做退化失败
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的周长
     *  @param triangle 任意表示的三角形
     *  @return `|b - a| + |c - b| + |a - c|`；三角形退化或非有限输入时返回 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float perimeter(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 枚举三角形的三条边
     *  @param triangle 任意表示的三角形
     *  @return `TriangleEdges`：`ab` = a→b、`bc` = b→c、`ca` = c→a；三角形退化或非有限输入时
     *          三条边的端点分量均为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr TriangleEdges edges(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 取三角形的一条边
     *  @param triangle 任意表示的三角形
     *  @param index 边下标：`0` = a→b、`1` = b→c、`2` = c→a
     *  @return 对应边；三角形退化、非有限输入或 `index` 不在 `{0, 1, 2}` 时返回端点分量均为 NaN 的线段
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Segment<SegmentDataStructure::TwoPoints> edge(const Triangle<DataStructure>& triangle, std::size_t index) noexcept;

    /**
     *  @brief 三角形的带符号面积（二维）
     *  @param triangle 任意表示的三角形
     *  @return `cross_z(edge_ab, edge_ac) * 0.5`，顶点逆时针排列（CCW）时为正、顺时针为负；
     *          三角形退化或非有限输入时返回 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float signed_area(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的内心（内切圆圆心）
     *  @param triangle 任意表示的三角形
     *  @return 按对边长度加权的顶点平均：`(a * |bc| + b * |ca| + c * |ab|) / (|bc| + |ca| + |ab|)`；
     *          三角形退化或非有限输入时返回两分量均为 NaN 的点
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position incenter(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的外心（外接圆圆心）
     *  @param triangle 任意表示的三角形
     *  @return 三角形所在平面内到三顶点等距的点；三角形退化、非有限输入、或解算分母非有限 / 非正时
     *          返回两分量均为 NaN 的点
     *  @note 解的是 `(center - a) · (b - a) = |b - a|² / 2` 与 `(center - a) · (c - a) = |c - a|² / 2`
     *        组成的 2x2 线性方程组，内积形式对 2D 顶点直接成立
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position circumcenter(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形质量度量（形状质量）
     *  @param triangle 任意表示的三角形
     *  @return `4√3 * area / (a² + b² + c²)`（`a` / `b` / `c` 为三条边长），取值夹到 `[0, 1]`，
     *          等边三角形为 `1`，越扁越接近 `0`；三角形退化或非有限输入时返回 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float quality(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 点是否落在三角形（含内部与边界）上
     *  @param triangle 任意表示的三角形
     *  @param point 待判定点
     *  @return 三角形退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(triangle, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，
     *          `scale` 取三个顶点与 `point` 全部分量绝对值的最大者
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 三角形（填充区域）上离给定点最近的点
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return 用 Voronoi 区域算法求出的最近点：顶点区返回该顶点、边区返回边上的投影、
     *          内部区返回 `point` 本身；三角形退化或 `point` 非有限时返回两分量均为 NaN 的点
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 点到三角形距离的平方
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return 三角形内部或边界上为 `0`，否则为 `|point - closest_point(triangle, point)|²`；
     *          三角形退化或 `point` 非有限时为 NaN。内部不开方
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 点到三角形的距离
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return `sqrt(distance_squared(triangle, point))`；三角形退化或 `point` 非有限时为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 三角形面积
     *  @param triangle 任意表示的三角形
     *  @return `|cross_z(edge_ab, edge_ac)| * 0.5`；三角形退化或非有限输入时为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 点在三角形平面上的重心坐标
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return `Vec3(w_a, w_b, w_c)`，权重和为 `1`（对应顶点 `vertex_a` / `vertex_b` / `vertex_c`）；
     *          三角形退化或 `point` 非有限时返回三分量均为 NaN 的向量
     *  @note 权重不做夹取：`point` 在三角形外时为负值；权重只描述 `point` 在三角形平面上的投影
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 barycentric(const Triangle<DataStructure>& triangle, const Position& point) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    /**
     *  三角形的三条边（纯数据小 POD）：`ab` = a → b、`bc` = b → c、`ca` = c → a。
     *  由 `edges(triangle)` 按值返回，不做分配。
     */
    struct TriangleEdges
    {
        Segment<SegmentDataStructure::TwoPoints> ab;
        Segment<SegmentDataStructure::TwoPoints> bc;
        Segment<SegmentDataStructure::TwoPoints> ca;
    };

    static_assert(std::is_trivially_copyable_v<TriangleEdges> && std::is_standard_layout_v<TriangleEdges>,
                  "TriangleEdges 必须是平凡可拷贝的 standard layout 小 POD");

    template <TriangleDataStructure From, TriangleDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Triangle<To> convert_structure(const Triangle<From>& triangle) noexcept;

    /**
     *  @brief 三角形是否退化
     *  @param triangle 待判定三角形
     *  @return 任一分量含 NaN / ±Inf，或 `|cross(edge_ab, edge_ac)| <= kGeometryRelativeEpsilon * |edge_ab| * |edge_ac|`
     *          时返回 `true`（尺度无关相对判据；共线与重合顶点都算退化）
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的轴对齐包围盒
     *  @param triangle 任意表示的三角形
     *  @return 三个顶点逐轴 min / max 构造的 `AABB<MinMax>`；退化三角形不做退化失败
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的周长
     *  @param triangle 任意表示的三角形
     *  @return `|b - a| + |c - b| + |a - c|`；三角形退化或非有限输入时返回 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float perimeter(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 枚举三角形的三条边
     *  @param triangle 任意表示的三角形
     *  @return `TriangleEdges`：`ab` = a→b、`bc` = b→c、`ca` = c→a；三角形退化或非有限输入时
     *          三条边的端点分量均为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr TriangleEdges edges(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 取三角形的一条边
     *  @param triangle 任意表示的三角形
     *  @param index 边下标：`0` = a→b、`1` = b→c、`2` = c→a
     *  @return 对应边；三角形退化、非有限输入或 `index` 不在 `{0, 1, 2}` 时返回端点分量均为 NaN 的线段
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Segment<SegmentDataStructure::TwoPoints> edge(const Triangle<DataStructure>& triangle, std::size_t index) noexcept;

    /**
     *  @brief 由三角形所在平面构造平面
     *  @param triangle 任意表示的三角形
     *  @return `Plane<PointAndNormal>`：`point = vertex_a`、`normal = triangle_normal(triangle)`（单位法向，
     *          由顶点环绕顺序按右手定则决定朝向）；三角形退化或非有限输入时返回位置与法向均为 NaN 的平面
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Plane<PlaneDataStructure::PointAndNormal> plane_of(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的内心（内切球 / 内切圆圆心）
     *  @param triangle 任意表示的三角形
     *  @return 按对边长度加权的顶点平均：`(a * |bc| + b * |ca| + c * |ab|) / (|bc| + |ca| + |ab|)`；
     *          三角形退化或非有限输入时返回三分量均为 NaN 的点
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position incenter(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的外心（外接圆圆心）
     *  @param triangle 任意表示的三角形
     *  @return 三角形所在平面内到三顶点等距的点；三角形退化、非有限输入、或解算分母非有限 / 非正时
     *          返回三分量均为 NaN 的点
     *  @note 解的是 `(center - a) · (b - a) = |b - a|² / 2` 与 `(center - a) · (c - a) = |c - a|² / 2`
     *        组成的 2x2 线性方程组，结果落在 `a + span(edge_ab, edge_ac)` 平面内
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position circumcenter(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形质量度量（形状质量）
     *  @param triangle 任意表示的三角形
     *  @return `4√3 * area / (a² + b² + c²)`（`a` / `b` / `c` 为三条边长），取值夹到 `[0, 1]`，
     *          等边三角形为 `1`，越扁越接近 `0`；三角形退化或非有限输入时返回 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float quality(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 点是否落在三角形上（含内部与边界）
     *  @param triangle 任意表示的三角形
     *  @param point 待判定点
     *  @return 三角形退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(triangle, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，
     *          `scale` 取三个顶点与 `point` 全部分量绝对值的最大者
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 三角形（填充区域）上离给定点最近的点
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return 先按三角形法向把 `point` 投影到三角形平面，再用 Voronoi 区域算法求最近点：
     *          顶点区返回该顶点、边区返回边上的投影、内部区返回该平面投影点；
     *          三角形退化或 `point` 非有限时返回三分量均为 NaN 的点
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 点到三角形距离的平方
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return 三角形内部或边界上为 `0`，否则为 `|point - closest_point(triangle, point)|²`；
     *          三角形退化或 `point` 非有限时为 NaN。内部不开方
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 点到三角形的距离
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return `sqrt(distance_squared(triangle, point))`；三角形退化或 `point` 非有限时为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 三角形面积
     *  @param triangle 任意表示的三角形
     *  @return `length(cross(edge_ab, edge_ac)) * 0.5`；三角形退化或非有限输入时为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的单位法向量
     *  @param triangle 任意表示的三角形
     *  @return `normalize(cross(vertex_b - vertex_a, vertex_c - vertex_a))`，按右手定则由顶点环绕顺序
     *          决定朝向；三角形退化或非有限输入时返回三分量均为 NaN 的向量
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 triangle_normal(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 点在三角形平面上的重心坐标
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return `Vec3(w_a, w_b, w_c)`，权重和为 `1`（对应顶点 `vertex_a` / `vertex_b` / `vertex_c`）；
     *          三角形退化或 `point` 非有限时返回三分量均为 NaN 的向量
     *  @note 权重不做夹取：`point` 在三角形外时为负值；先按三角形法向把 `point` 投影到三角形平面再求权重
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 barycentric(const Triangle<DataStructure>& triangle, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/TriangleCalcImpl.hpp"
