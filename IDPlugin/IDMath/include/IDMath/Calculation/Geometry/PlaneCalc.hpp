#pragma once

/**
 *  三维 `Plane` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  平面方程固定为 `dot(normal, x) + offset == 0`（`x` 是空间点坐标），`normal` 不要求单位长度。
 *  实现放在哪里：本头只留声明，特化与运算定义在 `IDMath/Detail/PlaneCalcImpl.hpp`。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared`，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Plane.hpp"

namespace ID::Math::Geometry3D
{
    template <PlaneDataStructure From, PlaneDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Plane<To> convert_structure(const Plane<From>& plane) noexcept;

    /**
     *  @brief 平面是否退化
     *  @param plane 任意表示的平面
     *  @return `normal` 的长度平方不超过 `kGeometryZeroToleranceSquared` 时为 `true`，
     *          零法向量与 NaN 分量都算退化
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 点是否落在平面上（含边界容差）
     *  @param plane 任意表示的平面
     *  @param point 待判定点
     *  @return 平面退化时为 `false`；否则严格等价于 `distance_squared(plane, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`；`PointAndNormal` 的 `scale` 取 `normal`、`plane.point`
     *          与入参 `point`，`NormalAndOffset` 取 `normal`、`offset` 与入参 `point`
     *          全部分量绝对值的最大者
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Plane<DataStructure>& plane, const Position& point) noexcept;

    /**
     *  @brief 平面上离给定点最近的点（正交投影）
     *  @param plane 任意表示的平面
     *  @param point 参考点
     *  @return `point - normal * (signed / dot(normal, normal))`，其中
     *          `signed = dot(normal, point - plane.point)`（`PointAndNormal`）或
     *          `dot(normal, point) + offset`（`NormalAndOffset`）；平面退化时返回三分量均为 NaN 的点
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Plane<DataStructure>& plane, const Position& point) noexcept;

    /**
     *  @brief 点到平面距离的平方
     *  @param plane 任意表示的平面
     *  @param point 参考点
     *  @return `signed² / dot(normal, normal)`（`signed` 的含义同 `closest_point`）；平面退化时为 NaN。
     *          内部不开方
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<DataStructure>& plane, const Position& point) noexcept;

    /**
     *  @brief 点到平面的距离
     *  @param plane 任意表示的平面
     *  @param point 参考点
     *  @return `sqrt(distance_squared(plane, point))`；平面退化时为 NaN
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Plane<DataStructure>& plane, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/PlaneCalcImpl.hpp"
