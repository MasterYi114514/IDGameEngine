#pragma once

/**
 *  `Plane` 的 `convert_structure` 特化与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  平面方程固定为 `dot(normal, x) + offset == 0`（`x` 是空间点坐标）：
 *  - `PointAndNormal → NormalAndOffset`：`offset = −dot(normal, point)`；
 *  - `NormalAndOffset → PointAndNormal`：取法向上离原点最近的点
 *    `point = normal * (−offset / dot(normal, normal))`，`normal` 正负与长度原样保留。
 *
 *  `normal` 为零向量属退化输入：第二式按浮点语义产生 NaN 分量（数据层没有失败通道）。
 *  图元运算对退化平面统一返回失败通道（`contains` 为 `false`，其余为 NaN）。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方，边界包含用 `geometry_tolerance(scale)`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/PlaneCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Calculation/Geometry/PlaneCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Detail
{
    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec3` / `Position`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     *  @note 各 `XxxCalcImpl.hpp` 各自持有一份：不新建 `Detail/` 实现头，公开头之间也不互相依赖
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float plane_calc_scale(const ValueTypes&... values) noexcept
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

namespace ID::Math::Geometry3D
{
    using PlanePN = Plane<PlaneDataStructure::PointAndNormal>;
    using PlaneNO = Plane<PlaneDataStructure::NormalAndOffset>;

    template <>
    ID_FORCEINLINE constexpr PlaneNO convert_structure<PlaneDataStructure::PointAndNormal, PlaneDataStructure::NormalAndOffset>(const PlanePN& plane) noexcept
    {
        return PlaneNO{ plane.normal, -plane.normal.dot(plane.point) };
    }

    template <>
    ID_FORCEINLINE constexpr PlanePN convert_structure<PlaneDataStructure::NormalAndOffset, PlaneDataStructure::PointAndNormal>(const PlaneNO& plane) noexcept
    {
        // 只有零法向量会让 dot(normal, normal) 为 0，此时按 IEEE754 得到 ±inf / NaN，
        // 与 `Vector::normalized()` 对退化输入的口径一致：不设失败通道，调用方保证非零
        const float scale = -plane.offset / plane.normal.dot(plane.normal);
        return PlanePN{ Position{ plane.normal * scale }, plane.normal };
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Plane<DataStructure>& plane) noexcept
    {
        return !(plane.normal.length_squared() > kGeometryZeroToleranceSquared);
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        if (is_degenerate(plane))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        float signed_term = 0.0f;
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            signed_term = plane.normal.dot(point - plane.point);
        }
        else
        {
            // 等价于先按 convert_structure 转 PointAndNormal 再取正交投影，但省去一次点构造与除法
            signed_term = plane.normal.dot(point) + plane.offset;
        }

        return point - plane.normal * (signed_term / plane.normal.dot(plane.normal));
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        if (is_degenerate(plane))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        float signed_term = 0.0f;
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            signed_term = plane.normal.dot(point - plane.point);
        }
        else
        {
            signed_term = plane.normal.dot(point) + plane.offset;
        }

        return (signed_term * signed_term) / plane.normal.dot(plane.normal);
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        return sqrt(distance_squared(plane, point));
    }

    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Plane<DataStructure>& plane, const Position& point) noexcept
    {
        float scale = 0.0f;
        if constexpr (DataStructure == PlaneDataStructure::PointAndNormal)
        {
            scale = ::ID::Math::Detail::plane_calc_scale(plane.normal, plane.point, point);
        }
        else
        {
            scale = ::ID::Math::Detail::plane_calc_scale(plane.normal, plane.offset, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return distance_squared(plane, point) <= tolerance * tolerance;
    }
} // namespace ID::Math::Geometry3D

namespace ID::Math::Detail
{
    /**
     *  @brief `Plane<NormalAndOffset>` 的探针样本
     *  @return 法向量为 (0, 0, 1)、偏移为 0 的平面
     *  @note 零法向量在本图元里是退化输入，拿值初始化的 `PlaneNO{}` 去常量求值
     *        `NormalAndOffset → PointAndNormal` 会做 0/0 而求值失败（`Geometry/3D/Plane.hpp` 已声明
     *        那是退化输入而非实现缺陷），因此这里给出满足前置条件的样本。
     */
    template <>
    consteval Geometry3D::PlaneNO geo_check_probe<Geometry3D::PlaneNO>() noexcept
    {
        return Geometry3D::PlaneNO{ Vec3{ 0.0f, 0.0f, 1.0f }, 0.0f };
    }

    static_assert(
        GeoCalcChecker<Geometry3D::PlaneDataStructure, Geometry3D::Plane,
                       Geometry3D::PlaneDataStructure::PointAndNormal,
                       Geometry3D::PlaneDataStructure::NormalAndOffset>(),
        "Geometry3D::Plane 的 convert_structure 未实现全部有向组合");
} // namespace ID::Math::Detail
