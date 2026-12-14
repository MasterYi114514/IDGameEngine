#pragma once

#include <cstdint>

#include "Position.hpp"

namespace ID::Math::Geometry2D
{
    enum class SegmentDataStructure : std::uint8_t
    {
        TwoPoints,              // 由两点表示的线段
        PointAndVector,         // 由起点 + 方向向量表示的线段
    };

    template <SegmentDataStructure DataStructure>
    struct Segment;

    template <>
    struct Segment<SegmentDataStructure::TwoPoints>
    {
        Position start;
        Position end;
    };

    template <>
    struct Segment<SegmentDataStructure::PointAndVector>
    {
        Position start;
        Vec2 direction;
    };
} // namespace ID::Math::Geometry2D