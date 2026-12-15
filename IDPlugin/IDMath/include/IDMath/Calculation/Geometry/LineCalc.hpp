#pragma once

/**
 *  二维 / 三维 `Line` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  实现放在哪里：本头只留声明，特化与运算定义在 `IDMath/Detail/LineCalcImpl.hpp`。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared`，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Line.hpp"
#include "IDMath/Geometry/3D/Line.hpp"

namespace ID::Math::Geometry2D
{
    template <LineDataStructure From, LineDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Line<To> convert_structure(const Line<From>& line) noexcept;

    /**
     *  @brief 直线是否退化
     *  @param line 待判定直线
     *  @return 方向向量（`TwoPoints`：`second - first`；`PointAndDirection`：`direction`；
     *          `PointAndNormal`：`normal`）的长度平方不超过 `kGeometryZeroToleranceSquared` 时为 `true`，
     *          零向量与 NaN 分量都算退化
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 点是否落在直线上（含边界容差）
     *  @param line 任意表示的直线
     *  @param point 待判定点
     *  @return 直线退化时为 `false`；否则严格等价于 `distance_squared(line, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取直线上两点或点 + 方向 / 法向、
     *          与 `point` 全部分量绝对值的最大者
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 直线上离给定点最近的点（正交投影）
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return 投影参数 `t = dot(point - origin, direction) / dot(direction, direction)` 不夹取
     *          （直线无界）；直线退化时返回两分量均为 NaN 的点
     *  @note `PointAndNormal` 的方向按 `Geometry/2D/Line.hpp` 的约定由法向顺时针 90° 还原
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点到直线距离的平方
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return 直线上点为 `0`，否则为 `|point - closest_point(line, point)|²`；直线退化时为 NaN。内部不开方
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点到直线的距离
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return `sqrt(distance_squared(line, point))`；直线退化时为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Position& point) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <LineDataStructure From, LineDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Line<To> convert_structure(const Line<From>& line) noexcept;

    /**
     *  @brief 直线是否退化
     *  @param line 待判定直线
     *  @return 方向向量（`TwoPoints`：`second - first`；`PointAndDirection`：`direction`）的长度平方
     *          不超过 `kGeometryZeroToleranceSquared` 时为 `true`，零向量与 NaN 分量都算退化
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 点是否落在直线上（含边界容差）
     *  @param line 任意表示的直线
     *  @param point 待判定点
     *  @return 直线退化时为 `false`；否则严格等价于 `distance_squared(line, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取直线上两点或点 + 方向、与 `point`
     *          全部分量绝对值的最大者
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 直线上离给定点最近的点（正交投影）
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return 投影参数 `t = dot(point - origin, direction) / dot(direction, direction)` 不夹取
     *          （直线无界）；直线退化时返回三分量均为 NaN 的点
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点到直线距离的平方
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return 直线上点为 `0`，否则为 `|point - closest_point(line, point)|²`；直线退化时为 NaN。内部不开方
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Position& point) noexcept;

    /**
     *  @brief 点到直线的距离
     *  @param line 任意表示的直线
     *  @param point 参考点
     *  @return `sqrt(distance_squared(line, point))`；直线退化时为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/LineCalcImpl.hpp"
