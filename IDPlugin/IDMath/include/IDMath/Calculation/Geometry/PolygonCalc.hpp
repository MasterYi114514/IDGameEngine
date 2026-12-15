#pragma once

/**
 *  二维 `Polygon` 的图元运算声明。
 *
 *  多边形语义为**填充区域**（不要求凸）：内部判定用奇偶（even-odd）规则，闭合边由尾点连回头点隐含。
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/PolygonCalcImpl.hpp`。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据按顶点数，
 *  边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Polygon.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"

namespace ID::Math::Geometry2D
{
    /**
     *  @brief 多边形是否退化
     *  @param polygon 待判定多边形
     *  @return `vertices.size() < 3` 时为 `true`
     *  @note 不检查重复顶点、共线或自交：这些输入仍按填充区域语义处理（`area` 可能为 0）
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Polygon& polygon) noexcept;

    /**
     *  @brief 多边形的轴对齐包围盒
     *  @param polygon 待求多边形
     *  @return 全部顶点逐轴 min / max 构造的 `AABB<MinMax>`；顶点数为 0 时返回各分量均为 NaN 的包围盒
     */
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Polygon& polygon) noexcept;

    /**
     *  @brief 点是否落在多边形填充区域内（含边界容差）
     *  @param polygon 待判定多边形
     *  @param point 待判定点
     *  @return 多边形退化时为 `false`；否则严格等价于 `distance_squared(polygon, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取全部顶点与入参点全部分量绝对值的最大者
     *  @note 等价于“点在内部（奇偶规则）或到闭合边界的距离不超过 `tol`”
     */
    ID_FORCEINLINE constexpr bool contains(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 多边形（填充区域）上离给定点最近的点
     *  @param polygon 待求多边形
     *  @param point 参考点
     *  @return 点在内部（奇偶规则）时返回 `point` 本身，否则返回闭合边界（各边）上离 `point` 最近的点；
     *          多边形退化时返回两分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position closest_point(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 点到多边形距离的平方
     *  @param polygon 待求多边形
     *  @param point 参考点
     *  @return 内部为 `0`，否则为到闭合边界最近点距离的平方；多边形退化时为 NaN。内部不开方
     */
    ID_FORCEINLINE constexpr float distance_squared(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 点到多边形的距离
     *  @param polygon 待求多边形
     *  @param point 参考点
     *  @return `sqrt(distance_squared(polygon, point))`；多边形退化时为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Polygon& polygon, const Position& point) noexcept;

    /**
     *  @brief 多边形面积
     *  @param polygon 待求多边形
     *  @return 鞋带公式 `|Σ (x_i * y_{i+1} − x_{i+1} * y_i)| * 0.5`（闭合边按尾点连回头点计入）；
     *          顶点数少于 3 时为 NaN
     *  @note 不要求顶点按逆时针排列：鞋带公式取绝对值，顺 / 逆时针给出同一面积
     */
    ID_FORCEINLINE constexpr float area(const Polygon& polygon) noexcept;
} // namespace ID::Math::Geometry2D

#include "IDMath/Detail/PolygonCalcImpl.hpp"
