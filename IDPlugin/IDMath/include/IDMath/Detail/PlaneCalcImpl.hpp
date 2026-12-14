#pragma once

/**
 *  `Plane` 的 `convert_structure` 特化（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  平面方程固定为 `dot(normal, x) + offset == 0`（`x` 是空间点坐标）：
 *  - `PointAndNormal → NormalAndOffset`：`offset = −dot(normal, point)`；
 *  - `NormalAndOffset → PointAndNormal`：取法向上离原点最近的点
 *    `point = normal * (−offset / dot(normal, normal))`，`normal` 正负与长度原样保留。
 *
 *  `normal` 为零向量属退化输入：第二式按浮点语义产生 NaN 分量（数据层没有失败通道）。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/PlaneCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Calculation/Geometry/PlaneCalc.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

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
