#pragma once

/**
 *  `AABB` 的 `convert_structure` 特化（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化。
 *  轴对齐是表示本身的前提：`half_extent` 就是逐轴半尺寸，因此两式都只是逐分量换算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/AABBCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Calculation/Geometry/AABBCalc.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

namespace ID::Math::Geometry2D
{
    using AABBMinMax = AABB<AABBDataStructure::MinMax>;
    using AABBCenterHalfExtent = AABB<AABBDataStructure::CenterAndHalfExtent>;

    template <>
    ID_FORCEINLINE constexpr AABBCenterHalfExtent convert_structure<AABBDataStructure::MinMax, AABBDataStructure::CenterAndHalfExtent>(const AABBMinMax& box) noexcept
    {
        const Vec2 half_extent = (box.max - box.min) * 0.5f;
        return AABBCenterHalfExtent{ box.min + half_extent, half_extent };
    }

    template <>
    ID_FORCEINLINE constexpr AABBMinMax convert_structure<AABBDataStructure::CenterAndHalfExtent, AABBDataStructure::MinMax>(const AABBCenterHalfExtent& box) noexcept
    {
        return AABBMinMax{ box.center - box.half_extent, box.center + box.half_extent };
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    using AABBMinMax = AABB<AABBDataStructure::MinMax>;
    using AABBCenterHalfExtent = AABB<AABBDataStructure::CenterAndHalfExtent>;

    template <>
    ID_FORCEINLINE constexpr AABBCenterHalfExtent convert_structure<AABBDataStructure::MinMax, AABBDataStructure::CenterAndHalfExtent>(const AABBMinMax& box) noexcept
    {
        const Vec3 half_extent = (box.max - box.min) * 0.5f;
        return AABBCenterHalfExtent{ box.min + half_extent, half_extent };
    }

    template <>
    ID_FORCEINLINE constexpr AABBMinMax convert_structure<AABBDataStructure::CenterAndHalfExtent, AABBDataStructure::MinMax>(const AABBCenterHalfExtent& box) noexcept
    {
        return AABBMinMax{ box.center - box.half_extent, box.center + box.half_extent };
    }
} // namespace ID::Math::Geometry3D

namespace ID::Math::Detail
{
    static_assert(
        GeoCalcChecker<Geometry2D::AABBDataStructure, Geometry2D::AABB,
                       Geometry2D::AABBDataStructure::MinMax,
                       Geometry2D::AABBDataStructure::CenterAndHalfExtent>(),
        "Geometry2D::AABB 的 convert_structure 未实现全部有向组合");

    static_assert(
        GeoCalcChecker<Geometry3D::AABBDataStructure, Geometry3D::AABB,
                       Geometry3D::AABBDataStructure::MinMax,
                       Geometry3D::AABBDataStructure::CenterAndHalfExtent>(),
        "Geometry3D::AABB 的 convert_structure 未实现全部有向组合");
} // namespace ID::Math::Detail
