#pragma once

/**
 *  二维 / 三维 `AABB` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  实现放在哪里：本头只留声明，特化与运算定义在 `IDMath/Detail/AABBCalcImpl.hpp`。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据按 `min <= max` 逐轴判定，
 *  边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"

namespace ID::Math::Geometry2D
{
    template <AABBDataStructure From, AABBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr AABB<To> convert_structure(const AABB<From>& box) noexcept;

    /**
     *  @brief 包围盒是否退化
     *  @param box 待判定包围盒
     *  @return 任一轴 `!(min_i <= max_i)` 时为 `true`（`CenterAndHalfExtent` 先换算成 `MinMax`），
     *          负半尺寸与 NaN 分量都算退化
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 包围盒的 `MinMax` 等价表示
     *  @param box 任意表示的包围盒
     *  @return `MinMax` 表示的逐轴最小点 / 最大点；退化盒按字段直接换算，不做退化失败
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 点是否落在包围盒内（含边界容差）
     *  @param box 任意表示的包围盒
     *  @param point 待判定点
     *  @return 包围盒退化时为 `false`；否则严格等价于 `distance_squared(box, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `min`、`max`（`CenterAndHalfExtent`
     *          表示按换算后的 `min` / `max`）与 `point` 全部分量绝对值的最大者
     *  @note 容差不是逐轴独立的：盒角点附近按到盒体的欧氏距离判定
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 包围盒（填充区域）上离给定点最近的点
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内点返回 `point` 本身，盒外点逐轴夹到 `[min_i, max_i]`；包围盒退化时返回两分量均为 NaN 的点
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 点到包围盒距离的平方
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内或盒面上为 `0`，否则为 `|point - closest_point(box, point)|²`；包围盒退化时为 NaN。内部不开方
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 点到包围盒的距离
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return `sqrt(distance_squared(box, point))`；包围盒退化时为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Position& point) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <AABBDataStructure From, AABBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr AABB<To> convert_structure(const AABB<From>& box) noexcept;

    /**
     *  @brief 包围盒是否退化
     *  @param box 待判定包围盒
     *  @return 任一轴 `!(min_i <= max_i)` 时为 `true`（`CenterAndHalfExtent` 先换算成 `MinMax`），
     *          负半尺寸与 NaN 分量都算退化
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 包围盒的 `MinMax` 等价表示
     *  @param box 任意表示的包围盒
     *  @return `MinMax` 表示的逐轴最小点 / 最大点；退化盒按字段直接换算，不做退化失败
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 点是否落在包围盒内（含边界容差）
     *  @param box 任意表示的包围盒
     *  @param point 待判定点
     *  @return 包围盒退化时为 `false`；否则严格等价于 `distance_squared(box, point) <= tol * tol`，
     *          `tol = geometry_tolerance(scale)`，`scale` 取 `min`、`max`（`CenterAndHalfExtent`
     *          表示按换算后的 `min` / `max`）与 `point` 全部分量绝对值的最大者
     *  @note 容差不是逐轴独立的：盒角点附近按到盒体的欧氏距离判定
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 包围盒（填充区域）上离给定点最近的点
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内点返回 `point` 本身，盒外点逐轴夹到 `[min_i, max_i]`；包围盒退化时返回三分量均为 NaN 的点
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 点到包围盒距离的平方
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内或盒面上为 `0`，否则为 `|point - closest_point(box, point)|²`；包围盒退化时为 NaN。内部不开方
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 点到包围盒的距离
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return `sqrt(distance_squared(box, point))`；包围盒退化时为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/AABBCalcImpl.hpp"
