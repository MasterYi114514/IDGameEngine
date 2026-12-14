#pragma once

/**
 *  `Line` 的 `convert_structure` 特化（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化。
 *  二维的垂直关系与 `Geometry/2D/Line.hpp` 的约定一致：逆时针 90° 得到法向，
 *  顺时针 90° 由法向还原方向。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/LineCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Line.hpp"
#include "IDMath/Geometry/3D/Line.hpp"
#include "IDMath/Calculation/Geometry/LineCalc.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

namespace ID::Math::Detail
{
    // 二维逆时针 90°：(x, y) → (−y, x)。方向 → 法向走这里
    ID_FORCEINLINE constexpr Vec2 line_ccw_perpendicular(const Vec2& value) noexcept
    {
        return Vec2{ -value[1], value[0] };
    }

    // 二维顺时针 90°：(x, y) → (y, −x)。法向 → 方向走这里
    ID_FORCEINLINE constexpr Vec2 line_cw_perpendicular(const Vec2& value) noexcept
    {
        return Vec2{ value[1], -value[0] };
    }
} // namespace ID::Math::Detail

namespace ID::Math::Geometry2D
{
    using Line2P = Line<LineDataStructure::TwoPoints>;
    using LinePV = Line<LineDataStructure::PointAndDirection>;
    using LinePN = Line<LineDataStructure::PointAndNormal>;

    template <>
    ID_FORCEINLINE constexpr LinePV convert_structure<LineDataStructure::TwoPoints, LineDataStructure::PointAndDirection>(const Line2P& line) noexcept
    {
        return LinePV{ line.first, line.second - line.first };
    }

    template <>
    ID_FORCEINLINE constexpr LinePN convert_structure<LineDataStructure::TwoPoints, LineDataStructure::PointAndNormal>(const Line2P& line) noexcept
    {
        return LinePN{ line.first, ::ID::Math::Detail::line_ccw_perpendicular(line.second - line.first) };
    }

    template <>
    ID_FORCEINLINE constexpr Line2P convert_structure<LineDataStructure::PointAndDirection, LineDataStructure::TwoPoints>(const LinePV& line) noexcept
    {
        return Line2P{ line.point, line.point + line.direction };
    }

    template <>
    ID_FORCEINLINE constexpr LinePN convert_structure<LineDataStructure::PointAndDirection, LineDataStructure::PointAndNormal>(const LinePV& line) noexcept
    {
        return LinePN{ line.point, ::ID::Math::Detail::line_ccw_perpendicular(line.direction) };
    }

    template <>
    ID_FORCEINLINE constexpr Line2P convert_structure<LineDataStructure::PointAndNormal, LineDataStructure::TwoPoints>(const LinePN& line) noexcept
    {
        return Line2P{ line.point, line.point + ::ID::Math::Detail::line_cw_perpendicular(line.normal) };
    }

    template <>
    ID_FORCEINLINE constexpr LinePV convert_structure<LineDataStructure::PointAndNormal, LineDataStructure::PointAndDirection>(const LinePN& line) noexcept
    {
        return LinePV{ line.point, ::ID::Math::Detail::line_cw_perpendicular(line.normal) };
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    using Line2P = Line<LineDataStructure::TwoPoints>;
    using LinePV = Line<LineDataStructure::PointAndDirection>;

    template <>
    ID_FORCEINLINE constexpr LinePV convert_structure<LineDataStructure::TwoPoints, LineDataStructure::PointAndDirection>(const Line2P& line) noexcept
    {
        return LinePV{ line.first, line.second - line.first };
    }

    template <>
    ID_FORCEINLINE constexpr Line2P convert_structure<LineDataStructure::PointAndDirection, LineDataStructure::TwoPoints>(const LinePV& line) noexcept
    {
        return Line2P{ line.point, line.point + line.direction };
    }
} // namespace ID::Math::Geometry3D

namespace ID::Math::Detail
{
    static_assert(
        GeoCalcChecker<Geometry2D::LineDataStructure, Geometry2D::Line,
                       Geometry2D::LineDataStructure::TwoPoints,
                       Geometry2D::LineDataStructure::PointAndDirection,
                       Geometry2D::LineDataStructure::PointAndNormal>(),
        "Geometry2D::Line 的 convert_structure 未实现全部有向组合");

    static_assert(
        GeoCalcChecker<Geometry3D::LineDataStructure, Geometry3D::Line,
                       Geometry3D::LineDataStructure::TwoPoints,
                       Geometry3D::LineDataStructure::PointAndDirection>(),
        "Geometry3D::Line 的 convert_structure 未实现全部有向组合");
} // namespace ID::Math::Detail
