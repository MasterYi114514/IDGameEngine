#pragma once

/**
 *  二维 / 三维 `AABB` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  实现放在哪里：本头只留声明，特化与运算定义在 `IDMath/Detail/AABBCalcImpl.hpp`。
 *
 *  D6 语义：退化 = 任一轴 `!(min_i <= max_i)`（`CenterAndHalfExtent` 等价于半尺寸非负）或
 *  任一分量含 NaN / ±Inf；退化或非有限输入下 `contains` 返回 `false`，数值 / 图元查询返回 NaN 分量。
 *  `bounds_of` 不做退化失败（仅空 `Polygon` 的 `bounds_of` 返回全 NaN 盒），其余新增构造 / 度量入口
 *  在退化或非有限输入下返回全 NaN 分量。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据按 `min <= max` 逐轴判定
 *  加分量有限性，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Container/Matrix.hpp"

#include <cstddef>
#include <span>

namespace ID::Math::Geometry2D
{
    template <AABBDataStructure From, AABBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr AABB<To> convert_structure(const AABB<From>& box) noexcept;

    /**
     *  @brief 包围盒是否退化
     *  @param box 待判定包围盒
     *  @return 任一分量含 NaN / ±Inf，或任一轴 `!(min_i <= max_i)` 时为 `true`
     *          （`CenterAndHalfExtent` 先换算成 `MinMax`）；负半尺寸与 NaN 分量都算退化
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
     *  @brief 由点集构造包围盒
     *  @param points 顶点序列（只读视图）；空序列与含非有限分量的序列都失败
     *  @return 逐轴 min / max 构造的 `AABB<MinMax>`；空 span 或任一点含 NaN / ±Inf 时返回
     *          四个分量均为 NaN 的 `AABB<MinMax>`
     */
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> from_points(std::span<const Position> points) noexcept;

    /**
     *  @brief 合并两个包围盒
     *  @param box_a 第一个包围盒
     *  @param box_b 第二个包围盒
     *  @return 逐轴 min / max 的 `AABB<MinMax>`；任一输入退化或非有限时返回分量均为 NaN 的 `AABB<MinMax>`
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> merged(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief 向四周扩张包围盒
     *  @param box 原包围盒
     *  @param expansion 各轴扩张量（就地 `min - expansion`、`max + expansion`；可为负表示收缩）
     *  @return `AABB<MinMax>`；原盒退化或非有限输入时返回分量均为 NaN 的 `AABB<MinMax>`
     *  @note 负扩张量过大导致 `min > max` 时按字段直接返回（结果是退化盒），不在这里失败
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> expanded(const AABB<DataStructure>& box, const Vec2& expansion) noexcept;

    /**
     *  @brief 包围盒中心点
     *  @param box 任意表示的包围盒
     *  @return 中心点（`MinMax` 为 `min + (max - min) * 0.5`，`CenterAndHalfExtent` 取 `center`）；
     *          包围盒退化或非有限时返回两分量均为 NaN 的点
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position center(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 包围盒逐轴半尺寸
     *  @param box 任意表示的包围盒
     *  @return `MinMax` 为 `(max - min) * 0.5`，`CenterAndHalfExtent` 取 `half_extent`；
     *          包围盒退化或非有限时返回两分量均为 NaN 的向量
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 half_extent(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 取包围盒角点
     *  @param box 任意表示的包围盒
     *  @param index 角点下标（0..3）；位序：bit0 选 x（0=min, 1=max）、bit1 选 y（0=min, 1=max），
     *               即 0=(min,min)、1=(max,min)、2=(min,max)、3=(max,max)
     *  @return 对应角点；包围盒退化或非有限时返回两分量均为 NaN 的点
     *  @note 实现只读取 `index` 的低 2 位，越界下标等价于对 4 取模，不产生越界访问
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position corner(const AABB<DataStructure>& box, std::size_t index) noexcept;

    /**
     *  @brief 二维包围盒面积
     *  @param box 任意表示的包围盒
     *  @return `(max.x - min.x) * (max.y - min.y)`；包围盒退化或非有限时返回 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 点是否落在包围盒内（含边界容差）
     *  @param box 任意表示的包围盒
     *  @param point 待判定点
     *  @return 包围盒退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(box, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取 `min`、`max`（`CenterAndHalfExtent` 表示按换算后的 `min` / `max`）与 `point`
     *          全部分量绝对值的最大者
     *  @note 容差不是逐轴独立的：盒角点附近按到盒体的欧氏距离判定；整体包含另见 `contains(outer, inner)`
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 整体包含判定：`inner` 是否完全落在 `outer` 内
     *  @param outer 外包围盒
     *  @param inner 内包围盒
     *  @return 两者均非退化且有限时，逐轴要求 `outer.min_i - tol <= inner.min_i` 且
     *          `inner.max_i <= outer.max_i + tol`；任一输入退化或非有限时返回 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取 `outer` 与 `inner`（换算到 `MinMax` 后）
     *        `min` / `max` 全部分量绝对值的最大者；容差按轴加到外盒边界上
     */
    template <AABBDataStructure OuterDataStructure, AABBDataStructure InnerDataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<OuterDataStructure>& outer, const AABB<InnerDataStructure>& inner) noexcept;

    /**
     *  @brief 包围盒（填充区域）上离给定点最近的点
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内点返回 `point` 本身，盒外点逐轴夹到 `[min_i, max_i]`；包围盒退化或 `point` 非有限时
     *          返回两分量均为 NaN 的点
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 点到包围盒距离的平方
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内或盒面上为 `0`，否则为 `|point - closest_point(box, point)|²`；包围盒退化或
     *          `point` 非有限时为 NaN。内部不开方
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 点到包围盒的距离
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return `sqrt(distance_squared(box, point))`；包围盒退化或 `point` 非有限时为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 用 2D 仿射矩阵变换包围盒
     *  @param matrix 3x3 仿射矩阵（末行逐位 `(0, 0, 1)` 且全部元素有限）
     *  @param box 任意表示的包围盒
     *  @return 变换 4 个角点后取逐轴 min / max 的新 `AABB<MinMax>`；矩阵非仿射、包围盒退化或
     *          任一分量非有限时返回四个分量均为 NaN 的 `AABB<MinMax>`
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> transformed(const Matrix<float, 3, 3>& matrix, const AABB<DataStructure>& box) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <AABBDataStructure From, AABBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr AABB<To> convert_structure(const AABB<From>& box) noexcept;

    /**
     *  @brief 包围盒是否退化
     *  @param box 待判定包围盒
     *  @return 任一分量含 NaN / ±Inf，或任一轴 `!(min_i <= max_i)` 时为 `true`
     *          （`CenterAndHalfExtent` 先换算成 `MinMax`）；负半尺寸与 NaN 分量都算退化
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
     *  @brief 由点集构造包围盒
     *  @param points 顶点序列（只读视图）；空序列与含非有限分量的序列都失败
     *  @return 逐轴 min / max 构造的 `AABB<MinMax>`；空 span 或任一点含 NaN / ±Inf 时返回
     *          六个分量均为 NaN 的 `AABB<MinMax>`
     */
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> from_points(std::span<const Position> points) noexcept;

    /**
     *  @brief 合并两个包围盒
     *  @param box_a 第一个包围盒
     *  @param box_b 第二个包围盒
     *  @return 逐轴 min / max 的 `AABB<MinMax>`；任一输入退化或非有限时返回分量均为 NaN 的 `AABB<MinMax>`
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> merged(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief 向四周扩张包围盒
     *  @param box 原包围盒
     *  @param expansion 各轴扩张量（就地 `min - expansion`、`max + expansion`；可为负表示收缩）
     *  @return `AABB<MinMax>`；原盒退化或非有限输入时返回分量均为 NaN 的 `AABB<MinMax>`
     *  @note 负扩张量过大导致 `min > max` 时按字段直接返回（结果是退化盒），不在这里失败
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> expanded(const AABB<DataStructure>& box, const Vec3& expansion) noexcept;

    /**
     *  @brief 包围盒中心点
     *  @param box 任意表示的包围盒
     *  @return 中心点（`MinMax` 为 `min + (max - min) * 0.5`，`CenterAndHalfExtent` 取 `center`）；
     *          包围盒退化或非有限时返回三分量均为 NaN 的点
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position center(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 包围盒逐轴半尺寸
     *  @param box 任意表示的包围盒
     *  @return `MinMax` 为 `(max - min) * 0.5`，`CenterAndHalfExtent` 取 `half_extent`；
     *          包围盒退化或非有限时返回三分量均为 NaN 的向量
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 half_extent(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 取包围盒角点
     *  @param box 任意表示的包围盒
     *  @param index 角点下标（0..7）；位序：bit0 选 x、bit1 选 y、bit2 选 z（0=min, 1=max），
     *               即 0=(min,min,min)、1=(max,min,min)、2=(min,max,min)、3=(max,max,min)、
     *               4=(min,min,max)、5=(max,min,max)、6=(min,max,max)、7=(max,max,max)
     *  @return 对应角点；包围盒退化或非有限时返回三分量均为 NaN 的点
     *  @note 实现只读取 `index` 的低 3 位，越界下标等价于对 8 取模，不产生越界访问
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position corner(const AABB<DataStructure>& box, std::size_t index) noexcept;

    /**
     *  @brief 三维包围盒体积
     *  @param box 任意表示的包围盒
     *  @return `(max.x - min.x) * (max.y - min.y) * (max.z - min.z)`；包围盒退化或非有限时返回 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float volume(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 三维包围盒表面积
     *  @param box 任意表示的包围盒
     *  @return `2 * (dx * dy + dy * dz + dz * dx)`；包围盒退化或非有限时返回 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float surface_area(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 点是否落在包围盒内（含边界容差）
     *  @param box 任意表示的包围盒
     *  @param point 待判定点
     *  @return 包围盒退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(box, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取 `min`、`max`（`CenterAndHalfExtent` 表示按换算后的 `min` / `max`）与 `point`
     *          全部分量绝对值的最大者
     *  @note 容差不是逐轴独立的：盒角点附近按到盒体的欧氏距离判定；整体包含另见 `contains(outer, inner)`
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 整体包含判定：`inner` 是否完全落在 `outer` 内
     *  @param outer 外包围盒
     *  @param inner 内包围盒
     *  @return 两者均非退化且有限时，逐轴要求 `outer.min_i - tol <= inner.min_i` 且
     *          `inner.max_i <= outer.max_i + tol`；任一输入退化或非有限时返回 `false`
     *  @note `tol = geometry_tolerance(scale)`，`scale` 取 `outer` 与 `inner`（换算到 `MinMax` 后）
     *        `min` / `max` 全部分量绝对值的最大者；容差按轴加到外盒边界上
     */
    template <AABBDataStructure OuterDataStructure, AABBDataStructure InnerDataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<OuterDataStructure>& outer, const AABB<InnerDataStructure>& inner) noexcept;

    /**
     *  @brief 包围盒（填充区域）上离给定点最近的点
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内点返回 `point` 本身，盒外点逐轴夹到 `[min_i, max_i]`；包围盒退化或 `point` 非有限时
     *          返回三分量均为 NaN 的点
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 点到包围盒距离的平方
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内或盒面上为 `0`，否则为 `|point - closest_point(box, point)|²`；包围盒退化或
     *          `point` 非有限时为 NaN。内部不开方
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 点到包围盒的距离
     *  @param box 任意表示的包围盒
     *  @param point 参考点
     *  @return `sqrt(distance_squared(box, point))`；包围盒退化或 `point` 非有限时为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Position& point) noexcept;

    /**
     *  @brief 用 3D 仿射矩阵变换包围盒
     *  @param matrix 4x4 仿射矩阵（`is_affine(matrix)` 为真）
     *  @param box 任意表示的包围盒
     *  @return 变换 8 个角点后取逐轴 min / max 的新 `AABB<MinMax>`；矩阵非仿射、包围盒退化或
     *          任一分量非有限时返回六个分量均为 NaN 的 `AABB<MinMax>`
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> transformed(const Matrix<float, 4, 4>& matrix, const AABB<DataStructure>& box) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/AABBCalcImpl.hpp"
