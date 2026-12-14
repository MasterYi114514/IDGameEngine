#pragma once

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Calculation/Geometry/SegmentCalc.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

namespace ID::Math::Geometry2D
{
    using Segment2P = Segment<SegmentDataStructure::TwoPoints>;
    using SegmentPV = Segment<SegmentDataStructure::PointAndVector>;

    template <>
    ID_FORCEINLINE constexpr SegmentPV convert_structure<SegmentDataStructure::TwoPoints, SegmentDataStructure::PointAndVector>(const Segment2P& segment) noexcept
    {
        return SegmentPV{ segment.start, segment.end - segment.start };
    }

    template <>
    ID_FORCEINLINE constexpr Segment2P convert_structure<SegmentDataStructure::PointAndVector, SegmentDataStructure::TwoPoints>(const SegmentPV& segment) noexcept
    {
        return Segment2P{ segment.start, segment.start + segment.direction };
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    using Segment2P = Segment<SegmentDataStructure::TwoPoints>;
    using SegmentPV = Segment<SegmentDataStructure::PointAndVector>;

    template <>
    ID_FORCEINLINE constexpr SegmentPV convert_structure<SegmentDataStructure::TwoPoints, SegmentDataStructure::PointAndVector>(const Segment2P& segment) noexcept
    {
        return SegmentPV{ segment.start, segment.end - segment.start };
    }

    template <>
    ID_FORCEINLINE constexpr Segment2P convert_structure<SegmentDataStructure::PointAndVector, SegmentDataStructure::TwoPoints>(const SegmentPV& segment) noexcept
    {
        return Segment2P{ segment.start, segment.start + segment.direction };
    }
} // namespace ID::Math::Geometry3D

namespace ID::Math::Detail
{
    static_assert(
        GeoCalcChecker<Geometry2D::SegmentDataStructure, Geometry2D::Segment,
                       Geometry2D::SegmentDataStructure::TwoPoints,
                       Geometry2D::SegmentDataStructure::PointAndVector>(),
        "Geometry2D::Segment 的 convert_structure 未实现全部有向组合");

    static_assert(
        GeoCalcChecker<Geometry3D::SegmentDataStructure, Geometry3D::Segment,
                       Geometry3D::SegmentDataStructure::TwoPoints,
                       Geometry3D::SegmentDataStructure::PointAndVector>(),
        "Geometry3D::Segment 的 convert_structure 未实现全部有向组合");
} // namespace ID::Math::Detail