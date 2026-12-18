#pragma once

/**
 *  三维 `Frustum` 的图元运算声明：退化判定、包含、最近点、距离与包围盒。
 *
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/FrustumCalcImpl.hpp`。
 *
 *  冻结朝向（D11 / D12）：
 *  - 六个平面的**法向量指向视锥内部**，`signed_distance(plane, point) >= 0` 为内侧；
 *  - `contains` 要求六个平面全部满足内侧带容差（`signed_distance >= -tol`）；
 *  - 平面顺序不约束：`left` / `right` / `bottom` / `top` / `near_plane` / `far_plane` 只是六个面；
 *  - **不校验**六个平面能否围成有效视锥体（非空、有界）：非法输入行为未定义；near / far 深度约定、
 *    投影参数与从 VP 矩阵提取视锥体不属数学层（渲染层排除项），本头不涉及。
 *
 *  容差口径：`tol = geometry_tolerance(scale)`，`scale` 取六个平面的 `normal` 与 `point` 全部分量
 *  以及入参点分量绝对值的最大者（`Plane<PointAndNormal>` 的 `offset` 由 `-dot(normal, point)` 导出，
 *  不单独计入）。容差取值只有 `GeometryTolerance.hpp` 一处来源。
 *
 *  失败语义（D6）：退化（`is_degenerate`）或任一分量含 NaN / ±Inf 时，`contains` 返回 `false`，
 *  其余数值 / 图元查询返回 NaN 分量；`closest_point` / `distance_squared` / `distance` / `bounds_of`
 *  还要求视锥区域**有界**（六平面能否围出无界区域按内部判据检测），无界时走同一失败通道。
 *  有界检查先于 `contains`：区域无界时 `closest_point` / `distance_squared` / `distance` / `bounds_of`
 *  一律返回 NaN，不因 `contains` 为真而返回点本身；`contains` 自身对无界视锥仍按六个半空间的交集判定。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Geometry/3D/Frustum.hpp"

namespace ID::Math::Geometry3D
{
    /**
     *  @brief 视锥体是否退化
     *  @param frustum 待判定视锥体
     *  @return 六个平面（`left` / `right` / `bottom` / `top` / `near_plane` / `far_plane`）中
     *          任一 `is_degenerate` 为 `true` 时为 `true`（即任一平面含 NaN / ±Inf，或该平面法向量的
     *          长度平方不超过 `kGeometryZeroToleranceSquared`）
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Frustum& frustum) noexcept;

    /**
     *  @brief 点是否在视锥体内（含边界容差）
     *  @param frustum 视锥体（法向指向内部）
     *  @param point 待判定点
     *  @return 视锥退化或任一分量非有限时为 `false`；否则六个平面的 `signed_distance(plane, point)` 全部
     *          `>= -tol` 时为 `true`，其中 `tol = geometry_tolerance(scale)`，`scale` 取六个平面的
     *          `normal` 与 `point` 全部分量以及入参 `point` 分量的绝对值最大者
     *  @note 平面顺序不约束；不校验六平面能否围成有效视锥，非法输入下本函数的结果不作保证
     */
    constexpr bool contains(const Frustum& frustum, const Position& point) noexcept;

    /**
     *  @brief 视锥体（六个半空间的交集）上离给定点最近的点
     *  @param frustum 视锥体（法向指向内部）
     *  @param point 参考点
     *  @return 视锥退化、`point` 非有限或视锥区域无界时返回三分量均为 NaN 的点（有界检查先于 `contains`，
     *          区域无界时即使 `contains(frustum, point)` 为真也不返回 `point` 本身）；视锥有界且
     *          `contains(frustum, point)` 为真时返回 `point` 本身（逐位相等）；否则返回六个半空间交集上离
     *          `point` 最近的可行点
     *  @note 候选枚举（确定性规则，按下列顺序枚举，距离平方严格更小时替换、并列保留先枚举到的候选）：
     *        ① 六个面的正交投影（投影点落在视锥内时有效）；② 每对平面的交线（`C(6,2) = 15` 条）按六个
     *        半空间裁剪成区间后，取该区间上离 `point` 最近的点；③ 每三个平面的交点（`C(6,3) = 20` 个，
     *        即凸多面体的顶点）。凸多面体上离给定点最近的点必在某个面内部、棱内部或顶点上，三类候选
     *        合起来是完备的；候选的可行性按 `tol = geometry_tolerance(scale)` 判定（`scale` 取六平面
     *        全部分量与入参 `point` 分量的绝对值最大者）。无可行候选时返回 NaN
     *  @note 有界判据：把视锥写成 `{x : dot(n_i, x) + offset_i >= 0}` 后，区域有界等价于「六个法向张成
     *        R³ 且反向锥 `{d : dot(n_i, d) >= 0}` 只有零向量」；实现先用两两法向叉积与三元积检查秩是否为 3
     *        （判据按 `kGeometryRelativeEpsilon` 用法向长度尺度化，不足 3 即判无界），秩为 3 时再对每对法向
     *        枚举极端射线方向 `±cross(n_a, n_b)`：跳过贡献该方向的两个自约束（`dot(n_a, d)` / `dot(n_b, d)`
     *        由构造为 0，浮点残差符号不定），其余四个约束用相对容差
     *        `dot(n_k, d) >= -kGeometryRelativeEpsilon * |n_k| * |d|` 判定，全部成立即存在平移方向、判为无界；
     *        复杂度 O(1)
     */
    constexpr Position closest_point(const Frustum& frustum, const Position& point) noexcept;

    /**
     *  @brief 点到视锥体距离的平方
     *  @param frustum 视锥体（法向指向内部）
     *  @param point 参考点
     *  @return `|point - closest_point(frustum, point)|²`（由最终见证点算出）；视锥退化、`point` 非有限或
     *          视锥区域无界时为 NaN。视锥有界时 `contains` 为真的点距离平方为 `0`；区域无界时即使
     *          `contains` 为真也为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Position& point) noexcept;

    /**
     *  @brief 点到视锥体的距离
     *  @param frustum 视锥体（法向指向内部）
     *  @param point 参考点
     *  @return `sqrt(distance_squared(frustum, point))`；失败语义同 `distance_squared`
     */
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Position& point) noexcept;

    /**
     *  @brief 视锥体的轴对齐包围盒
     *  @param frustum 视锥体（法向指向内部）
     *  @return `AABB<MinMax>`：由满足六个半空间的三平面交点（凸多面体的顶点）分量最小 / 最大值构成；
     *          视锥退化、区域无界、有效顶点不足 4 个（`C(6,3)` 交点中落在视锥内的个数）或顶点分量非有限时
     *          返回 `min` / `max` 均为 NaN 的包围盒
     *  @note 顶点可行性按 `tol = geometry_tolerance(scale)` 判定，`scale` 取六平面 `normal` 与 `point`
     *        全部分量的绝对值最大者；不分配、无循环依赖输入规模
     */
    constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Frustum& frustum) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/FrustumCalcImpl.hpp"
