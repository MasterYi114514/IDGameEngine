#pragma once

/**
 *  二维 / 三维 `Ray` 的图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明同名函数。
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/RayCalcImpl.hpp`。
 *
 *  规范参数：`Ray` 的参数域为 `[0, +∞)`，`o = origin`、`d = direction`；
 *  `point_at` / `parameter_of` 是纯参数映射，不夹取参数（`closest_point` 才夹到 `[0, +∞)`）。
 *
 *  D6 语义：退化或含非有限分量（NaN / ±Inf）的输入下，`contains` 返回 `false`，
 *  其余数值 / 图元查询返回 NaN 分量。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared` 与分量有限性，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Ray.hpp"
#include "IDMath/Geometry/3D/Ray.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"

namespace ID::Math::Geometry2D
{
    /**
     *  @brief 射线是否退化
     *  @param ray 待判定射线
     *  @return `origin` / `direction` 任一分量含 NaN / ±Inf，或 `direction` 的长度平方不超过
     *          `kGeometryZeroToleranceSquared` 时为 `true`
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Ray& ray) noexcept;

    /**
     *  @brief 规范化表示的射线起点（`origin`）
     *  @return `ray.origin`；非有限输入按字段传播，不做退化校验
     */
    ID_FORCEINLINE constexpr Position origin_of(const Ray& ray) noexcept;

    /**
     *  @brief 规范化表示的方向向量（`direction`）
     *  @return `ray.direction`；不要求单位长度，不校验退化
     */
    ID_FORCEINLINE constexpr Vec2 direction_of(const Ray& ray) noexcept;

    /**
     *  @brief 射线参数点：`origin + direction * t`
     *  @param ray 待求射线
     *  @param t 参数（射线参数域 `[0, +∞)`，本函数不夹取）
     *  @return 参数对应的点；射线退化或 `t` 非有限时返回两分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position point_at(const Ray& ray, float t) noexcept;

    /**
     *  @brief 点在射线所在直线上的投影参数
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return `t = dot(point - origin, direction) / dot(direction, direction)`，不夹取；
     *          射线退化或 `point` 非有限时返回 NaN
     */
    ID_FORCEINLINE constexpr float parameter_of(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点是否落在射线上（含边界容差）
     *  @param ray 待判定射线
     *  @param point 待判定点
     *  @return 射线退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(ray, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取 `origin`、`direction` 与 `point` 全部分量绝对值的最大者
     */
    ID_FORCEINLINE constexpr bool contains(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 射线上离给定点最近的点
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return 参数 `t` 先按投影公式算出再夹到 `[0, +∞)`（不额外引入容差）对应的点；
     *          射线退化或 `point` 非有限时返回两分量均为 NaN 的点
     *  @note 投影参数是 NaN（含非有限输入）时保持 NaN 传播，不归零
     */
    ID_FORCEINLINE constexpr Position closest_point(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点到射线距离的平方
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return 射线上点为 `0`，否则为 `|point - closest_point(ray, point)|²`；射线退化或非有限输入为 NaN。
     *          内部不开方
     */
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点到射线的距离
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return `sqrt(distance_squared(ray, point))`；射线退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点到射线所在直线的带符号距离
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return `cross(direction, point - origin) / |direction|`；正值在方向左侧（`ccw(direction)` 侧），
     *          与参数域无关（射线反向延长线上的点同样按所在直线计算）；
     *          射线退化或任一分量非有限时返回 NaN
     */
    ID_FORCEINLINE constexpr float signed_distance(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 射线方向左侧的单位逆时针法向
     *  @param ray 待求射线
     *  @return `ccw(direction) / |direction| = (-dy, dx) / |d|`；射线退化或非有限输入时
     *          返回两分量均为 NaN 的向量
     */
    ID_FORCEINLINE constexpr Vec2 left_normal(const Ray& ray) noexcept;

    /**
     *  @brief 点相对射线所在直线的侧分类
     *  @param ray 待求射线
     *  @param point 待分类点
     *  @param tolerance 边界容差，由调用方按 `geometry_tolerance(scale)` 传入
     *  @return `|signed_distance| <= tolerance` 为 `PlaneSide::OnPlane`，正值侧为 `Positive`
     *  @note 退化或非有限输入无有效分类（比较全部不成立，返回 `OnPlane`），调用方先判退化
     */
    ID_FORCEINLINE constexpr PlaneSide side_of(const Ray& ray, const Position& point, float tolerance) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    /**
     *  @brief 射线是否退化
     *  @param ray 待判定射线
     *  @return `origin` / `direction` 任一分量含 NaN / ±Inf，或 `direction` 的长度平方不超过
     *          `kGeometryZeroToleranceSquared` 时为 `true`
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Ray& ray) noexcept;

    /**
     *  @brief 规范化表示的射线起点（`origin`）
     *  @return `ray.origin`；非有限输入按字段传播，不做退化校验
     */
    ID_FORCEINLINE constexpr Position origin_of(const Ray& ray) noexcept;

    /**
     *  @brief 规范化表示的方向向量（`direction`）
     *  @return `ray.direction`；不要求单位长度，不校验退化
     */
    ID_FORCEINLINE constexpr Vec3 direction_of(const Ray& ray) noexcept;

    /**
     *  @brief 射线参数点：`origin + direction * t`
     *  @param ray 待求射线
     *  @param t 参数（射线参数域 `[0, +∞)`，本函数不夹取）
     *  @return 参数对应的点；射线退化或 `t` 非有限时返回三分量均为 NaN 的点
     */
    ID_FORCEINLINE constexpr Position point_at(const Ray& ray, float t) noexcept;

    /**
     *  @brief 点在射线所在直线上的投影参数
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return `t = dot(point - origin, direction) / dot(direction, direction)`，不夹取；
     *          射线退化或 `point` 非有限时返回 NaN
     */
    ID_FORCEINLINE constexpr float parameter_of(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点是否落在射线上（含边界容差）
     *  @param ray 待判定射线
     *  @param point 待判定点
     *  @return 射线退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(ray, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取 `origin`、`direction` 与 `point` 全部分量绝对值的最大者
     */
    ID_FORCEINLINE constexpr bool contains(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 射线上离给定点最近的点
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return 参数 `t` 先按投影公式算出再夹到 `[0, +∞)`（不额外引入容差）对应的点；
     *          射线退化或 `point` 非有限时返回三分量均为 NaN 的点
     *  @note 投影参数是 NaN（含非有限输入）时保持 NaN 传播，不归零
     */
    ID_FORCEINLINE constexpr Position closest_point(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点到射线距离的平方
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return 射线上点为 `0`，否则为 `|point - closest_point(ray, point)|²`；射线退化或非有限输入为 NaN。
     *          内部不开方
     */
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Position& point) noexcept;

    /**
     *  @brief 点到射线的距离
     *  @param ray 待求射线
     *  @param point 参考点
     *  @return `sqrt(distance_squared(ray, point))`；射线退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/RayCalcImpl.hpp"
