#pragma once

/**
 *  `OBB` 的 `convert_structure` 特化、内部辅助函数与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化与定义。
 *  - 二维：局部 Y 轴由 `axis_x` 逆时针 90° 得到，与 `Geometry/2D/OBB.hpp` 的约定一致；
 *  - 三维：朝向四元数与 `Quat::rotate` / `to_matrix3` 一致——`axis_i = orientation.rotate(e_i)`，
 *    反向由三轴（旋转矩阵的三列）经 `Detail::obb_orientation_from_axes` 还原。
 *
 *  D6 语义：退化（半尺寸为负 / 轴或朝向退化为零 / 非有限分量）或非有限输入统一走失败通道——
 *  `contains` 返回 `false`，其余数值 / 图元查询返回 NaN 分量。`contains` / `distance_squared` /
 *  `closest_point` 各自只转换一次表示（3D 朝向四元数转三轴），不再经公共链重复转换。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方与半尺寸非负加分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/OBBCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/OBB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Calculation/Geometry/OBBCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Container/MatrixCalc.hpp"

#include "IDMath/Detail/ScalarMath.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"
#include "IDMath/Detail/Simd.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Detail
{
    // 二维逆时针 90°：(x, y) → (−y, x)。CenterAndXAxis → CenterAndAxes 的局部 Y 轴走这里
    ID_FORCEINLINE constexpr Vec2 obb_ccw_perpendicular(const Vec2& value) noexcept
    {
        return Vec2{ -value[1], value[0] };
    }

    /**
     *  @brief 由三个局部轴（旋转矩阵的三列）构造等价朝向四元数
     *  @param axis_x 局部 +X 轴（前置条件：三轴是正交右手单位基）
     *  @param axis_y 局部 +Y 轴
     *  @param axis_z 局部 +Z 轴
     *  @return 代表该旋转的单位四元数；返回前做一次单位化，吸收基向量的舍入误差
     *
     *  用 Shepperd 分支：按 `trace` 与三个对角元挑最大的分支再开方，选定分支的开方参数
     *  远离 0，避免“迹接近 0 时精度崩塌”。精确基（如绕 Z 180°，`Quat{ 0, 0, 1, 0 }`）下
     *  开方参数是 `sqrt(4)`、除数由精确的 0 / 1 组成，因此可以逐位往返。
     */
    ID_FORCEINLINE constexpr Quat obb_orientation_from_axes(const Vec3& axis_x, const Vec3& axis_y, const Vec3& axis_z) noexcept
    {
        // 行优先：(row, col) = 第 col 个轴的第 row 个分量
        const float m00 = axis_x[0], m01 = axis_y[0], m02 = axis_z[0];
        const float m10 = axis_x[1], m11 = axis_y[1], m12 = axis_z[1];
        const float m20 = axis_x[2], m21 = axis_y[2], m22 = axis_z[2];

        const float trace = m00 + m11 + m22;
        Quat result(UninitializedTag{});

        if (trace > 0.0f)
        {
            const float s = ::ID::Math::Detail::sqrt(trace + 1.0f) * 2.0f;
            result.w() = 0.25f * s;
            result.x() = (m21 - m12) / s;
            result.y() = (m02 - m20) / s;
            result.z() = (m10 - m01) / s;
        }
        else if (m00 > m11 && m00 > m22)
        {
            const float s = ::ID::Math::Detail::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
            result.w() = (m21 - m12) / s;
            result.x() = 0.25f * s;
            result.y() = (m01 + m10) / s;
            result.z() = (m02 + m20) / s;
        }
        else if (m11 > m22)
        {
            const float s = ::ID::Math::Detail::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
            result.w() = (m02 - m20) / s;
            result.x() = (m01 + m10) / s;
            result.y() = 0.25f * s;
            result.z() = (m12 + m21) / s;
        }
        else
        {
            const float s = ::ID::Math::Detail::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
            result.w() = (m10 - m01) / s;
            result.x() = (m02 + m20) / s;
            result.y() = (m12 + m21) / s;
            result.z() = 0.25f * s;
        }

        return result.normalized();
    }

    ID_FORCEINLINE constexpr Geometry2D::OBB<Geometry2D::OBBDataStructure::CenterAndAxes> obb2_nan_axes_obb() noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Geometry2D::Position nan_position{ nan_value, nan_value };
        const Vec2 nan_vector{ nan_value, nan_value };
        return Geometry2D::OBB<Geometry2D::OBBDataStructure::CenterAndAxes>{ nan_position, nan_vector, nan_vector, nan_vector };
    }

    ID_FORCEINLINE constexpr Geometry3D::OBB<Geometry3D::OBBDataStructure::CenterAndAxes> obb3_nan_axes_obb() noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        const Geometry3D::Position nan_position{ nan_value, nan_value, nan_value };
        const Vec3 nan_vector{ nan_value, nan_value, nan_value };
        return Geometry3D::OBB<Geometry3D::OBBDataStructure::CenterAndAxes>{ nan_position, nan_vector, nan_vector, nan_vector, nan_vector };
    }

    template <Geometry2D::OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr void obb2_axes(const Geometry2D::OBB<DataStructure>& obb, Vec2& axis_x, Vec2& axis_y) noexcept
    {
        if constexpr (DataStructure == Geometry2D::OBBDataStructure::CenterAndAxes)
        {
            axis_x = obb.axis_x;
            axis_y = obb.axis_y;
        }
        else
        {
            axis_x = obb.axis_x;
            axis_y = obb_ccw_perpendicular(obb.axis_x);
        }
    }

    template <Geometry3D::OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr void obb3_axes(const Geometry3D::OBB<DataStructure>& obb, Vec3& axis_x, Vec3& axis_y, Vec3& axis_z) noexcept
    {
        if constexpr (DataStructure == Geometry3D::OBBDataStructure::CenterAndAxes)
        {
            axis_x = obb.axis_x;
            axis_y = obb.axis_y;
            axis_z = obb.axis_z;
        }
        else
        {
            axis_x = obb.orientation.rotate(Vec3{ 1.0f, 0.0f, 0.0f });
            axis_y = obb.orientation.rotate(Vec3{ 0.0f, 1.0f, 0.0f });
            axis_z = obb.orientation.rotate(Vec3{ 0.0f, 0.0f, 1.0f });
        }
    }

    template <Geometry2D::OBBDataStructure DataStructure, typename... ExtraValueTypes>
    ID_FORCEINLINE constexpr float obb2_scale(const Geometry2D::OBB<DataStructure>& obb, const ExtraValueTypes&... extra_values) noexcept
    {
        if constexpr (DataStructure == Geometry2D::OBBDataStructure::CenterAndAxes)
        {
            return geo_calc_scale(obb.center, obb.axis_x, obb.axis_y, obb.half_extent, extra_values...);
        }
        else
        {
            // CenterAndXAxis：派生出的局部 Y 轴分量与 axis_x 等幅，不重复计入
            return geo_calc_scale(obb.center, obb.axis_x, obb.half_extent, extra_values...);
        }
    }

    template <Geometry3D::OBBDataStructure DataStructure, typename... ExtraValueTypes>
    ID_FORCEINLINE constexpr float obb3_scale(const Geometry3D::OBB<DataStructure>& obb, const ExtraValueTypes&... extra_values) noexcept
    {
        if constexpr (DataStructure == Geometry3D::OBBDataStructure::CenterAndAxes)
        {
            return geo_calc_scale(obb.center, obb.axis_x, obb.axis_y, obb.axis_z, obb.half_extent, extra_values...);
        }
        else
        {
            return geo_calc_scale(obb.center,
                                  obb.orientation.x(), obb.orientation.y(), obb.orientation.z(), obb.orientation.w(),
                                  obb.half_extent, extra_values...);
        }
    }

    /**
     *  @brief `obb3_scale` 的“已确认全部字段有限”版本（平衡归约，同一 `scale` 构成）
     *  @note 前置条件：调用方已用 `is_degenerate(obb)` 与 `geo_all_finite(extra_values...)` 排除非有限输入；
     *        有限输入下最大值与折叠次序无关，结果与 `obb3_scale` 同值
     */
    template <Geometry3D::OBBDataStructure DataStructure, typename... ExtraValueTypes>
    ID_FORCEINLINE constexpr float obb3_scale_finite(const Geometry3D::OBB<DataStructure>& obb, const ExtraValueTypes&... extra_values) noexcept
    {
        if constexpr (DataStructure == Geometry3D::OBBDataStructure::CenterAndAxes)
        {
            return geo_calc_scale_finite(obb.center, obb.axis_x, obb.axis_y, obb.axis_z, obb.half_extent, extra_values...);
        }
        else
        {
            return geo_calc_scale_finite(obb.center,
                                         obb.orientation.x(), obb.orientation.y(), obb.orientation.z(), obb.orientation.w(),
                                         obb.half_extent, extra_values...);
        }
    }

    /**
     *  @brief 3D `OBB` 点包含的标量直线路径（`ID_MATH_NO_SIMD` 与常量求值走这里）
     *  @param obb 待判定的 `OBB`（两种表示都支持）
     *  @param point 待判定点
     *  @return 判据不变：非有限 / 退化盒或非有限点返回 `false`；盒内点返回 `true`
     *  @note 与 `is_degenerate(obb) || !geo_all_finite(point)` + `obb3_axes` + 夹取距离平方 +
     *        `obb3_scale_finite` 的逐式结果相同，省掉两趟扫描之间的 CSE 压力：
     *        - 有限性用 `v - v` 探测（有限分量恒为 `+0`，NaN / ±Inf 得 NaN，相加后判零；与
     *          `is_finite_value` 的常量求值分支同一判据），不再取 18 个绝对值 —— 否则这些绝对值
     *          与盒外分支里 `obb3_scale_finite` 的绝对值被公共子表达式合并，18 个标量必须同时存活
     *        - 半尺寸非负与三根轴的模平方（`((0 + x²) + y²) + z²` 左结合，与 `length_squared()` 逐位同值）
     *          合进同一次判定；朝向表示的四元数模平方判据同原式
     *        - 夹取距离平方按 `((gx² + gy²) + gz²)` 左结合；盒内点（距离平方为 `+0`）直接成功，
     *          `scale` 与容差只在盒外分支里算
     */
    template <Geometry3D::OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool obb3_contains_point_scalar(const Geometry3D::OBB<DataStructure>& obb,
                                                             const Geometry3D::Position& point) noexcept
    {
        // 有限性探测：`v - v` 对有限分量恒为 `+0`、对 NaN / ±Inf 得 NaN，相加后判零
        // （与 `is_finite_value` 的常量求值分支同一判据）。每个输入向量先各自求和，再按平衡树合并：
        // 依赖深度从 18 级降到 5 级，且不逐分量比较（x86 上没有谓词寄存器，布尔 `and` 链会落栈）
        const auto vector_probe = [](float a, float b, float c) constexpr noexcept
        {
            return ((a - a) + (b - b)) + (c - c);
        };
        const float probe_center = vector_probe(obb.center[0], obb.center[1], obb.center[2]);
        const float probe_half = vector_probe(obb.half_extent[0], obb.half_extent[1], obb.half_extent[2]);
        const float probe_point = vector_probe(point[0], point[1], point[2]);
        float probe_orientation = 0.0f;
        if constexpr (DataStructure == Geometry3D::OBBDataStructure::CenterAndAxes)
        {
            probe_orientation = (vector_probe(obb.axis_x[0], obb.axis_x[1], obb.axis_x[2])
                                 + vector_probe(obb.axis_y[0], obb.axis_y[1], obb.axis_y[2]))
                              + vector_probe(obb.axis_z[0], obb.axis_z[1], obb.axis_z[2]);
        }
        else
        {
            const Quat& orientation = obb.orientation;
            probe_orientation = vector_probe(orientation.x(), orientation.y(), orientation.z())
                              + (orientation.w() - orientation.w());
        }
        const float probe = (probe_center + probe_half) + (probe_point + probe_orientation);
        const bool extents_usable = static_cast<bool>((obb.half_extent[0] >= 0.0f)
                                                      & (obb.half_extent[1] >= 0.0f)
                                                      & (obb.half_extent[2] >= 0.0f));
        bool axes_usable = false;
        if constexpr (DataStructure == Geometry3D::OBBDataStructure::CenterAndAxes)
        {
            const float length_x = ((0.0f + obb.axis_x[0] * obb.axis_x[0]) + obb.axis_x[1] * obb.axis_x[1])
                                 + obb.axis_x[2] * obb.axis_x[2];
            const float length_y = ((0.0f + obb.axis_y[0] * obb.axis_y[0]) + obb.axis_y[1] * obb.axis_y[1])
                                 + obb.axis_y[2] * obb.axis_y[2];
            const float length_z = ((0.0f + obb.axis_z[0] * obb.axis_z[0]) + obb.axis_z[1] * obb.axis_z[1])
                                 + obb.axis_z[2] * obb.axis_z[2];
            axes_usable = static_cast<bool>((length_x > kGeometryZeroToleranceSquared)
                                            & (length_y > kGeometryZeroToleranceSquared)
                                            & (length_z > kGeometryZeroToleranceSquared));
        }
        else
        {
            axes_usable = obb.orientation.length_squared() > kGeometryZeroToleranceSquared;
        }
        if (!static_cast<bool>((probe == 0.0f) & extents_usable & axes_usable))
        {
            return false;
        }

        Vec3 axis_x{};
        Vec3 axis_y{};
        Vec3 axis_z{};
        ::ID::Math::Detail::obb3_axes(obb, axis_x, axis_y, axis_z);
        const Vec3 offset = point - obb.center;
        const float local_x = offset.dot(axis_x);
        const float local_y = offset.dot(axis_y);
        const float local_z = offset.dot(axis_z);
        const float excess_x = abs(local_x) - obb.half_extent[0];
        const float excess_y = abs(local_y) - obb.half_extent[1];
        const float excess_z = abs(local_z) - obb.half_extent[2];
        const float gap_x = excess_x > 0.0f ? excess_x : 0.0f;
        const float gap_y = excess_y > 0.0f ? excess_y : 0.0f;
        const float gap_z = excess_z > 0.0f ? excess_z : 0.0f;
        const float distance_sq = gap_x * gap_x + gap_y * gap_y + gap_z * gap_z;
        if (!(distance_sq > 0.0f))
        {
            return true;
        }
        // 盒外点：全部输入已确认有限，scale 走定点展开归约（与 obb3_scale 同值，非负绝对值最大者）
        const float tolerance = ::ID::Math::Detail::geo_finite_tolerance(
            ::ID::Math::Detail::obb3_scale_finite(obb, point));
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

#if ID_MATH_SIMD_SSE2
    // 3 通道向量按 (x, y, z, 0) 装进寄存器：只读 3 个 float、不越界读第 4 个 float；
    // 用几何热路径的浮点通道装载形态（见 Detail/Simd.hpp 的三通道装载说明）
    template <typename VectorType>
    ID_FORCEINLINE __m128 obb3_load3_lanes(const VectorType& value) noexcept
    {
        return ::ID::Math::Detail::simd_load3_geometry_f32(value.data());
    }

    // 4 通道绝对值的最大者：逐分量 max 后水平归约（全部有限时与折叠次序无关，取满 4 个通道）
    ID_FORCEINLINE float obb3_reduce_max_ps(__m128 merged) noexcept
    {
        merged = _mm_max_ps(merged, _mm_shuffle_ps(merged, merged, _MM_SHUFFLE(1, 1, 1, 1)));
        merged = _mm_max_ps(merged, _mm_shuffle_ps(merged, merged, _MM_SHUFFLE(2, 2, 2, 2)));
        merged = _mm_max_ps(merged, _mm_shuffle_ps(merged, merged, _MM_SHUFFLE(3, 3, 3, 3)));
        return _mm_cvtss_f32(merged);
    }

    // 局部坐标夹取距离平方：`((gx² + gy²) + gz²)` 左结合求和，与标量表达式同序
    ID_FORCEINLINE float obb3_local_gap_squared_ps(__m128 locals, __m128 half_extent_lanes) noexcept
    {
        const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        const __m128 excess = _mm_sub_ps(_mm_and_ps(locals, abs_mask), half_extent_lanes);
        const __m128 gap = _mm_max_ps(excess, _mm_setzero_ps());
        const __m128 squared = _mm_mul_ps(gap, gap);
        const __m128 sum_xy = _mm_add_ss(squared, _mm_shuffle_ps(squared, squared, _MM_SHUFFLE(1, 1, 1, 1)));
        return _mm_cvtss_f32(_mm_add_ss(sum_xy, _mm_shuffle_ps(squared, squared, _MM_SHUFFLE(2, 2, 2, 2))));
    }

    /**
     *  @brief 3D `OBB`（`CenterAndAxes`）点包含的 SSE2 直线路径
     *  @note 判据与标量路径逐项同值：
     *        - 18 个输入分量（`center` / 三轴 / `half_extent` / `point`）的有限性、3 个半尺寸非负性与
     *          三根轴各自的模平方合并成一次掩码判定（`cmple` / `cmpge` / `cmpgt`，NaN 比较为 false）
     *        - 三根轴的模平方是**逐轴**判据：每根轴各自 `length_squared() > kGeometryZeroToleranceSquared`，
     *          与 `is_degenerate(OBB)` 和标量 `contains` 的退化分支一致。先把三轴转置，转置后通道 i 恰好
     *          是第 i 根轴的三个分量，再逐通道做 `(x² + y²) + z²` 左结合求和（与 `length_squared()` 的
     *          标量左结合同序，前导 `0 +` 只把 -0 归成 +0，`x*x` 本身已非负）。跨轴按通道求和得到的是轴矩阵
     *          的行范数，零轴 / 非正交轴 / 非单位轴输入上它与逐轴模平方不同，不能替代逐轴判据。
     *          通道 3 恒为 0，比较恒假，掩码只取前 3 个通道
     *        - 局部坐标复用同一组转置列：按 `offset` 的三通道广播做线性组合，逐通道结果等于
     *          `offset.dot(axis_*)` 的标量左结合求和（省掉三次水平求和与它们的依赖链）
     *        - 盒子内点用 `|local_i| <= half_extent_i` 逐轴掩码直接成功（与距离平方为 `+0` 同值，
     *          不进入距离平方归约、`scale` 与容差）；盒外点算夹取距离平方与 `scale`（复用已算好的
     *          绝对向量归约，有限输入下与 `obb3_scale_finite` 同值），容差走 `geo_finite_tolerance`
     *          （非负有限 scale 的同值快路径）
     */
    ID_FORCEINLINE bool obb3_contains_point_axes_simd(const Geometry3D::OBB<Geometry3D::OBBDataStructure::CenterAndAxes>& obb,
                                                      const Geometry3D::Position& point) noexcept
    {
        const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        const __m128 limit = _mm_set1_ps(std::numeric_limits<float>::max());
        const __m128 zero = _mm_setzero_ps();

        const __m128 half_extent_lanes = obb3_load3_lanes(obb.half_extent);
        const __m128 center_lanes = obb3_load3_lanes(obb.center);
        const __m128 axis_x_lanes = obb3_load3_lanes(obb.axis_x);
        const __m128 axis_y_lanes = obb3_load3_lanes(obb.axis_y);
        const __m128 axis_z_lanes = obb3_load3_lanes(obb.axis_z);
        const __m128 probe_lanes = obb3_load3_lanes(point);

        const __m128 abs_center = _mm_and_ps(center_lanes, abs_mask);
        const __m128 abs_half = _mm_and_ps(half_extent_lanes, abs_mask);
        const __m128 abs_x = _mm_and_ps(axis_x_lanes, abs_mask);
        const __m128 abs_y = _mm_and_ps(axis_y_lanes, abs_mask);
        const __m128 abs_z = _mm_and_ps(axis_z_lanes, abs_mask);
        const __m128 abs_point = _mm_and_ps(probe_lanes, abs_mask);

        const __m128 finite = _mm_and_ps(_mm_cmple_ps(abs_center, limit),
                              _mm_and_ps(_mm_cmple_ps(abs_half, limit),
                              _mm_and_ps(_mm_cmple_ps(abs_x, limit),
                              _mm_and_ps(_mm_cmple_ps(abs_y, limit),
                              _mm_and_ps(_mm_cmple_ps(abs_z, limit), _mm_cmple_ps(abs_point, limit))))));
        const __m128 extents = _mm_cmpge_ps(half_extent_lanes, zero);
        // 三轴转置成列：转置后 column_x/column_y/column_z 的通道 i 分别是第 i 根轴的 x/y/z 分量，
        // 一根轴的全部分量因此落在单个通道里，逐轴模平方与局部坐标都能按通道并行算
        __m128 column_x = axis_x_lanes;
        __m128 column_y = axis_y_lanes;
        __m128 column_z = axis_z_lanes;
        __m128 column_pad = zero;
        _MM_TRANSPOSE4_PS(column_x, column_y, column_z, column_pad);
        // 逐轴模平方：通道 i = 第 i 根轴的 (x² + y²) + z²，与 length_squared() 的标量左结合同序
        // （前导 `0 +` 只把 -0 归成 +0，`x*x` 本身已非负）；通道 3 恒为 0，比较恒假，掩码只取前 3 个通道
        const __m128 axis_sq = _mm_add_ps(_mm_add_ps(_mm_mul_ps(column_x, column_x),
                                                     _mm_mul_ps(column_y, column_y)),
                                          _mm_mul_ps(column_z, column_z));
        const __m128 axes_ok = _mm_cmpgt_ps(axis_sq, _mm_set1_ps(kGeometryZeroToleranceSquared));
        if (_mm_movemask_ps(_mm_and_ps(_mm_and_ps(finite, extents), axes_ok)) != 0x7)
        {
            return false;
        }

        // 局部坐标是转置列的三通道线性组合：lane i 等于 dot(axis_i, offset)
        const __m128 offset = _mm_sub_ps(probe_lanes, center_lanes);
        const __m128 offset_x = _mm_shuffle_ps(offset, offset, _MM_SHUFFLE(0, 0, 0, 0));
        const __m128 offset_y = _mm_shuffle_ps(offset, offset, _MM_SHUFFLE(1, 1, 1, 1));
        const __m128 offset_z = _mm_shuffle_ps(offset, offset, _MM_SHUFFLE(2, 2, 2, 2));
        const __m128 locals = _mm_add_ps(_mm_add_ps(_mm_mul_ps(column_x, offset_x), _mm_mul_ps(column_y, offset_y)),
                                         _mm_mul_ps(column_z, offset_z));
        // 盒内快判：`|local_i| <= half_extent_i` 逐轴成立时三轴夹取距离全为 `0`、距离平方为 `+0`，
        // 与下面的距离平方判据同值（通道 3 为 `0 <= 0` 恒真）；不进入距离平方与 `scale`
        const __m128 inside = _mm_cmple_ps(_mm_and_ps(locals, abs_mask), half_extent_lanes);
        if (_mm_movemask_ps(inside) == 0xF)
        {
            return true;
        }
        const float distance_sq = obb3_local_gap_squared_ps(locals, half_extent_lanes);
        if (!(distance_sq > 0.0f))
        {
            return true;
        }
        const __m128 merged = _mm_max_ps(_mm_max_ps(abs_center, abs_half),
                                         _mm_max_ps(_mm_max_ps(abs_x, abs_y), _mm_max_ps(abs_z, abs_point)));
        const float tolerance = ::ID::Math::Detail::geo_finite_tolerance(
            ::ID::Math::Detail::simd_max3_lanes_ps(merged));
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

    /**
     *  @brief 3D `OBB`（`CenterHalfExtentOrientation`）点包含的 SSE2 直线路径
     *  @note 有限性覆盖 `center` / `half_extent` / 朝向四元数 4 分量 / `point`；局部轴仍走
     *        `obb3_axes`（`orientation.rotate(e_i)`，与标量路径同序）；盒外点的 `scale` 构成与
     *        `obb3_scale` 一致（四元数四分量而不是派生轴）。
     */
    ID_FORCEINLINE bool obb3_contains_point_orientation_simd(const Geometry3D::OBB<Geometry3D::OBBDataStructure::CenterHalfExtentOrientation>& obb,
                                                             const Geometry3D::Position& point) noexcept
    {
        const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        const __m128 limit = _mm_set1_ps(std::numeric_limits<float>::max());
        const __m128 zero = _mm_setzero_ps();

        const __m128 half_extent_lanes = obb3_load3_lanes(obb.half_extent);
        const __m128 abs_center = _mm_and_ps(obb3_load3_lanes(obb.center), abs_mask);
        const __m128 abs_half = _mm_and_ps(half_extent_lanes, abs_mask);
        const __m128 abs_point = _mm_and_ps(obb3_load3_lanes(point), abs_mask);
        const __m128 abs_orientation = _mm_and_ps(_mm_loadu_ps(obb.orientation.data()), abs_mask);

        const __m128 finite = _mm_and_ps(_mm_cmple_ps(abs_center, limit),
                              _mm_and_ps(_mm_cmple_ps(abs_half, limit),
                              _mm_and_ps(_mm_cmple_ps(abs_point, limit), _mm_cmple_ps(abs_orientation, limit))));
        const __m128 extents = _mm_cmpge_ps(half_extent_lanes, zero);
        if (_mm_movemask_ps(_mm_and_ps(finite, extents)) != 0xF)
        {
            return false;
        }
        if (!(obb.orientation.length_squared() > kGeometryZeroToleranceSquared))
        {
            return false;
        }

        Vec3 axis_x{};
        Vec3 axis_y{};
        Vec3 axis_z{};
        obb3_axes(obb, axis_x, axis_y, axis_z);

        const Vec3 offset = point - obb.center;
        const __m128 locals = _mm_set_ps(0.0f, offset.dot(axis_z), offset.dot(axis_y), offset.dot(axis_x));
        const float distance_sq = obb3_local_gap_squared_ps(locals, half_extent_lanes);
        if (!(distance_sq > 0.0f))
        {
            return true;
        }
        const __m128 merged = _mm_max_ps(_mm_max_ps(abs_center, abs_half),
                                         _mm_max_ps(abs_point, abs_orientation));
        // 朝向表示的四元数四分量都进 scale，这里必须取满四个通道
        const float tolerance = ::ID::Math::Detail::geo_finite_tolerance(obb3_reduce_max_ps(merged));
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }
#endif
} // namespace ID::Math::Detail

namespace ID::Math::Geometry2D
{
    using OBBCenterAxes = OBB<OBBDataStructure::CenterAndAxes>;
    using OBBCenterXAxis = OBB<OBBDataStructure::CenterAndXAxis>;

    template <>
    ID_FORCEINLINE constexpr OBBCenterXAxis convert_structure<OBBDataStructure::CenterAndAxes, OBBDataStructure::CenterAndXAxis>(const OBBCenterAxes& obb) noexcept
    {
        return OBBCenterXAxis{ obb.center, obb.axis_x, obb.half_extent };
    }

    template <>
    ID_FORCEINLINE constexpr OBBCenterAxes convert_structure<OBBDataStructure::CenterAndXAxis, OBBDataStructure::CenterAndAxes>(const OBBCenterXAxis& obb) noexcept
    {
        return OBBCenterAxes{ obb.center, obb.axis_x, ::ID::Math::Detail::obb_ccw_perpendicular(obb.axis_x), obb.half_extent };
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const OBB<DataStructure>& obb) noexcept
    {
        const bool extents_usable = static_cast<bool>((obb.half_extent[0] >= 0.0f) & (obb.half_extent[1] >= 0.0f));

        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            const bool axes_usable = static_cast<bool>((obb.axis_x.length_squared() > kGeometryZeroToleranceSquared)
                                                       & (obb.axis_y.length_squared() > kGeometryZeroToleranceSquared));
            return !static_cast<bool>(extents_usable
                                      & ::ID::Math::Detail::geo_all_finite(obb.center, obb.axis_x, obb.axis_y, obb.half_extent)
                                      & axes_usable);
        }
        else
        {
            // CenterAndXAxis：局部 Y 轴由 ccw(axis_x) 得到，与 axis_x 等长，判 axis_x 即可
            const bool axes_usable = obb.axis_x.length_squared() > kGeometryZeroToleranceSquared;
            return !static_cast<bool>(extents_usable
                                      & ::ID::Math::Detail::geo_all_finite(obb.center, obb.axis_x, obb.half_extent)
                                      & axes_usable);
        }
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const OBB<DataStructure>& obb) noexcept
    {
        Vec2 axis_x{};
        Vec2 axis_y{};
        ::ID::Math::Detail::obb2_axes(obb, axis_x, axis_y);

        Vec2 radius{};
        for (std::size_t i = 0; i < 2; ++i)
        {
            radius[i] = abs(axis_x[i]) * obb.half_extent[0] + abs(axis_y[i]) * obb.half_extent[1];
        }

        return AABB<AABBDataStructure::MinMax>{ obb.center - radius, obb.center + radius };
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(obb))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return 4.0f * obb.half_extent[0] * obb.half_extent[1];
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr OBB<OBBDataStructure::CenterAndAxes> from_aabb(const AABB<DataStructure>& box) noexcept
    {
        Position minimum{};
        Position maximum{};
        if constexpr (DataStructure == AABBDataStructure::MinMax)
        {
            minimum = box.min;
            maximum = box.max;
        }
        else
        {
            minimum = box.center - box.half_extent;
            maximum = box.center + box.half_extent;
        }
        if (!::ID::Math::Detail::geo_all_finite(minimum, maximum)
            || !::ID::Math::Detail::less_equal(minimum[0], maximum[0])
            || !::ID::Math::Detail::less_equal(minimum[1], maximum[1]))
        {
            return ::ID::Math::Detail::obb2_nan_axes_obb();
        }
        const Vec2 half_extent_value = (maximum - minimum) * 0.5f;
        return OBBCenterAxes{ minimum + half_extent_value, Vec2{ 1.0f, 0.0f }, Vec2{ 0.0f, 1.0f }, half_extent_value };
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        if (is_degenerate(obb) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        Vec2 axis_x{};
        Vec2 axis_y{};
        ::ID::Math::Detail::obb2_axes(obb, axis_x, axis_y);

        const Vec2 offset = point - obb.center;
        const float local_x = offset.dot(axis_x);
        const float local_y = offset.dot(axis_y);
        if (abs(local_x) <= obb.half_extent[0] && abs(local_y) <= obb.half_extent[1])
        {
            // 盒内点直接返回 point 本身，逐位相等且省去一次重建
            return point;
        }
        const float clamped_x = clamp(local_x, -obb.half_extent[0], obb.half_extent[0]);
        const float clamped_y = clamp(local_y, -obb.half_extent[1], obb.half_extent[1]);
        return obb.center + axis_x * clamped_x + axis_y * clamped_y;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        if (is_degenerate(obb) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        Vec2 axis_x{};
        Vec2 axis_y{};
        ::ID::Math::Detail::obb2_axes(obb, axis_x, axis_y);

        const Vec2 offset = point - obb.center;
        const float local_x = offset.dot(axis_x);
        const float local_y = offset.dot(axis_y);
        if (abs(local_x) <= obb.half_extent[0] && abs(local_y) <= obb.half_extent[1])
        {
            return 0.0f;
        }
        const float clamped_x = clamp(local_x, -obb.half_extent[0], obb.half_extent[0]);
        const float clamped_y = clamp(local_y, -obb.half_extent[1], obb.half_extent[1]);
        const Position nearest = obb.center + axis_x * clamped_x + axis_y * clamped_y;
        return (point - nearest).length_squared();
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        return sqrt(distance_squared(obb, point));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        if (is_degenerate(obb) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        Vec2 axis_x{};
        Vec2 axis_y{};
        ::ID::Math::Detail::obb2_axes(obb, axis_x, axis_y);

        const Vec2 offset = point - obb.center;
        const float local_x = offset.dot(axis_x);
        const float local_y = offset.dot(axis_y);
        // 局部坐标夹取的距离平方：两根轴是正交单位基（前提），局部坐标是等距坐标，
        // 与先重建最近点再求距离数学等价；各分量是 gap² 之和的形式（同 closest_point 链的求值顺序）
        const float excess_x = abs(local_x) - obb.half_extent[0];
        const float excess_y = abs(local_y) - obb.half_extent[1];
        const float gap_x = excess_x > 0.0f ? excess_x : 0.0f;
        const float gap_y = excess_y > 0.0f ? excess_y : 0.0f;
        const float distance_sq = gap_x * gap_x + gap_y * gap_y;
        if (!(distance_sq > 0.0f))
        {
            return true; // 盒内点：距离平方为 0，恒在容差平方内
        }
        const float tolerance = geometry_tolerance(::ID::Math::Detail::obb2_scale(obb, point));
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

    template <OBBDataStructure OuterDataStructure, OBBDataStructure InnerDataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<OuterDataStructure>& outer, const OBB<InnerDataStructure>& inner) noexcept
    {
        if (is_degenerate(outer) || is_degenerate(inner))
        {
            return false;
        }

        Vec2 outer_axis_x{};
        Vec2 outer_axis_y{};
        ::ID::Math::Detail::obb2_axes(outer, outer_axis_x, outer_axis_y);
        Vec2 inner_axis_x{};
        Vec2 inner_axis_y{};
        ::ID::Math::Detail::obb2_axes(inner, inner_axis_x, inner_axis_y);

        const float scale_outer = ::ID::Math::Detail::obb2_scale(outer);
        const float scale_inner = ::ID::Math::Detail::obb2_scale(inner);
        const float tolerance = geometry_tolerance(scale_outer > scale_inner ? scale_outer : scale_inner);
        const Vec2 center_offset = inner.center - outer.center;

        const Vec2* outer_axes[2]{ &outer_axis_x, &outer_axis_y };
        const float inner_half[2]{ inner.half_extent[0], inner.half_extent[1] };
        for (std::size_t i = 0; i < 2; ++i)
        {
            const Vec2& outer_axis = *outer_axes[i];
            const float center_projection = abs(center_offset.dot(outer_axis));
            const float inner_projection = inner_half[0] * abs(inner_axis_x.dot(outer_axis))
                                         + inner_half[1] * abs(inner_axis_y.dot(outer_axis));
            if (!::ID::Math::Detail::less_equal(center_projection + inner_projection, outer.half_extent[i] + tolerance))
            {
                return false;
            }
        }
        return true;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr OBB<OBBDataStructure::CenterAndAxes> transformed(const Matrix<float, 3, 3>& matrix, const OBB<DataStructure>& obb) noexcept
    {
        if (!::ID::Math::Detail::geo_is_affine_2d(matrix) || is_degenerate(obb))
        {
            return ::ID::Math::Detail::obb2_nan_axes_obb();
        }

        Vec2 axis_x{};
        Vec2 axis_y{};
        ::ID::Math::Detail::obb2_axes(obb, axis_x, axis_y);

        Position new_center{};
        if (!transform_point(matrix, obb.center, new_center) || !::ID::Math::Detail::geo_all_finite(new_center))
        {
            return ::ID::Math::Detail::obb2_nan_axes_obb();
        }
        const Vec2 transformed_x = transform_direction(matrix, axis_x);
        const Vec2 transformed_y = transform_direction(matrix, axis_y);
        if (!::ID::Math::Detail::geo_all_finite(transformed_x, transformed_y))
        {
            return ::ID::Math::Detail::obb2_nan_axes_obb();
        }
        const float length_sq_x = transformed_x.length_squared();
        const float length_sq_y = transformed_y.length_squared();
        if (!::ID::Math::Detail::geo_all_finite(length_sq_x, length_sq_y) || !(length_sq_x > 0.0f) || !(length_sq_y > 0.0f))
        {
            return ::ID::Math::Detail::obb2_nan_axes_obb();
        }
        const float length_x = sqrt(length_sq_x);
        const float length_y = sqrt(length_sq_y);
        const Vec2 unit_x = transformed_x * (1.0f / length_x);
        Vec2 unit_y = transformed_y * (1.0f / length_y);
        if (!::ID::Math::Detail::less_equal(abs(unit_x.dot(unit_y)), kGeometryRelativeEpsilon))
        {
            return ::ID::Math::Detail::obb2_nan_axes_obb();
        }
        // 镜像（负行列式）时翻转一个轴，保持逆时针基；OBB 关于中心对称，几何集合不变
        const float cross_value = unit_x[0] * unit_y[1] - unit_x[1] * unit_y[0];
        if (::ID::Math::Detail::less(cross_value, 0.0f))
        {
            unit_y = -unit_y;
        }
        return OBBCenterAxes{ new_center, unit_x, unit_y,
                              Vec2{ obb.half_extent[0] * length_x, obb.half_extent[1] * length_y } };
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    using OBBCenterAxes = OBB<OBBDataStructure::CenterAndAxes>;
    using OBBCenterHalfExtentOrientation = OBB<OBBDataStructure::CenterHalfExtentOrientation>;

    template <>
    ID_FORCEINLINE constexpr OBBCenterAxes convert_structure<OBBDataStructure::CenterHalfExtentOrientation, OBBDataStructure::CenterAndAxes>(const OBBCenterHalfExtentOrientation& obb) noexcept
    {
        return OBBCenterAxes{ obb.center,
                              obb.orientation.rotate(Vec3{ 1.0f, 0.0f, 0.0f }),
                              obb.orientation.rotate(Vec3{ 0.0f, 1.0f, 0.0f }),
                              obb.orientation.rotate(Vec3{ 0.0f, 0.0f, 1.0f }),
                              obb.half_extent };
    }

    template <>
    ID_FORCEINLINE constexpr OBBCenterHalfExtentOrientation convert_structure<OBBDataStructure::CenterAndAxes, OBBDataStructure::CenterHalfExtentOrientation>(const OBBCenterAxes& obb) noexcept
    {
        return OBBCenterHalfExtentOrientation{ obb.center,
                                               ::ID::Math::Detail::obb_orientation_from_axes(obb.axis_x, obb.axis_y, obb.axis_z),
                                               obb.half_extent };
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const OBB<DataStructure>& obb) noexcept
    {
        const bool extents_usable = static_cast<bool>((obb.half_extent[0] >= 0.0f) & (obb.half_extent[1] >= 0.0f)
                                                       & (obb.half_extent[2] >= 0.0f));

        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            const bool axes_usable = static_cast<bool>((obb.axis_x.length_squared() > kGeometryZeroToleranceSquared)
                                                       & (obb.axis_y.length_squared() > kGeometryZeroToleranceSquared)
                                                       & (obb.axis_z.length_squared() > kGeometryZeroToleranceSquared));
            return !static_cast<bool>(extents_usable
                                      & ::ID::Math::Detail::geo_all_finite(obb.center, obb.axis_x, obb.axis_y, obb.axis_z, obb.half_extent)
                                      & axes_usable);
        }
        else
        {
            const bool axes_usable = obb.orientation.length_squared() > kGeometryZeroToleranceSquared;
            return !static_cast<bool>(extents_usable
                                      & ::ID::Math::Detail::geo_all_finite(obb.center, obb.half_extent)
                                      & ::ID::Math::Detail::geo_all_finite(obb.orientation.x(), obb.orientation.y(), obb.orientation.z(), obb.orientation.w())
                                      & axes_usable);
        }
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const OBB<DataStructure>& obb) noexcept
    {
        Vec3 axis_x{};
        Vec3 axis_y{};
        Vec3 axis_z{};
        ::ID::Math::Detail::obb3_axes(obb, axis_x, axis_y, axis_z);

        Vec3 radius{};
        for (std::size_t i = 0; i < 3; ++i)
        {
            radius[i] = abs(axis_x[i]) * obb.half_extent[0]
                      + abs(axis_y[i]) * obb.half_extent[1]
                      + abs(axis_z[i]) * obb.half_extent[2];
        }

        return AABB<AABBDataStructure::MinMax>{ obb.center - radius, obb.center + radius };
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float volume(const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(obb))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return 8.0f * obb.half_extent[0] * obb.half_extent[1] * obb.half_extent[2];
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float surface_area(const OBB<DataStructure>& obb) noexcept
    {
        if (is_degenerate(obb))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const float hx = obb.half_extent[0];
        const float hy = obb.half_extent[1];
        const float hz = obb.half_extent[2];
        return 8.0f * (hx * hy + hy * hz + hz * hx);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr OBB<OBBDataStructure::CenterAndAxes> from_aabb(const AABB<DataStructure>& box) noexcept
    {
        Position minimum{};
        Position maximum{};
        if constexpr (DataStructure == AABBDataStructure::MinMax)
        {
            minimum = box.min;
            maximum = box.max;
        }
        else
        {
            minimum = box.center - box.half_extent;
            maximum = box.center + box.half_extent;
        }
        if (!::ID::Math::Detail::geo_all_finite(minimum, maximum)
            || !::ID::Math::Detail::less_equal(minimum[0], maximum[0])
            || !::ID::Math::Detail::less_equal(minimum[1], maximum[1])
            || !::ID::Math::Detail::less_equal(minimum[2], maximum[2]))
        {
            return ::ID::Math::Detail::obb3_nan_axes_obb();
        }
        const Vec3 half_extent_value = (maximum - minimum) * 0.5f;
        return OBBCenterAxes{ minimum + half_extent_value,
                              Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f },
                              half_extent_value };
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        if (is_degenerate(obb) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        Vec3 axis_x{};
        Vec3 axis_y{};
        Vec3 axis_z{};
        ::ID::Math::Detail::obb3_axes(obb, axis_x, axis_y, axis_z);

        const Vec3 offset = point - obb.center;
        const float local_x = offset.dot(axis_x);
        const float local_y = offset.dot(axis_y);
        const float local_z = offset.dot(axis_z);
        if (abs(local_x) <= obb.half_extent[0]
            && abs(local_y) <= obb.half_extent[1]
            && abs(local_z) <= obb.half_extent[2])
        {
            // 盒内点直接返回 point 本身，逐位相等且省去一次重建
            return point;
        }
        const float clamped_x = clamp(local_x, -obb.half_extent[0], obb.half_extent[0]);
        const float clamped_y = clamp(local_y, -obb.half_extent[1], obb.half_extent[1]);
        const float clamped_z = clamp(local_z, -obb.half_extent[2], obb.half_extent[2]);
        return obb.center + axis_x * clamped_x + axis_y * clamped_y + axis_z * clamped_z;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        if (is_degenerate(obb) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        Vec3 axis_x{};
        Vec3 axis_y{};
        Vec3 axis_z{};
        ::ID::Math::Detail::obb3_axes(obb, axis_x, axis_y, axis_z);

        const Vec3 offset = point - obb.center;
        const float local_x = offset.dot(axis_x);
        const float local_y = offset.dot(axis_y);
        const float local_z = offset.dot(axis_z);
        if (abs(local_x) <= obb.half_extent[0]
            && abs(local_y) <= obb.half_extent[1]
            && abs(local_z) <= obb.half_extent[2])
        {
            return 0.0f;
        }
        const float clamped_x = clamp(local_x, -obb.half_extent[0], obb.half_extent[0]);
        const float clamped_y = clamp(local_y, -obb.half_extent[1], obb.half_extent[1]);
        const float clamped_z = clamp(local_z, -obb.half_extent[2], obb.half_extent[2]);
        const Position nearest = obb.center + axis_x * clamped_x + axis_y * clamped_y + axis_z * clamped_z;
        return (point - nearest).length_squared();
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        return sqrt(distance_squared(obb, point));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if (!std::is_constant_evaluated())
        {
            if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
            {
                return ::ID::Math::Detail::obb3_contains_point_axes_simd(obb, point);
            }
            else
            {
                return ::ID::Math::Detail::obb3_contains_point_orientation_simd(obb, point);
            }
        }
#endif
        // 标量直线路径（`ID_MATH_NO_SIMD` 与常量求值）：有限性、退化判据与 `scale` 归约合成一趟
        return ::ID::Math::Detail::obb3_contains_point_scalar(obb, point);
    }

    template <OBBDataStructure OuterDataStructure, OBBDataStructure InnerDataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<OuterDataStructure>& outer, const OBB<InnerDataStructure>& inner) noexcept
    {
        if (is_degenerate(outer) || is_degenerate(inner))
        {
            return false;
        }

        Vec3 outer_axis_x{};
        Vec3 outer_axis_y{};
        Vec3 outer_axis_z{};
        ::ID::Math::Detail::obb3_axes(outer, outer_axis_x, outer_axis_y, outer_axis_z);
        Vec3 inner_axis_x{};
        Vec3 inner_axis_y{};
        Vec3 inner_axis_z{};
        ::ID::Math::Detail::obb3_axes(inner, inner_axis_x, inner_axis_y, inner_axis_z);

        const float scale_outer = ::ID::Math::Detail::obb3_scale(outer);
        const float scale_inner = ::ID::Math::Detail::obb3_scale(inner);
        const float tolerance = geometry_tolerance(scale_outer > scale_inner ? scale_outer : scale_inner);
        const Vec3 center_offset = inner.center - outer.center;

        const Vec3* outer_axes[3]{ &outer_axis_x, &outer_axis_y, &outer_axis_z };
        const float inner_half[3]{ inner.half_extent[0], inner.half_extent[1], inner.half_extent[2] };
        for (std::size_t i = 0; i < 3; ++i)
        {
            const Vec3& outer_axis = *outer_axes[i];
            const float center_projection = abs(center_offset.dot(outer_axis));
            const float inner_projection = inner_half[0] * abs(inner_axis_x.dot(outer_axis))
                                         + inner_half[1] * abs(inner_axis_y.dot(outer_axis))
                                         + inner_half[2] * abs(inner_axis_z.dot(outer_axis));
            if (!::ID::Math::Detail::less_equal(center_projection + inner_projection, outer.half_extent[i] + tolerance))
            {
                return false;
            }
        }
        return true;
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr OBB<OBBDataStructure::CenterAndAxes> transformed(const Matrix<float, 4, 4>& matrix, const OBB<DataStructure>& obb) noexcept
    {
        if (!is_affine(matrix) || is_degenerate(obb))
        {
            return ::ID::Math::Detail::obb3_nan_axes_obb();
        }

        Vec3 axis_x{};
        Vec3 axis_y{};
        Vec3 axis_z{};
        ::ID::Math::Detail::obb3_axes(obb, axis_x, axis_y, axis_z);

        Position new_center{};
        if (!transform_point(matrix, obb.center, new_center) || !::ID::Math::Detail::geo_all_finite(new_center))
        {
            return ::ID::Math::Detail::obb3_nan_axes_obb();
        }
        const Vec3 transformed_x = transform_direction(matrix, axis_x);
        const Vec3 transformed_y = transform_direction(matrix, axis_y);
        const Vec3 transformed_z = transform_direction(matrix, axis_z);
        if (!::ID::Math::Detail::geo_all_finite(transformed_x, transformed_y, transformed_z))
        {
            return ::ID::Math::Detail::obb3_nan_axes_obb();
        }
        const float length_sq_x = transformed_x.length_squared();
        const float length_sq_y = transformed_y.length_squared();
        const float length_sq_z = transformed_z.length_squared();
        if (!::ID::Math::Detail::geo_all_finite(length_sq_x, length_sq_y, length_sq_z)
            || !(length_sq_x > 0.0f) || !(length_sq_y > 0.0f) || !(length_sq_z > 0.0f))
        {
            return ::ID::Math::Detail::obb3_nan_axes_obb();
        }
        const float length_x = sqrt(length_sq_x);
        const float length_y = sqrt(length_sq_y);
        const float length_z = sqrt(length_sq_z);
        const Vec3 unit_x = transformed_x * (1.0f / length_x);
        const Vec3 unit_y = transformed_y * (1.0f / length_y);
        Vec3 unit_z = transformed_z * (1.0f / length_z);
        if (!::ID::Math::Detail::less_equal(abs(unit_x.dot(unit_y)), kGeometryRelativeEpsilon)
            || !::ID::Math::Detail::less_equal(abs(unit_x.dot(unit_z)), kGeometryRelativeEpsilon)
            || !::ID::Math::Detail::less_equal(abs(unit_y.dot(unit_z)), kGeometryRelativeEpsilon))
        {
            return ::ID::Math::Detail::obb3_nan_axes_obb();
        }
        // 镜像（负行列式）时翻转一个轴，保持右手基；OBB 关于中心对称，几何集合不变
        const float handedness = unit_x.dot(unit_y.cross(unit_z));
        if (::ID::Math::Detail::less(handedness, 0.0f))
        {
            unit_z = -unit_z;
        }
        return OBBCenterAxes{ new_center, unit_x, unit_y, unit_z,
                              Vec3{ obb.half_extent[0] * length_x,
                                    obb.half_extent[1] * length_y,
                                    obb.half_extent[2] * length_z } };
    }
} // namespace ID::Math::Geometry3D

namespace ID::Math::Detail
{
    static_assert(
        GeoCalcChecker<Geometry2D::OBBDataStructure, Geometry2D::OBB,
                       Geometry2D::OBBDataStructure::CenterAndAxes,
                       Geometry2D::OBBDataStructure::CenterAndXAxis>(),
        "Geometry2D::OBB 的 convert_structure 未实现全部有向组合");

    static_assert(
        GeoCalcChecker<Geometry3D::OBBDataStructure, Geometry3D::OBB,
                       Geometry3D::OBBDataStructure::CenterAndAxes,
                       Geometry3D::OBBDataStructure::CenterHalfExtentOrientation>(),
        "Geometry3D::OBB 的 convert_structure 未实现全部有向组合");
} // namespace ID::Math::Detail
