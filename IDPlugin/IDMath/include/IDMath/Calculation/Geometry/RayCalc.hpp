#pragma once

/**
 *  二维 / 三维 `Ray` 的图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明同名函数。
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/RayCalcImpl.hpp`。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared`，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Ray.hpp"
#include "IDMath/Geometry/3D/Ray.hpp"

namespace ID::Math::Geometry2D
{
    /**
     *  @brief 射线是否退化
     *  @param ray 待判定射线
     *  @return `direction` 的长度平方不超过 `kGeometryZeroToleranceSquared` 时为 `true`，
     *          零方向与 NaN 分量都算退化
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Ray& ray) noexcept;

    /**
     *  @brief 点是否落在射线上（含边界容差）
     *  @param ray 待判定射线
     *  @param point 待判定点
     *  @return 射线退化时为 `false`；否则严格等价于 `distance_squared(ray, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `origin`、`direction` 与 `point`
     *          全部分量绝对值的最大者
     */
    ID_FORCEINLINE constexpr bool contains(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 射线上离给定点最近的点
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return 参数 `t` 先按投影公式算出再夹到 `[0, +∞)`（不额外引入容差）对应的点；
     *          射线退化时返回两分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position closest_point(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点到射线距离的平方
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return 射线上点为 `0`，否则为 `|point - closest_point(ray, point)|²`；射线退化时为 NaN。内部不开方
     */
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点到射线的距离
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return `sqrt(distance_squared(ray, point))`；射线退化时为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Position& point) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    /**
     *  @brief 射线是否退化
     *  @param ray 待判定射线
     *  @return `direction` 的长度平方不超过 `kGeometryZeroToleranceSquared` 时为 `true`，
     *          零方向与 NaN 分量都算退化
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Ray& ray) noexcept;

    /**
     *  @brief 点是否落在射线上（含边界容差）
     *  @param ray 待判定射线
     *  @param point 待判定点
     *  @return 射线退化时为 `false`；否则严格等价于 `distance_squared(ray, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `origin`、`direction` 与 `point`
     *          全部分量绝对值的最大者
     */
    ID_FORCEINLINE constexpr bool contains(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 射线上离给定点最近的点
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return 参数 `t` 先按投影公式算出再夹到 `[0, +∞)`（不额外引入容差）对应的点；
     *          射线退化时返回三分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position closest_point(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点到射线距离的平方
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return 射线上点为 `0`，否则为 `|point - closest_point(ray, point)|²`；射线退化时为 NaN。内部不开方
     */
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点到射线的距离
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return `sqrt(distance_squared(ray, point))`；射线退化时为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/RayCalcImpl.hpp"
