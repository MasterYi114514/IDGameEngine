#pragma once

/**
 *  三维 `Plane` 的结构转换（`convert_structure`）与图元运算声明。
 *
 *  平面方程固定为 `dot(normal, x) + offset == 0`（`x` 是空间点坐标），`normal` 不要求单位长度。
 *  实现放在哪里：本头只留声明，特化与运算定义在 `IDMath/Detail/PlaneCalcImpl.hpp`。
 *
 *  D6 语义：退化（零法向 / 非有限分量）或非有限输入下，`contains` 返回 `false`，
 *  数值 / 图元查询返回 NaN 分量（`Position` / `Vec3` 各分量、标量为 `quiet_NaN()`）。
 *
 *  容差口径见 `IDMath/Calculation/Geometry/GeometryTolerance.hpp`：退化判据用
 *  `kGeometryZeroToleranceSquared` 与分量有限性，边界包含用 `geometry_tolerance(scale)`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Container/Matrix.hpp"

namespace ID::Math::Geometry3D
{
    template <PlaneDataStructure From, PlaneDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Plane<To> convert_structure(const Plane<From>& plane) noexcept;

    /**
     *  @brief 平面是否退化
     *  @param plane 任意表示的平面
     *  @return 任一分量含 NaN / ±Inf，或 `normal` 的长度平方不超过 `kGeometryZeroToleranceSquared`
     *          时返回 `true`（`PointAndNormal` 还要求 `point` 分量有限、`NormalAndOffset` 要求 `offset` 有限）
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 平面的法向量
     *  @param plane 任意表示的平面
     *  @return 两种表示都返回等价几何量的 `normal` 字段；不校验退化
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 normal(const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 平面的偏移量（方程 `dot(normal, x) + offset == 0`）
     *  @param plane 任意表示的平面
     *  @return `NormalAndOffset` 取 `plane.offset`；`PointAndNormal` 取 `-dot(normal, point)`
     *          （两种表示对同一直观平面给出同一 `offset`）；不校验退化
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float offset(const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 单位化法向的等价平面
     *  @param plane 任意表示的平面
     *  @return `Plane<NormalAndOffset>`：`normal / |normal|` 与 `offset / |normal|`（保持正侧朝向不变）；
     *          平面退化或非有限输入时返回法向与 `offset` 均为 NaN 的平面
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Plane<PlaneDataStructure::NormalAndOffset> normalized(const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 翻转正侧的等价平面
     *  @param plane 任意表示的平面
     *  @return 与输入同表示：`normal` 取反；`NormalAndOffset` 同时取反 `offset`，`PointAndNormal`
     *          保持 `point` 不变
     *  @note 纯表示变换，不做退化校验，非有限分量按符号翻转传播
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Plane<DataStructure> flipped(const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 点到平面的带符号距离
     *  @param plane 任意表示的平面
     *  @param point 参考点
     *  @return `(dot(normal, point) + offset) / |normal|`；正值在法向指向侧（正侧）；
     *          平面退化或任一分量非有限时返回 NaN
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float signed_distance(const Plane<DataStructure>& plane, const Position& point) noexcept;

    /**
     *  @brief 点相对平面的侧分类
     *  @param plane 任意表示的平面
     *  @param point 待分类点
     *  @param tolerance 边界容差，由调用方按 `geometry_tolerance(scale)` 传入
     *  @return `|signed_distance| <= tolerance` 为 `PlaneSide::OnPlane`，`signed_distance > tolerance`
     *          为 `PlaneSide::Positive`（法向指向侧），`signed_distance < -tolerance` 为 `PlaneSide::Negative`
     *  @note 容差不在此乘尺度；退化或非有限输入无有效分类（比较全部不成立，返回 `OnPlane`），
     *        调用方先用 `is_degenerate` 与有限性判定
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr PlaneSide side_of(const Plane<DataStructure>& plane, const Position& point, float tolerance) noexcept;

    /**
     *  @brief 由平面上三点构造平面
     *  @param p0 平面上一点
     *  @param p1 平面上第二点
     *  @param p2 平面上第三点
     *  @return `Plane<PointAndNormal>`：`point = p0`、`normal = cross(p1 - p0, p2 - p0)`（未单位化，右手朝向）；
     *          三点共线（尺度无关相对判据）或任一分量非有限时返回位置与法向均为 NaN 的平面
     */
    ID_FORCEINLINE constexpr Plane<PlaneDataStructure::PointAndNormal> from_points(const Position& p0, const Position& p1, const Position& p2) noexcept;

    /**
     *  @brief 向量在平面上的投影（去掉法向分量）
     *  @param plane 任意表示的平面
     *  @param vector 待投影向量
     *  @return `vector - normal * (dot(normal, vector) / dot(normal, normal))`；平面退化或任一分量
     *          非有限时返回三分量均为 NaN 的向量
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 project_vector(const Plane<DataStructure>& plane, const Vec3& vector) noexcept;

    /**
     *  @brief 向量关于平面镜像的反射向量
     *  @param plane 任意表示的平面
     *  @param vector 入射向量
     *  @return `vector - normal * (2 * dot(normal, vector) / dot(normal, normal))`；平面退化或任一分量
     *          非有限时返回三分量均为 NaN 的向量
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 reflect_vector(const Plane<DataStructure>& plane, const Vec3& vector) noexcept;

    /**
     *  @brief 用仿射矩阵变换平面
     *  @param matrix 4x4 仿射变换矩阵（`is_affine(matrix)` 为真）
     *  @param plane 任意表示的平面
     *  @return `Plane<NormalAndOffset>`：新法向按 `MatrixCalc` 的法线矩阵语义走线性部分逆转置
     *          （`try_normal_matrix` + `transform_normal`，不重新单位化），`offset` 由变换后的平面点
     *          重算为 `-dot(new_normal, transformed_point)`
     *  @note 矩阵非仿射、线性部分不可逆（奇异 / 近奇异使用 `Matrix<float, 3, 3>::invert` 的尺度相关阈值）、
     *        平面退化或任一分量非有限（含变换后的法向 / `offset`）时返回法向与 `offset` 均为 NaN 的平面
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Plane<PlaneDataStructure::NormalAndOffset> transformed(const Matrix<float, 4, 4>& matrix, const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 点是否落在平面上（含边界容差）
     *  @param plane 任意表示的平面
     *  @param point 待判定点
     *  @return 平面退化或任一分量非有限时为 `false`；否则严格等价于
     *          `distance_squared(plane, point) <= tol * tol`，`tol = geometry_tolerance(scale)`；
     *          `PointAndNormal` 的 `scale` 取 `normal`、`plane.point` 与入参 `point`，
     *          `NormalAndOffset` 取 `normal`、`offset` 与入参 `point` 全部分量绝对值的最大者
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Plane<DataStructure>& plane, const Position& point) noexcept;

    /**
     *  @brief 平面上离给定点最近的点（正交投影）
     *  @param plane 任意表示的平面
     *  @param point 参考点
     *  @return `point - normal * (signed / dot(normal, normal))`，其中
     *          `signed = dot(normal, point - plane.point)`（`PointAndNormal`）或
     *          `dot(normal, point) + offset`（`NormalAndOffset`）；平面退化或 `point` 非有限时
     *          返回三分量均为 NaN 的点
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Plane<DataStructure>& plane, const Position& point) noexcept;

    /**
     *  @brief 点到平面距离的平方
     *  @param plane 任意表示的平面
     *  @param point 参考点
     *  @return `signed² / dot(normal, normal)`（`signed` 的含义同 `closest_point`）；平面退化或
     *          `point` 非有限时为 NaN。内部不开方
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<DataStructure>& plane, const Position& point) noexcept;

    /**
     *  @brief 点到平面的距离
     *  @param plane 任意表示的平面
     *  @param point 参考点
     *  @return `sqrt(distance_squared(plane, point))`；平面退化或 `point` 非有限时为 NaN
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Plane<DataStructure>& plane, const Position& point) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/PlaneCalcImpl.hpp"
