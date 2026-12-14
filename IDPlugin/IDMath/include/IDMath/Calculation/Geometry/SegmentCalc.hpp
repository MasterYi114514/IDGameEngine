#pragma once

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"

namespace ID::Math::Geometry2D
{
    template <SegmentDataStructure From, SegmentDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Segment<To> convert_structure(const Segment<From>& segment) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <SegmentDataStructure From, SegmentDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Segment<To> convert_structure(const Segment<From>& segment) noexcept;

} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/SegmentCalcImpl.hpp"