#pragma once

/**
 *  `OBB` 的 `convert_structure` 特化与内部辅助函数（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化。
 *  - 二维：局部 Y 轴由 `axis_x` 逆时针 90° 得到，与 `Geometry/2D/OBB.hpp` 的约定一致；
 *  - 三维：朝向四元数与 `Quat::rotate` / `to_matrix3` 一致——`axis_i = orientation.rotate(e_i)`，
 *    反向由三轴（旋转矩阵的三列）经 `Detail::obb_orientation_from_axes` 还原。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/OBBCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/OBB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Calculation/Geometry/OBBCalc.hpp"

#include "IDMath/Detail/ScalarMath.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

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
