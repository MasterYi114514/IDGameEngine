#pragma once

/**
 *  二维 `Circle` 的图元运算声明。
 *
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/CircleCalcImpl.hpp`。
 *
 *  D6 语义：退化 = `!(radius > 0)` 或任一分量含 NaN / ±Inf（零 / 负 / NaN / ±Inf 半径退化）；
 *  退化或非有限输入下 `contains` 返回 `false`，数值 / 图元查询返回 NaN 分量。
 *
 *  开方说明：`closest_point`、`closest_point_on_boundary` 对外部点各含一次 `sqrt`；
 *  **本类型 `distance_squared` 对圆外点也内部含一次开方**（`(|p - c| - r)²`），不是无开方公式。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据按半径为正与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Circle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Container/Matrix.hpp"

namespace ID::Math::Geometry2D
{
    /**
     *  @brief 圆是否退化
     *  @param circle 待判定圆
     *  @return `!(radius > 0)` 或任一分量含 NaN / ±Inf 时为 `true`：零半径、负半径、NaN / ±Inf 半径
     *          与含非有限分量的中心都算退化（正半径不套用零容差，`1e-7` 仍合法）
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Circle& circle) noexcept;

    /**
     *  @brief 圆的轴对齐包围盒
     *  @param circle 待求圆
     *  @return 各轴 `center ± radius` 构造的 `AABB<MinMax>`；不做退化失败（负半径或 NaN 半径按字段直接算）
     */
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Circle& circle) noexcept;

    /**
     *  @brief 圆面积
     *  @param circle 待求圆
     *  @return `π * radius²`；圆退化或非有限输入时返回 NaN
     */
    ID_FORCEINLINE constexpr float area(const Circle& circle) noexcept;

    /**
     *  @brief 圆周长
     *  @param circle 待求圆
     *  @return `2 * π * radius`；圆退化或非有限输入时返回 NaN
     */
    ID_FORCEINLINE constexpr float circumference(const Circle& circle) noexcept;

    /**
     *  @brief 圆直径
     *  @param circle 待求圆
     *  @return `2 * radius`；圆退化或非有限输入时返回 NaN
     */
    ID_FORCEINLINE constexpr float diameter(const Circle& circle) noexcept;

    /**
     *  @brief 点是否落在圆内（含边界容差）
     *  @param circle 待判定圆
     *  @param point 待判定点
     *  @return 圆退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(circle, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，
     *          `scale` 取 `center`、`radius` 与 `point` 全部分量绝对值的最大者
     */
    ID_FORCEINLINE constexpr bool contains(const Circle& circle, const Position& point) noexcept;

    /**
     *  @brief 圆周上离给定点最近的点（仅边界，不返回圆内点）
     *  @param circle 待求圆
     *  @param point 参考点
     *  @return `center + (point - center) * (radius / |point - center|)`；点与圆心重合（`|point - center|² == 0`）
     *          时约定返回 `center + (radius, 0)`（局部 +X 方向的边界点）；圆退化或 `point` 非有限时返回
     *          两分量均为 NaN 的点
     *  @note 外部点内部含一次 `sqrt`
     */
    ID_FORCEINLINE constexpr Position closest_point_on_boundary(const Circle& circle, const Position& point) noexcept;

    /**
     *  @brief 圆盘（填充区域）上离给定点最近的点
     *  @param circle 待求圆
     *  @param point 参考点
     *  @return `|point - center|² <= radius²` 时返回 `point` 本身，否则返回
     *          `center + (point - center) * (radius / |point - center|)`；
     *          圆退化或 `point` 非有限时返回两分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position closest_point(const Circle& circle, const Position& point) noexcept;

    /**
     *  @brief 点到圆距离的平方
     *  @param circle 待求圆
     *  @param point 参考点
     *  @return 圆内或圆周上为 `0`，圆外点为 `(|point - center| - radius)²`；圆退化或 `point` 非有限时为 NaN
     *  @note **本类型 `distance_squared` 对圆外点内部含一次开方**（需要 `|point - center|`），
     *        不是无开方公式
     */
    ID_FORCEINLINE constexpr float distance_squared(const Circle& circle, const Position& point) noexcept;

    /**
     *  @brief 点到圆的距离
     *  @param circle 待求圆
     *  @param point 参考点
     *  @return `sqrt(distance_squared(circle, point))`；圆退化或 `point` 非有限时为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Circle& circle, const Position& point) noexcept;

    /**
     *  @brief 用 2D 仿射矩阵变换圆
     *  @param matrix 3x3 仿射矩阵（末行逐位 `(0, 0, 1)` 且全部元素有限）
     *  @param circle 待变换圆
     *  @return 新圆：`center` 走仿射点变换，`radius = radius * s`，其中 `s` 为线性部分的列长
     *  @note 仅当线性部分是 `s * R`（`s > 0` 均匀缩放 + 旋转，`R` 正交且 `det(R) = +1`）时成功；
     *        判据为两列等长且正交（相对容差 `kGeometryRelativeEpsilon`）且行列式 `> 0`。
     *        非均匀缩放、剪切、镜像（`det <= 0`）、矩阵非仿射、圆退化或任一分量非有限时返回
     *        圆心两分量与半径均为 NaN 的圆
     */
    ID_FORCEINLINE constexpr Circle transformed(const Matrix<float, 3, 3>& matrix, const Circle& circle) noexcept;
} // namespace ID::Math::Geometry2D

#include "IDMath/Detail/CircleCalcImpl.hpp"
