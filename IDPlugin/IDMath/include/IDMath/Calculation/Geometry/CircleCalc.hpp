#pragma once

/**
 *  二维 `Circle` 的图元运算声明。
 *
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/CircleCalcImpl.hpp`。
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据按半径为正，
 *  边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Circle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"

namespace ID::Math::Geometry2D
{
    /**
     *  @brief 圆是否退化
     *  @param circle 待判定圆
     *  @return `!(radius > 0)` 时为 `true`，零半径、负半径与 NaN 半径都算退化
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Circle& circle) noexcept;

    /**
     *  @brief 圆的轴对齐包围盒
     *  @param circle 待求圆
     *  @return 各轴 `center ± radius` 构造的 `AABB<MinMax>`；不做退化失败（负半径或 NaN 半径按字段直接算）
     */
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Circle& circle) noexcept;

    /**
     *  @brief 点是否落在圆内（含边界容差）
     *  @param circle 待判定圆
     *  @param point 待判定点
     *  @return 圆退化时为 `false`；否则严格等价于 `distance_squared(circle, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `center`、`radius` 与 `point`
     *          全部分量绝对值的最大者
     */
    ID_FORCEINLINE constexpr bool contains(const Circle& circle, const Position& point) noexcept;

    /**
     *  @brief 圆盘（填充区域）上离给定点最近的点
     *  @param circle 待求圆
     *  @param point 参考点
     *  @return `|point - center|² <= radius²` 时返回 `point` 本身，否则返回
     *          `center + (point - center) * (radius / |point - center|)`；
     *          圆退化时返回两分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position closest_point(const Circle& circle, const Position& point) noexcept;

    /**
     *  @brief 点到圆距离的平方
     *  @param circle 待求圆
     *  @param point 参考点
     *  @return 圆内或圆周上为 `0`，否则为 `|point - closest_point(circle, point)|²`；圆退化时为 NaN。内部不开方
     */
    ID_FORCEINLINE constexpr float distance_squared(const Circle& circle, const Position& point) noexcept;

    /**
     *  @brief 点到圆的距离
     *  @param circle 待求圆
     *  @param point 参考点
     *  @return `sqrt(distance_squared(circle, point))`；圆退化时为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Circle& circle, const Position& point) noexcept;
} // namespace ID::Math::Geometry2D

#include "IDMath/Detail/CircleCalcImpl.hpp"
