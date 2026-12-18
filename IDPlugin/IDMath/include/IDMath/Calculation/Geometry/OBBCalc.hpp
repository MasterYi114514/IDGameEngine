#pragma once

/**
 *  二维 / 三维 `OBB` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  实现放在哪里：本头只留声明，特化、内部辅助函数与运算定义在 `IDMath/Detail/OBBCalcImpl.hpp`。
 *
 *  前置条件（调用方保证，实现不校验）：轴正交且单位长度（3D 为右手单位基）、`half_extent` 非负、
 *  分量为有限值。退化判据只覆盖半尺寸非负、轴 / 朝向四元数长度与分量有限性。
 *
 *  D6 语义：退化或非有限输入统一走失败通道——`contains` 返回 `false`，
 *  数值 / 图元查询返回 NaN 分量；`bounds_of` 按字段直接计算，不做退化失败。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared` 与半尺寸非负加分量有限性，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/OBB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Container/Matrix.hpp"

#include <cstddef>

namespace ID::Math::Geometry2D
{
    template <OBBDataStructure From, OBBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr OBB<To> convert_structure(const OBB<From>& obb) noexcept;

    /**
     *  @brief 有向包围盒是否退化
     *  @param obb 任意表示的包围盒
     *  @return 任一分量含 NaN / ±Inf、任一 `half_extent` 分量 `!(>= 0)`、或局部轴的长度平方
     *          不超过 `kGeometryZeroToleranceSquared` 时为 `true`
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
     *  @brief 二维有向包围盒面积
     *  @param obb 任意表示的包围盒
     *  @return `4 * half_extent.x * half_extent.y`；包围盒退化或非有限时返回 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 由轴对齐包围盒构造有向包围盒
     *  @param box 任意表示的轴对齐包围盒
     *  @return `OBB<CenterAndAxes>`：中心与半尺寸取自 `box`（换算到 `MinMax` 后），局部轴为单位轴
     *          `axis_x = (1, 0)`、`axis_y = (0, 1)`；`box` 退化或非有限时返回全部分量均为 NaN 的
     *          `OBB<CenterAndAxes>`
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr OBB<OBBDataStructure::CenterAndAxes> from_aabb(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 点是否落在有向包围盒内（含边界容差）
     *  @param obb 任意表示的包围盒
     *  @param point 待判定点
     *  @return 包围盒退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(obb, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取 `center`、`half_extent`、局部轴（`CenterAndXAxis` 只取 `axis_x`，其局部 Y 轴分量与之等幅）
     *          与 `point` 全部分量绝对值的最大者
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 整体包含判定：`inner` 是否完全落在 `outer` 内（SAT 投影区间口径）
     *  @param outer 外有向包围盒
     *  @param inner 内有向包围盒
     *  @return 两者均非退化且有限时，沿外盒两条局部轴 `i` 要求
     *          `|dot(inner.center - outer.center, axis_outer_i)| + Σ_j half_inner_j * |dot(axis_inner_j, axis_outer_i)|
     *          <= half_outer_i + tol`；任一输入退化或非有限时返回 `false`
     *  @note 两盒轴均假定正交单位（调用方前提）；`tol = geometry_tolerance(scale)`，`scale` 取两盒
     *        `center`、`half_extent` 与局部轴（表示与单点 `contains` 同口径）全部分量绝对值的最大者
     */
    template <OBBDataStructure OuterDataStructure, OBBDataStructure InnerDataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<OuterDataStructure>& outer, const OBB<InnerDataStructure>& inner) noexcept;

    /**
     *  @brief 有向包围盒（填充区域）上离给定点最近的点
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return 全部 `|dot(point - center, axis_i)| <= half_extent_i`（点在盒内）时直接返回 `point` 本身
     *          （逐位相等）；否则先把 `point - center` 换算到局部坐标 `local_i = dot(point - center, axis_i)`
     *          并夹到 `[-half_extent_i, half_extent_i]`，再按 `center + Σ local_i * axis_i` 还原回世界坐标；
     *          包围盒退化或 `point` 非有限时返回两分量均为 NaN 的点
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 点到有向包围盒距离的平方
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内或盒面上为 `0`，否则为 `|point - closest_point(obb, point)|²`；包围盒退化或
     *          `point` 非有限时为 NaN。内部不开方
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 点到有向包围盒的距离
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return `sqrt(distance_squared(obb, point))`；包围盒退化或 `point` 非有限时为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 用 2D 仿射矩阵变换有向包围盒
     *  @param matrix 3x3 仿射矩阵（末行逐位 `(0, 0, 1)` 且全部元素有限）
     *  @param obb 任意表示的包围盒
     *  @return `OBB<CenterAndAxes>`：中心走仿射点变换；各局部轴走线性部分变换并按变换后长度重建半尺寸
     *          （`new_half_i = half_i * |L * axis_i|`、`new_axis_i = normalize(L * axis_i)`）
     *  @note 支持刚体变换 + 沿 OBB 局部轴各轴缩放（含镜像：负行列式时翻转一个轴使输出为逆时针基，几何不变）；
     *        线性部分使原局部轴映成非正交向量（剪切或未对齐的非均匀缩放）、矩阵非仿射、包围盒退化或
     *        任一分量非有限时返回全部分量均为 NaN 的 `OBB<CenterAndAxes>`
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr OBB<OBBDataStructure::CenterAndAxes> transformed(const Matrix<float, 3, 3>& matrix, const OBB<DataStructure>& obb) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <OBBDataStructure From, OBBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr OBB<To> convert_structure(const OBB<From>& obb) noexcept;

    /**
     *  @brief 有向包围盒是否退化
     *  @param obb 任意表示的包围盒
     *  @return 任一分量含 NaN / ±Inf、任一 `half_extent` 分量 `!(>= 0)`、任一局部轴的长度平方
     *          不超过 `kGeometryZeroToleranceSquared`、或 `orientation` 的长度平方不超过同一阈值时为 `true`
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
     *  @brief 三维有向包围盒体积
     *  @param obb 任意表示的包围盒
     *  @return `8 * half_extent.x * half_extent.y * half_extent.z`；包围盒退化或非有限时返回 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float volume(const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 三维有向包围盒表面积
     *  @param obb 任意表示的包围盒
     *  @return `8 * (hx*hy + hy*hz + hz*hx)`（`h` 为逐轴半尺寸）；包围盒退化或非有限时返回 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float surface_area(const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 由轴对齐包围盒构造有向包围盒
     *  @param box 任意表示的轴对齐包围盒
     *  @return `OBB<CenterAndAxes>`：中心与半尺寸取自 `box`（换算到 `MinMax` 后），局部轴为单位轴
     *          `(1, 0, 0)` / `(0, 1, 0)` / `(0, 0, 1)`；`box` 退化或非有限时返回全部分量均为 NaN 的
     *          `OBB<CenterAndAxes>`
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr OBB<OBBDataStructure::CenterAndAxes> from_aabb(const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 点是否落在有向包围盒内（含边界容差）
     *  @param obb 任意表示的包围盒
     *  @param point 待判定点
     *  @return 包围盒退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(obb, point) <= tol * tol`，`tol = geometry_tolerance(scale)`，`scale`
     *          取 `center`、`half_extent`、局部轴（`CenterHalfExtentOrientation` 按 `orientation` 的四个分量）
     *          与 `point` 全部分量绝对值的最大者
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 整体包含判定：`inner` 是否完全落在 `outer` 内（SAT 投影区间口径）
     *  @param outer 外有向包围盒
     *  @param inner 内有向包围盒
     *  @return 两者均非退化且有限时，沿外盒三条局部轴 `i` 要求
     *          `|dot(inner.center - outer.center, axis_outer_i)| + Σ_j half_inner_j * |dot(axis_inner_j, axis_outer_i)|
     *          <= half_outer_i + tol`；任一输入退化或非有限时返回 `false`
     *  @note 两盒轴均假定正交单位（调用方前提）；`tol = geometry_tolerance(scale)`，`scale` 取两盒
     *        `center`、`half_extent` 与局部轴（`CenterHalfExtentOrientation` 按四元数分量）全部分量绝对值的最大者
     */
    template <OBBDataStructure OuterDataStructure, OBBDataStructure InnerDataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<OuterDataStructure>& outer, const OBB<InnerDataStructure>& inner) noexcept;

    /**
     *  @brief 有向包围盒（填充区域）上离给定点最近的点
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return 全部 `|dot(point - center, axis_i)| <= half_extent_i`（点在盒内）时直接返回 `point` 本身
     *          （逐位相等）；否则先把 `point - center` 换算到局部坐标 `local_i = dot(point - center, axis_i)`
     *          并夹到 `[-half_extent_i, half_extent_i]`，再按 `center + Σ local_i * axis_i` 还原回世界坐标；
     *          局部轴由朝向四元数经 `convert_structure` 取 `orientation.rotate(e_i)` 得到；
     *          包围盒退化或 `point` 非有限时返回三分量均为 NaN 的点
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 点到有向包围盒距离的平方
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return 盒内或盒面上为 `0`，否则为 `|point - closest_point(obb, point)|²`；包围盒退化或
     *          `point` 非有限时为 NaN。内部不开方
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 点到有向包围盒的距离
     *  @param obb 任意表示的包围盒
     *  @param point 参考点
     *  @return `sqrt(distance_squared(obb, point))`；包围盒退化或 `point` 非有限时为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Position& point) noexcept;

    /**
     *  @brief 用 3D 仿射矩阵变换有向包围盒
     *  @param matrix 4x4 仿射矩阵（`is_affine(matrix)` 为真）
     *  @param obb 任意表示的包围盒
     *  @return `OBB<CenterAndAxes>`：中心走仿射点变换；各局部轴走线性部分变换并按变换后长度重建半尺寸
     *          （`new_half_i = half_i * |L * axis_i|`、`new_axis_i = normalize(L * axis_i)`）
     *  @note 支持刚体变换 + 沿 OBB 局部轴各轴缩放（含镜像：负行列式时翻转一个轴使输出三轴保持右手基，几何不变）；
     *        线性部分使原局部轴映成非正交向量（剪切或未对齐的非均匀缩放）、矩阵非仿射、包围盒退化或
     *        任一分量非有限时返回全部分量均为 NaN 的 `OBB<CenterAndAxes>`
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr OBB<OBBDataStructure::CenterAndAxes> transformed(const Matrix<float, 4, 4>& matrix, const OBB<DataStructure>& obb) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/OBBCalcImpl.hpp"
