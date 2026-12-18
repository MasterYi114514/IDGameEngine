#pragma once

/**
 *  二维 `Polygon` 的图元运算声明。
 *
 *  多边形语义为**填充区域**（不要求凸）：内部判定用奇偶（even-odd）规则，闭合边由尾点连回头点隐含。
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/PolygonCalcImpl.hpp`。
 *
 *  D6 语义：退化 = 顶点数 `< 3` 或任一顶点含 NaN / ±Inf；退化或非有限输入下 `contains` 与
 *  `contains_boundary` / `is_ccw` / `is_convex` / `is_self_intersecting` 返回 `false`，
 *  数值 / 图元查询返回 NaN 分量。共线多边形非退化且 `area == 0`、`signed_area == 0`。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据按顶点数与分量有限性，
 *  边界包含与填充包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Polygon.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Container/Matrix.hpp"

#include <cstddef>
#include <span>

namespace ID::Math::Geometry2D
{
    /**
     *  @brief 多边形是否退化
     *  @param polygon 待判定多边形
     *  @return `vertices.size() < 3` 或任一顶点含 NaN / ±Inf 时为 `true`
     *  @note 不检查重复顶点、共线或自交：共线多边形非退化且 `area == 0`；自交用 `is_self_intersecting` 检测
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Polygon& polygon) noexcept;

    /**
     *  @brief 多边形的轴对齐包围盒
     *  @param polygon 待求多边形
     *  @return 全部顶点逐轴 min / max 构造的 `AABB<MinMax>`；顶点数为 0 时返回各分量均为 NaN 的包围盒
     *          （退化 / 非有限顶点不做退化失败）
     */
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Polygon& polygon) noexcept;

    /**
     *  @brief 多边形边界周长（闭合环）
     *  @param polygon 待求多边形
     *  @return 全部闭合边长之和；多边形退化或非有限输入时返回 NaN
     */
    ID_FORCEINLINE constexpr float perimeter(const Polygon& polygon) noexcept;

    /**
     *  @brief 多边形带符号面积（鞋带公式）
     *  @param polygon 待求多边形
     *  @return `0.5 * Σ (x_i * y_{i+1} - x_{i+1} * y_i)`（闭合边按尾点连回头点计入），
     *          顶点逆时针（CCW）为正、顺时针为负；多边形退化时返回 NaN；共线多边形（非退化）返回 `0`
     */
    ID_FORCEINLINE constexpr float signed_area(const Polygon& polygon) noexcept;

    /**
     *  @brief 多边形是否逆时针环绕
     *  @param polygon 待求多边形
     *  @return `signed_area(polygon) > 0`；多边形退化、非有限输入或面积为 0（共线 / 零面积）时返回 `false`
     */
    ID_FORCEINLINE constexpr bool is_ccw(const Polygon& polygon) noexcept;

    /**
     *  @brief 多边形是否凸
     *  @param polygon 待求多边形
     *  @return 相邻边叉积符号一致（允许连续共线边，即叉积为 0）时为 `true`；多边形退化、非有限输入、
     *          全部顶点共线（没有任何非零转向）或出现相反转向时为 `false`
     *  @note 复杂度 O(n)；按叉积符号判定，不含容差；假定多边形简单（自交多边形请先用
     *        `is_self_intersecting` 检测，其结果对自交输入不保证）
     */
    ID_FORCEINLINE constexpr bool is_convex(const Polygon& polygon) noexcept;

    /**
     *  @brief 多边形的面积加权重心
     *  @param polygon 待求多边形
     *  @return 鞋带公式重心 `Σ(p_i + p_{i+1}) * cross_i / (3 * Σ cross_i)`；多边形退化、
     *          有符号面积为 0（共线 / 零面积）或非有限输入时返回两分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position centroid(const Polygon& polygon) noexcept;

    /**
     *  @brief 多边形边数（等于顶点数，闭合边不重复计入）
     *  @param polygon 待求多边形
     *  @return `polygon.vertices.size()`；O(1)，不判退化（空多边形返回 0）
     */
    ID_FORCEINLINE constexpr std::size_t edge_count(const Polygon& polygon) noexcept;

    /**
     *  @brief 取多边形的一条边
     *  @param polygon 待求多边形
     *  @param index 边下标（`0 <= index < vertices.size()`），边为 `vertices[index] → vertices[(index + 1) % n]`
     *  @return 对应线段；多边形退化或 `index` 越界时返回端点分量均为 NaN 的线段
     */
    ID_FORCEINLINE constexpr Segment<SegmentDataStructure::TwoPoints> edge(const Polygon& polygon, std::size_t index) noexcept;

    /**
     *  @brief 闭合边界上离给定点最近的点（仅边界，不返回内部点）
     *  @param polygon 待求多边形
     *  @param point 参考点
     *  @return 各闭合边上最近点的最小者（零长度边退化为其顶点）；多边形退化或 `point` 非有限时返回
     *          两分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position closest_point_on_boundary(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 点是否落在多边形闭合边界上（仅边界带容差，不含内部）
     *  @param polygon 待判定多边形
     *  @param point 待判定点
     *  @return 多边形退化或 `point` 非有限时为 `false`；否则等价于
     *          `点到闭合边界的距离平方 <= tol * tol`，`tol = geometry_tolerance(scale)`，
     *          `scale` 取全部顶点与 `point` 全部分量绝对值的最大者
     *  @note 填充判定（内部或边界）保留在 `contains`
     */
    ID_FORCEINLINE constexpr bool contains_boundary(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 多边形是否自交
     *  @param polygon 待判定多边形
     *  @return 存在非相邻边对相交（含端点接触与共线重叠）时为 `true`；相邻边共享端点不计；
     *          多边形退化或非有限输入时返回 `false`
     *  @note 复杂度 O(n²)（逐对非相邻边做线段相交检测，按叉积符号判定、不含容差）；零长度边按其顶点参与判定
     */
    ID_FORCEINLINE constexpr bool is_self_intersecting(const Polygon& polygon) noexcept;

    /**
     *  @brief 点是否落在多边形填充区域内（含边界容差）
     *  @param polygon 待判定多边形
     *  @param point 待判定点
     *  @return 多边形退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(polygon, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，
     *          `scale` 取全部顶点与入参点全部分量绝对值的最大者
     *  @note 等价于“点在内部（奇偶规则）或到闭合边界的距离不超过 `tol`”
     */
    ID_FORCEINLINE constexpr bool contains(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 多边形（填充区域）上离给定点最近的点
     *  @param polygon 待求多边形
     *  @param point 参考点
     *  @return 点在内部（奇偶规则）时返回 `point` 本身（逐位相等），否则返回闭合边界（各边）上离 `point`
     *          最近的点；多边形退化或 `point` 非有限时返回两分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position closest_point(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 点到多边形距离的平方
     *  @param polygon 待求多边形
     *  @param point 参考点
     *  @return 内部为 `0`，否则为到闭合边界最近点距离的平方；多边形退化或 `point` 非有限时为 NaN。内部不开方
     */
    ID_FORCEINLINE constexpr float distance_squared(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 点到多边形的距离
     *  @param polygon 待求多边形
     *  @param point 参考点
     *  @return `sqrt(distance_squared(polygon, point))`；多边形退化或 `point` 非有限时为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 多边形面积
     *  @param polygon 待求多边形
     *  @return 鞋带公式 `|Σ (x_i * y_{i+1} − x_{i+1} * y_i)| * 0.5`（闭合边按尾点连回头点计入）；
     *          多边形退化时为 NaN；共线多边形（非退化）返回 `0`
     *  @note 不要求顶点按逆时针排列：鞋带公式取绝对值，顺 / 逆时针给出同一面积
     */
    ID_FORCEINLINE constexpr float area(const Polygon& polygon) noexcept;

    /**
     *  @brief 用 2D 仿射矩阵变换多边形顶点
     *  @param matrix 3x3 仿射矩阵（末行逐位 `(0, 0, 1)` 且全部元素有限）
     *  @param polygon 待变换多边形
     *  @param out 调用方提供的输出缓冲，长度必须等于 `polygon.vertices.size()`
     *  @return 成功写满 `out` 并返回 `true`；尺寸不符、矩阵非仿射、多边形退化或含非有限顶点时返回 `false`
     *  @note 出参理由：多边形顶点由调用方持有生命周期，接口不分配、不返回容器，由调用方复用已有缓冲
     *        （热路径避免分配与复制）；前置校验失败时不修改 `out`；若仿射变换结果溢出为非有限分量，
     *        在写入过程中返回 `false`，此时 `out` 的已写入部分未定义，调用方应丢弃
     */
    ID_FORCEINLINE constexpr bool transformed(const Matrix<float, 3, 3>& matrix, const Polygon& polygon, std::span<Position> out) noexcept;
} // namespace ID::Math::Geometry2D

#include "IDMath/Detail/PolygonCalcImpl.hpp"
