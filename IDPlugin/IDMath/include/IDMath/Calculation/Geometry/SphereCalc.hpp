#pragma once

/**
 *  三维 `Sphere` 的图元运算声明。
 *
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/SphereCalcImpl.hpp`。
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据按半径为正，
 *  边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Sphere.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"

namespace ID::Math::Geometry3D
{
    /**
     *  @brief 球是否退化
     *  @param sphere 待判定球
     *  @return `!(radius > 0)` 时为 `true`，零半径、负半径与 NaN 半径都算退化
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Sphere& sphere) noexcept;

    /**
     *  @brief 球的轴对齐包围盒
     *  @param sphere 待求球
     *  @return 各轴 `center ± radius` 构造的 `AABB<MinMax>`；不做退化失败（负半径或 NaN 半径按字段直接算）
     */
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Sphere& sphere) noexcept;

    /**
     *  @brief 点是否落在球内（含边界容差）
     *  @param sphere 待判定球
     *  @param point 待判定点
     *  @return 球退化时为 `false`；否则严格等价于 `distance_squared(sphere, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `center`、`radius` 与 `point`
     *          全部分量绝对值的最大者
     */
    ID_FORCEINLINE constexpr bool contains(const Sphere& sphere, const Position& point) noexcept;

    /**
     *  @brief 球体（填充区域）上离给定点最近的点
     *  @param sphere 待求球
     *  @param point 参考点
     *  @return `|point - center|² <= radius²` 时返回 `point` 本身，否则返回
     *          `center + (point - center) * (radius / |point - center|)`；
     *          球退化时返回三分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position closest_point(const Sphere& sphere, const Position& point) noexcept;

    /**
     *  @brief 点到球距离的平方
     *  @param sphere 待求球
     *  @param point 参考点
     *  @return 球内或球面上为 `0`，否则为 `|point - closest_point(sphere, point)|²`；球退化时为 NaN。内部不开方
     */
    ID_FORCEINLINE constexpr float distance_squared(const Sphere& sphere, const Position& point) noexcept;

    /**
     *  @brief 点到球的距离
     *  @param sphere 待求球
     *  @param point 参考点
     *  @return `sqrt(distance_squared(sphere, point))`；球退化时为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Sphere& sphere, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/SphereCalcImpl.hpp"
