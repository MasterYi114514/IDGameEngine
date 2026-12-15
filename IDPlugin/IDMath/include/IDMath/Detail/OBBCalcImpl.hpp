#pragma once

/**
 *  `OBB` 的 `convert_structure` 特化、内部辅助函数与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化与定义。
 *  - 二维：局部 Y 轴由 `axis_x` 逆时针 90° 得到，与 `Geometry/2D/OBB.hpp` 的约定一致；
 *  - 三维：朝向四元数与 `Quat::rotate` / `to_matrix3` 一致——`axis_i = orientation.rotate(e_i)`，
 *    反向由三轴（旋转矩阵的三列）经 `Detail::obb_orientation_from_axes` 还原。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方与半尺寸非负，
 *  边界包含用 `geometry_tolerance(scale)`。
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

#include "IDMath/Detail/ScalarMath.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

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

    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec2` / `Vec3` / `Position`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     *  @note 各 `XxxCalcImpl.hpp` 各自持有一份：不新建 `Detail/` 实现头，公开头之间也不互相依赖
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float obb_calc_scale(const ValueTypes&... values) noexcept
    {
        float scale = 0.0f;
        const auto accumulate = [&scale](const auto& value) constexpr noexcept
        {
            using PlainType = std::remove_cvref_t<decltype(value)>;
            if constexpr (std::is_arithmetic_v<PlainType>)
            {
                const float magnitude = abs(static_cast<float>(value));
                if (magnitude > scale)
                {
                    scale = magnitude;
                }
            }
            else
            {
                for (std::size_t i = 0; i < PlainType::kDimension; ++i)
                {
                    const float magnitude = abs(static_cast<float>(value[i]));
                    if (magnitude > scale)
                    {
                        scale = magnitude;
                    }
                }
            }
        };
        (accumulate(values), ...);
        return scale;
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

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const OBB<DataStructure>& obb) noexcept
    {
        if (!(obb.half_extent[0] >= 0.0f) || !(obb.half_extent[1] >= 0.0f))
        {
            return true;
        }

        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            return !(obb.axis_x.length_squared() > kGeometryZeroToleranceSquared)
                || !(obb.axis_y.length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            // CenterAndXAxis：局部 Y 轴由 ccw(axis_x) 得到，与 axis_x 等长，判 axis_x 即可
            return !(obb.axis_x.length_squared() > kGeometryZeroToleranceSquared);
        }
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const OBB<DataStructure>& obb) noexcept
    {
        Vec2 axis_x{};
        Vec2 axis_y{};
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            axis_x = obb.axis_x;
            axis_y = obb.axis_y;
        }
        else
        {
            axis_x = obb.axis_x;
            axis_y = ::ID::Math::Detail::obb_ccw_perpendicular(obb.axis_x);
        }

        Vec2 radius{};
        for (std::size_t i = 0; i < 2; ++i)
        {
            radius[i] = abs(axis_x[i]) * obb.half_extent[0] + abs(axis_y[i]) * obb.half_extent[1];
        }

        return AABB<AABBDataStructure::MinMax>{ obb.center - radius, obb.center + radius };
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        if (is_degenerate(obb))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        Vec2 axis_x{};
        Vec2 axis_y{};
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            axis_x = obb.axis_x;
            axis_y = obb.axis_y;
        }
        else
        {
            axis_x = obb.axis_x;
            axis_y = ::ID::Math::Detail::obb_ccw_perpendicular(obb.axis_x);
        }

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
        // 退化包围盒由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(obb, point)).length_squared();
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        return sqrt(distance_squared(obb, point));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        float scale = 0.0f;
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            scale = ::ID::Math::Detail::obb_calc_scale(obb.center, obb.axis_x, obb.axis_y, obb.half_extent, point);
        }
        else
        {
            // CenterAndXAxis：派生出的局部 Y 轴分量与 axis_x 等幅，不重复计入
            scale = ::ID::Math::Detail::obb_calc_scale(obb.center, obb.axis_x, obb.half_extent, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return distance_squared(obb, point) <= tolerance * tolerance;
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
        if (!(obb.half_extent[0] >= 0.0f) || !(obb.half_extent[1] >= 0.0f) || !(obb.half_extent[2] >= 0.0f))
        {
            return true;
        }

        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            return !(obb.axis_x.length_squared() > kGeometryZeroToleranceSquared)
                || !(obb.axis_y.length_squared() > kGeometryZeroToleranceSquared)
                || !(obb.axis_z.length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            return !(obb.orientation.length_squared() > kGeometryZeroToleranceSquared);
        }
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const OBB<DataStructure>& obb) noexcept
    {
        Vec3 axis_x{};
        Vec3 axis_y{};
        Vec3 axis_z{};
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            axis_x = obb.axis_x;
            axis_y = obb.axis_y;
            axis_z = obb.axis_z;
        }
        else
        {
            const OBBCenterAxes axes = convert_structure<DataStructure, OBBDataStructure::CenterAndAxes>(obb);
            axis_x = axes.axis_x;
            axis_y = axes.axis_y;
            axis_z = axes.axis_z;
        }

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
    ID_FORCEINLINE constexpr Position closest_point(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        if (is_degenerate(obb))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        Vec3 axis_x{};
        Vec3 axis_y{};
        Vec3 axis_z{};
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            axis_x = obb.axis_x;
            axis_y = obb.axis_y;
            axis_z = obb.axis_z;
        }
        else
        {
            const OBBCenterAxes axes = convert_structure<DataStructure, OBBDataStructure::CenterAndAxes>(obb);
            axis_x = axes.axis_x;
            axis_y = axes.axis_y;
            axis_z = axes.axis_z;
        }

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
        // 退化包围盒由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(obb, point)).length_squared();
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        return sqrt(distance_squared(obb, point));
    }

    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const OBB<DataStructure>& obb, const Position& point) noexcept
    {
        float scale = 0.0f;
        if constexpr (DataStructure == OBBDataStructure::CenterAndAxes)
        {
            scale = ::ID::Math::Detail::obb_calc_scale(obb.center, obb.axis_x, obb.axis_y, obb.axis_z, obb.half_extent, point);
        }
        else
        {
            scale = ::ID::Math::Detail::obb_calc_scale(obb.center,
                                           obb.orientation.x(), obb.orientation.y(), obb.orientation.z(), obb.orientation.w(),
                                           obb.half_extent, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return distance_squared(obb, point) <= tolerance * tolerance;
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
