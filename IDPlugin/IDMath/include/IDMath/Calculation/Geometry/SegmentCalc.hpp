#pragma once

/**
 *  二维 / 三维 `Segment` 的结构转换与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明同名函数。
 *  实现放在哪里：本头只留声明，`convert_structure` 特化与图元运算的定义在
 *  `IDMath/Detail/SegmentCalcImpl.hpp`。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared`，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"

namespace ID::Math::Geometry2D
{
    template <SegmentDataStructure From, SegmentDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Segment<To> convert_structure(const Segment<From>& segment) noexcept;

    /**
     *  @brief 线段是否退化
     *  @param segment 待判定线段
     *  @return 方向向量（`TwoPoints`：`end - start`；`PointAndVector`：`direction`）的长度平方
     *          不超过 `kGeometryZeroToleranceSquared` 时为 `true`，零方向与 NaN 分量都算退化
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 线段的最小包围盒
     *  @param segment 任意表示的线段
     *  @return 以两端点逐轴 min / max 构造的 `AABB<MinMax>`；退化线段得到零尺寸盒，不做退化失败
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 点是否落在线段上（含边界容差）
     *  @param segment 任意表示的线段
     *  @param point 待判定点
     *  @return 线段退化时为 `false`；否则严格等价于 `distance_squared(segment, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `start`、另一端（`end` 或 `direction`）
     *          与 `point` 全部分量绝对值的最大者
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 线段上离给定点最近的点
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return 参数 `t` 先按投影公式算出再夹到 `[0, 1]`（不额外引入容差）对应的点；
     *          线段退化时返回两分量均为 NaN 的点
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 点到线段距离的平方
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return 线上点（含端点）为 `0`，否则为 `|point - closest_point(segment, point)|²`；线段退化时为 NaN。
     *          内部不开方
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 点到线段的距离
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return `sqrt(distance_squared(segment, point))`；线段退化时为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Position& point) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <SegmentDataStructure From, SegmentDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Segment<To> convert_structure(const Segment<From>& segment) noexcept;

    /**
     *  @brief 线段是否退化
     *  @param segment 待判定线段
     *  @return 方向向量（`TwoPoints`：`end - start`；`PointAndVector`：`direction`）的长度平方
     *          不超过 `kGeometryZeroToleranceSquared` 时为 `true`，零方向与 NaN 分量都算退化
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 线段的最小包围盒
     *  @param segment 任意表示的线段
     *  @return 以两端点逐轴 min / max 构造的 `AABB<MinMax>`；退化线段得到零尺寸盒，不做退化失败
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 点是否落在线段上（含边界容差）
     *  @param segment 任意表示的线段
     *  @param point 待判定点
     *  @return 线段退化时为 `false`；否则严格等价于 `distance_squared(segment, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `start`、另一端（`end` 或 `direction`）
     *          与 `point` 全部分量绝对值的最大者
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 线段上离给定点最近的点
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return 参数 `t` 先按投影公式算出再夹到 `[0, 1]`（不额外引入容差）对应的点；
     *          线段退化时返回三分量均为 NaN 的点
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 点到线段距离的平方
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return 线上点（含端点）为 `0`，否则为 `|point - closest_point(segment, point)|²`；线段退化时为 NaN。
     *          内部不开方
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 点到线段的距离
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return `sqrt(distance_squared(segment, point))`；线段退化时为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/SegmentCalcImpl.hpp"
