#pragma once

/**
 *  二维 / 三维 `Line` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  实现放在哪里：本头只留声明，特化与运算定义在 `IDMath/Detail/LineCalcImpl.hpp`。
 *
 *  规范参数：`Line` 的参数域为 `(-∞, +∞)`，`o = point`（`TwoPoints` 为 `first`）、
 *  `d = direction`（`TwoPoints` 为 `second - first`、2D `PointAndNormal` 为 `cw(normal)`）；
 *  `point_at` / `parameter_of` 是纯参数映射，不夹取参数。
 *
 *  D6 语义：退化或含非有限分量（NaN / ±Inf）的输入下，`contains` 返回 `false`，
 *  其余数值 / 图元查询返回 NaN 分量（`Position` 各分量、标量与向量均为 `quiet_NaN()`）。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared` 与分量有限性，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Line.hpp"
#include "IDMath/Geometry/3D/Line.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"

namespace ID::Math::Geometry2D
{
    template <LineDataStructure From, LineDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Line<To> convert_structure(const Line<From>& line) noexcept;

    /**
     *  @brief 直线是否退化
     *  @param line 待判定直线
     *  @return 任一分量含 NaN / ±Inf，或方向向量（`TwoPoints`：`second - first`；
     *          `PointAndDirection`：`direction`；`PointAndNormal`：`normal`）的长度平方
     *          不超过 `kGeometryZeroToleranceSquared` 时返回 `true`
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 规范化表示的直线上一点
     *  @return `TwoPoints` / `PointAndDirection` 取 `first` / `point`；
     *          `PointAndNormal` 取 `point`；非有限输入按字段传播，不做退化校验
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position origin_of(const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 规范化表示的方向向量
     *  @return `TwoPoints`：`second - first`；`PointAndDirection`：`direction`；
     *          `PointAndNormal`：`normal` 顺时针 90°（`(y, −x)`）；不要求单位长度，不校验退化
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 direction_of(const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 直线上的参数点：`origin + direction * t`
     *  @param line 任意表示的直线
     *  @param t 参数（直线参数域为全体实数，不夹取）
     *  @return 参数对应的点；直线退化或 `t` 非有限时返回两分量均为 NaN 的点
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position point_at(const Line<DataStructure>& line, float t) noexcept;

    /**
     *  @brief 点在直线上的投影参数
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return `t = dot(point - origin, direction) / dot(direction, direction)`，不夹取；
     *          直线退化或 `point` 非有限时返回 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float parameter_of(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点是否落在直线上（含边界容差）
     *  @param line 任意表示的直线
     *  @param point 待判定点
     *  @return 直线退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(line, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取直线上两点或点 + 方向 / 法向、与 `point` 全部分量绝对值的最大者
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 直线上离给定点最近的点（正交投影）
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return 投影参数 `t = dot(point - origin, direction) / dot(direction, direction)` 不夹取
     *          （直线无界）；直线退化或 `point` 非有限时返回两分量均为 NaN 的点
     *  @note `PointAndNormal` 的方向按 `Geometry/2D/Line.hpp` 的约定由法向顺时针 90° 还原
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点到直线距离的平方
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return 直线上点为 `0`，否则为 `|point - closest_point(line, point)|²`；退化或非有限输入为 NaN。内部不开方
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点到直线的距离
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return `sqrt(distance_squared(line, point))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点到直线所在直线的带符号距离
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return `cross(direction, point - origin) / |direction|`；正值在方向左侧（`ccw(direction)` 侧），
     *          与参数域无关；直线退化或任一分量非有限时返回 NaN
     *  @note 方向不要求单位长度；口径与 `Line` / `Ray` / `Segment` 的 `signed_distance` 一致
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float signed_distance(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 直线的单位逆时针法向
     *  @param line 任意表示的直线
     *  @return `ccw(direction) / |direction| = (-dy, dx) / |d|`（单位长度）；直线退化或非有限输入时
     *          返回两分量均为 NaN 的向量
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 left_normal(const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 点相对直线所在直线的侧分类
     *  @param line 任意表示的直线
     *  @param point 待分类点
     *  @param tolerance 边界容差，由调用方按 `geometry_tolerance(scale)` 传入
     *  @return `|signed_distance| <= tolerance` 为 `PlaneSide::OnPlane`，`signed_distance > tolerance`
     *          为 `Positive`（方向左侧），`signed_distance < -tolerance` 为 `Negative`
     *  @note 退化或非有限输入无有效分类（比较全部不成立，返回 `OnPlane`），调用方先用
     *        `is_degenerate` 与有限性判定；容差不在此乘尺度
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr PlaneSide side_of(const Line<DataStructure>& line, const Position& point, float tolerance) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <LineDataStructure From, LineDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Line<To> convert_structure(const Line<From>& line) noexcept;

    /**
     *  @brief 直线是否退化
     *  @param line 待判定直线
     *  @return 任一分量含 NaN / ±Inf，或方向向量（`TwoPoints`：`second - first`；
     *          `PointAndDirection`：`direction`）的长度平方不超过 `kGeometryZeroToleranceSquared` 时返回 `true`
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 规范化表示的直线上一点
     *  @return `TwoPoints` 取 `first`，`PointAndDirection` 取 `point`；非有限输入按字段传播，不做退化校验
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position origin_of(const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 规范化表示的方向向量
     *  @return `TwoPoints`：`second - first`；`PointAndDirection`：`direction`；不要求单位长度，不校验退化
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 direction_of(const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 直线上的参数点：`origin + direction * t`
     *  @param line 任意表示的直线
     *  @param t 参数（直线参数域为全体实数，不夹取）
     *  @return 参数对应的点；直线退化或 `t` 非有限时返回三分量均为 NaN 的点
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position point_at(const Line<DataStructure>& line, float t) noexcept;

    /**
     *  @brief 点在直线上的投影参数
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return `t = dot(point - origin, direction) / dot(direction, direction)`，不夹取；
     *          直线退化或 `point` 非有限时返回 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float parameter_of(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点是否落在直线上（含边界容差）
     *  @param line 任意表示的直线
     *  @param point 待判定点
     *  @return 直线退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(line, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取直线上两点或点 + 方向、与 `point` 全部分量绝对值的最大者
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 直线上离给定点最近的点（正交投影）
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return 投影参数 `t = dot(point - origin, direction) / dot(direction, direction)` 不夹取
     *          （直线无界）；直线退化或 `point` 非有限时返回三分量均为 NaN 的点
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点到直线距离的平方
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return 直线上点为 `0`，否则为 `|point - closest_point(line, point)|²`；退化或非有限输入为 NaN。内部不开方
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点到直线的距离
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return `sqrt(distance_squared(line, point))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/LineCalcImpl.hpp"
