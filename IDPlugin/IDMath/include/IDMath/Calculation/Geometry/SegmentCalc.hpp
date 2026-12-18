#pragma once

/**
 *  二维 / 三维 `Segment` 的结构转换与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明同名函数。
 *  实现放在哪里：本头只留声明，`convert_structure` 特化与图元运算的定义在
 *  `IDMath/Detail/SegmentCalcImpl.hpp`。
 *
 *  规范参数：`Segment` 的参数域为 `[0, 1]`，`o = start`、`d = end - start`（或 `direction`）；
 *  `point_at` / `parameter_of` 是纯参数映射，不夹取参数（`closest_point` 才夹到 `[0, 1]`）。
 *
 *  D6 语义：退化或含非有限分量（NaN / ±Inf）的输入下，`contains` 返回 `false`，
 *  其余数值 / 图元查询返回 NaN 分量。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared` 与分量有限性，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"

namespace ID::Math::Geometry2D
{
    template <SegmentDataStructure From, SegmentDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Segment<To> convert_structure(const Segment<From>& segment) noexcept;

    /**
     *  @brief 线段是否退化
     *  @param segment 待判定线段
     *  @return 方向向量（`TwoPoints`：`end - start`；`PointAndVector`：`direction`）的长度平方
     *          不超过 `kGeometryZeroToleranceSquared`，或任一分量含 NaN / ±Inf 时返回 `true`
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 规范化表示的线段起点（`start`）
     *  @return `segment.start`；非有限输入按字段传播，不做退化校验
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position origin_of(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 规范化表示的方向向量
     *  @return `TwoPoints`：`end - start`；`PointAndVector`：`direction`；不要求单位长度，不校验退化
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 direction_of(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 线段参数点：`start + direction * t`
     *  @param segment 任意表示的线段
     *  @param t 参数（线段参数域 `[0, 1]`，本函数不夹取）
     *  @return 参数对应的点；线段退化或 `t` 非有限时返回两分量均为 NaN 的点
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position point_at(const Segment<DataStructure>& segment, float t) noexcept;

    /**
     *  @brief 点在线段所在直线上的投影参数
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return `t = dot(point - start, direction) / dot(direction, direction)`，不夹取；
     *          线段退化或 `point` 非有限时返回 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float parameter_of(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 线段长度
     *  @param segment 任意表示的线段
     *  @return `|direction|`；线段退化或非有限输入时返回 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float length(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 线段中点
     *  @param segment 任意表示的线段
     *  @return `start + direction * 0.5`；线段退化或非有限输入时返回两分量均为 NaN 的点
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position midpoint(const Segment<DataStructure>& segment) noexcept;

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
     *  @return 线段退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(segment, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取 `start`、另一端（`end` 或 `direction`）与 `point` 全部分量绝对值的最大者
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 线段上离给定点最近的点
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return 参数 `t` 先按投影公式算出再夹到 `[0, 1]`（不额外引入容差）对应的点；
     *          线段退化或 `point` 非有限时返回两分量均为 NaN 的点
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 点到线段距离的平方
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return 线上点（含端点）为 `0`，否则为 `|point - closest_point(segment, point)|²`；
     *          线段退化或非有限输入为 NaN。内部不开方
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 点到线段的距离
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return `sqrt(distance_squared(segment, point))`；线段退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 点到线段所在直线的带符号距离
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return `cross(direction, point - start) / |direction|`；正值在方向左侧（`ccw(direction)` 侧），
     *          与参数域无关（线段延长线上的点同样按所在直线计算）；
     *          线段退化或任一分量非有限时返回 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float signed_distance(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 线段方向左侧的单位逆时针法向
     *  @param segment 任意表示的线段
     *  @return `ccw(direction) / |direction| = (-dy, dx) / |d|`；线段退化或非有限输入时
     *          返回两分量均为 NaN 的向量
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 left_normal(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 点相对线段所在直线的侧分类
     *  @param segment 任意表示的线段
     *  @param point 待分类点
     *  @param tolerance 边界容差，由调用方按 `geometry_tolerance(scale)` 传入
     *  @return `|signed_distance| <= tolerance` 为 `PlaneSide::OnPlane`，正值侧为 `Positive`
     *  @note 退化或非有限输入无有效分类（比较全部不成立，返回 `OnPlane`），调用方先判退化
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr PlaneSide side_of(const Segment<DataStructure>& segment, const Position& point, float tolerance) noexcept;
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
     *          不超过 `kGeometryZeroToleranceSquared`，或任一分量含 NaN / ±Inf 时返回 `true`
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 规范化表示的线段起点（`start`）
     *  @return `segment.start`；非有限输入按字段传播，不做退化校验
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position origin_of(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 规范化表示的方向向量
     *  @return `TwoPoints`：`end - start`；`PointAndVector`：`direction`；不要求单位长度，不校验退化
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 direction_of(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 线段参数点：`start + direction * t`
     *  @param segment 任意表示的线段
     *  @param t 参数（线段参数域 `[0, 1]`，本函数不夹取）
     *  @return 参数对应的点；线段退化或 `t` 非有限时返回三分量均为 NaN 的点
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position point_at(const Segment<DataStructure>& segment, float t) noexcept;

    /**
     *  @brief 点在线段所在直线上的投影参数
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return `t = dot(point - start, direction) / dot(direction, direction)`，不夹取；
     *          线段退化或 `point` 非有限时返回 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float parameter_of(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 线段长度
     *  @param segment 任意表示的线段
     *  @return `|direction|`；线段退化或非有限输入时返回 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float length(const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 线段中点
     *  @param segment 任意表示的线段
     *  @return `start + direction * 0.5`；线段退化或非有限输入时返回三分量均为 NaN 的点
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position midpoint(const Segment<DataStructure>& segment) noexcept;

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
     *  @return 线段退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(segment, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取 `start`、另一端（`end` 或 `direction`）与 `point` 全部分量绝对值的最大者
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 线段上离给定点最近的点
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return 参数 `t` 先按投影公式算出再夹到 `[0, 1]`（不额外引入容差）对应的点；
     *          线段退化或 `point` 非有限时返回三分量均为 NaN 的点
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 点到线段距离的平方
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return 线上点（含端点）为 `0`，否则为 `|point - closest_point(segment, point)|²`；
     *          线段退化或非有限输入为 NaN。内部不开方
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Position& point) noexcept;

    /**
     *  @brief 点到线段的距离
     *  @param segment 任意表示的线段
     *  @param point 参考点
     *  @return `sqrt(distance_squared(segment, point))`；线段退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/SegmentCalcImpl.hpp"
