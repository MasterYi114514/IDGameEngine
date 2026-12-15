#pragma once

/**
 *  二维 / 三维 `OBB` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  实现放在哪里：本头只留声明，特化、内部辅助函数与运算定义在 `IDMath/Detail/OBBCalcImpl.hpp`。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared` 与半尺寸非负，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/OBB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"

namespace ID::Math::Geometry2D
{
    template <OBBDataStructure From, OBBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr OBB<To> convert_structure(const OBB<From>& obb) noexcept;

    /**
     *  @brief 有向包围盒是否退化
     *  @param obb 任意表示的包围盒
     *  @return 任一 `half_extent` 分量 `< 0`、任一局部轴的长度平方不超过
     *          `kGeometryZeroToleranceSquared`、或任一分量为 NaN 时为 `true`
     *  @note `CenterAndXAxis` 的局部 Y 轴由 `ccw(axis_x)` 得到、与 `axis_x` 等长，因此只判 `axis_x`
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 有向包围盒的轴对齐包围盒
     *  @param obb 任意表示的包围盒
     *  @return 以 `center ± Σ|axis_i| * half_extent_i`（局部 `i` 轴、逐分量）构造的 `AABB<MinMax>`；
     *          退化包围盒按字段直接计算，不做退化失败
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 点是否落在有向包围盒内（含边界容差）
     *  @param obb 任意表示的包围盒
     *  @param point 待判定点
     *  @return 包围盒退化时为 `false`；否则严格等价于 `distance_squared(obb, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `center`、`half_extent`、局部轴
     *          （`CenterAndXAxis` 只取 `axis_x`，其局部 Y 轴分量与之等幅）与 `point`
     *          全部分量绝对值的最大者
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 有向包围盒（填充区域）上离给定点最近的点
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return 全部 `|dot(point - center, axis_i)| <= half_extent_i`（点在盒内）时直接返回 `point` 本身
     *          （逐位相等）；否则先把 `point - center` 换算到局部坐标 `local_i = dot(point - center, axis_i)`
     *          并夹到 `[-half_extent_i, half_extent_i]`，再按 `center + Σ local_i * axis_i` 还原回世界坐标；
     *          包围盒退化时返回两分量均为 NaN 的点
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 点到有向包围盒距离的平方
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内或盒面上为 `0`，否则为 `|point - closest_point(obb, point)|²`；包围盒退化时为 NaN。内部不开方
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 点到有向包围盒的距离
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return `sqrt(distance_squared(obb, point))`；包围盒退化时为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Position& point) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <OBBDataStructure From, OBBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr OBB<To> convert_structure(const OBB<From>& obb) noexcept;

    /**
     *  @brief 有向包围盒是否退化
     *  @param obb 任意表示的包围盒
     *  @return 任一 `half_extent` 分量 `< 0`、任一局部轴的长度平方不超过
     *          `kGeometryZeroToleranceSquared`、`CenterHalfExtentOrientation` 的 `orientation`
     *          长度平方不超过同一阈值、或任一分量为 NaN 时为 `true`
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 有向包围盒的轴对齐包围盒
     *  @param obb 任意表示的包围盒
     *  @return 以 `center ± Σ|axis_i| * half_extent_i`（局部 `i` 轴、逐分量）构造的 `AABB<MinMax>`；
     *          退化包围盒按字段直接计算，不做退化失败
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 点是否落在有向包围盒内（含边界容差）
     *  @param obb 任意表示的包围盒
     *  @param point 待判定点
     *  @return 包围盒退化时为 `false`；否则严格等价于 `distance_squared(obb, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `center`、`half_extent`、局部轴
     *          （`CenterHalfExtentOrientation` 按 `orientation` 的四个分量）与 `point`
     *          全部分量绝对值的最大者
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 有向包围盒（填充区域）上离给定点最近的点
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return 全部 `|dot(point - center, axis_i)| <= half_extent_i`（点在盒内）时直接返回 `point` 本身
     *          （逐位相等）；否则先把 `point - center` 换算到局部坐标 `local_i = dot(point - center, axis_i)`
     *          并夹到 `[-half_extent_i, half_extent_i]`，再按 `center + Σ local_i * axis_i` 还原回世界坐标；
     *          局部轴由朝向四元数经 `convert_structure` 取 `orientation.rotate(e_i)` 得到；
     *          包围盒退化时返回三分量均为 NaN 的点
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 点到有向包围盒距离的平方
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内或盒面上为 `0`，否则为 `|point - closest_point(obb, point)|²`；包围盒退化时为 NaN。内部不开方
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 点到有向包围盒的距离
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return `sqrt(distance_squared(obb, point))`；包围盒退化时为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/OBBCalcImpl.hpp"
