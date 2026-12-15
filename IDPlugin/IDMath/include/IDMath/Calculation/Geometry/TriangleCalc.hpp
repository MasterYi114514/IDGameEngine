#pragma once

/**
 *  二维 / 三维 `Triangle` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  边向量一律从 `vertex_a` 出发：`edge_ab = vertex_b − vertex_a`、`edge_ac = vertex_c − vertex_a`。
 *  实现放在哪里：本头只留声明，特化与运算定义在 `IDMath/Detail/TriangleCalcImpl.hpp`。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared`，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Triangle.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"

namespace ID::Math::Geometry2D
{
    template <TriangleDataStructure From, TriangleDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Triangle<To> convert_structure(const Triangle<From>& triangle) noexcept;

    /**
     *  @brief 三角形是否退化
     *  @param triangle 待判定三角形
     *  @return 两条边叉积 z 分量的平方不超过 `kGeometryZeroToleranceSquared` 时为 `true`，
     *          共线、重合顶点与 NaN 分量都算退化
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
     *  @brief 点是否落在三角形（含内部与边界）上
     *  @param triangle 任意表示的三角形
     *  @param point 待判定点
     *  @return 三角形退化时为 `false`；否则严格等价于 `distance_squared(triangle, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取三个顶点与 `point` 全部分量绝对值的最大者
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 三角形（填充区域）上离给定点最近的点
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return 用 Voronoi 区域算法求出的最近点：顶点区返回该顶点、边区返回边上的投影、
     *          内部区返回 `point` 本身；三角形退化时返回两分量均为 NaN 的点
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 点到三角形距离的平方
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return 三角形内部或边界上为 `0`，否则为 `|point - closest_point(triangle, point)|²`；
     *          三角形退化时为 NaN。内部不开方
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 点到三角形的距离
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return `sqrt(distance_squared(triangle, point))`；三角形退化时为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 三角形面积
     *  @param triangle 任意表示的三角形
     *  @return `|cross_z(edge_ab, edge_ac)| * 0.5`；三角形退化时为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 点在三角形平面上的重心坐标
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return `Vec3(w_a, w_b, w_c)`，权重和为 `1`（对应顶点 `vertex_a` / `vertex_b` / `vertex_c`）；
     *          三角形退化时返回三分量均为 NaN 的向量
     *  @note 权重不做夹取：`point` 在三角形外时为负值；权重只描述 `point` 在三角形平面上的投影
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 barycentric(const Triangle<DataStructure>& triangle, const Position& point) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <TriangleDataStructure From, TriangleDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Triangle<To> convert_structure(const Triangle<From>& triangle) noexcept;

    /**
     *  @brief 三角形是否退化
     *  @param triangle 待判定三角形
     *  @return 两条边叉积的长度平方不超过 `kGeometryZeroToleranceSquared` 时为 `true`，
     *          共线、重合顶点与 NaN 分量都算退化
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
     *  @brief 点是否落在三角形上（含内部与边界）
     *  @param triangle 任意表示的三角形
     *  @param point 待判定点
     *  @return 三角形退化时为 `false`；否则严格等价于 `distance_squared(triangle, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取三个顶点与 `point` 全部分量绝对值的最大者
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 三角形（填充区域）上离给定点最近的点
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return 先按三角形法向把 `point` 投影到三角形平面，再用 Voronoi 区域算法求最近点：
     *          顶点区返回该顶点、边区返回边上的投影、内部区返回该平面投影点；
     *          三角形退化时返回三分量均为 NaN 的点
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 点到三角形距离的平方
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return 三角形内部或边界上为 `0`，否则为 `|point - closest_point(triangle, point)|²`；
     *          三角形退化时为 NaN。内部不开方
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 点到三角形的距离
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return `sqrt(distance_squared(triangle, point))`；三角形退化时为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Position& point) noexcept;

    /**
     *  @brief 三角形面积
     *  @param triangle 任意表示的三角形
     *  @return `length(cross(edge_ab, edge_ac)) * 0.5`；三角形退化时为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 三角形的单位法向量
     *  @param triangle 任意表示的三角形
     *  @return `normalize(cross(vertex_b - vertex_a, vertex_c - vertex_a))`，按右手定则由顶点环绕顺序
     *          决定朝向；三角形退化时返回三分量均为 NaN 的向量
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 triangle_normal(const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 点在三角形平面上的重心坐标
     *  @param triangle 任意表示的三角形
     *  @param point 参考点
     *  @return `Vec3(w_a, w_b, w_c)`，权重和为 `1`（对应顶点 `vertex_a` / `vertex_b` / `vertex_c`）；
     *          三角形退化时返回三分量均为 NaN 的向量
     *  @note 权重不做夹取：`point` 在三角形外时为负值；先按三角形法向把 `point` 投影到三角形平面再求权重
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 barycentric(const Triangle<DataStructure>& triangle, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/TriangleCalcImpl.hpp"
