#pragma once

/**
 *  `Line` 的 `convert_structure` 特化与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化与定义。
 *  二维的垂直关系与 `Geometry/2D/Line.hpp` 的约定一致：逆时针 90° 得到法向，
 *  顺时针 90° 由法向还原方向。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方，边界包含用 `geometry_tolerance(scale)`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/LineCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Line.hpp"
#include "IDMath/Geometry/3D/Line.hpp"
#include "IDMath/Calculation/Geometry/LineCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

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

    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec2` / `Vec3` / `Position`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     *  @note 各 `XxxCalcImpl.hpp` 各自持有一份：不新建 `Detail/` 实现头，公开头之间也不互相依赖
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float line_calc_scale(const ValueTypes&... values) noexcept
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

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Line<DataStructure>& line) noexcept
    {
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            return !((line.second - line.first).length_squared() > kGeometryZeroToleranceSquared);
        }
        else if constexpr (DataStructure == LineDataStructure::PointAndDirection)
        {
            return !(line.direction.length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            // PointAndNormal：法向与方向等长，判法向即可
            return !(line.normal.length_squared() > kGeometryZeroToleranceSquared);
        }
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        Position origin{};
        Vec2 direction{};
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            origin = line.first;
            direction = line.second - line.first;
        }
        else if constexpr (DataStructure == LineDataStructure::PointAndDirection)
        {
            origin = line.point;
            direction = line.direction;
        }
        else
        {
            origin = line.point;
            direction = ::ID::Math::Detail::line_cw_perpendicular(line.normal);
        }

        const float t = (point - origin).dot(direction) / direction.dot(direction);
        return origin + direction * t;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Position& point) noexcept
    {
        // 退化直线由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(line, point)).length_squared();
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Position& point) noexcept
    {
        return sqrt(distance_squared(line, point));
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Line<DataStructure>& line, const Position& point) noexcept
    {
        float scale = 0.0f;
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            scale = ::ID::Math::Detail::line_calc_scale(line.first, line.second, point);
        }
        else if constexpr (DataStructure == LineDataStructure::PointAndDirection)
        {
            scale = ::ID::Math::Detail::line_calc_scale(line.point, line.direction, point);
        }
        else
        {
            scale = ::ID::Math::Detail::line_calc_scale(line.point, line.normal, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return distance_squared(line, point) <= tolerance * tolerance;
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

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Line<DataStructure>& line) noexcept
    {
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            return !((line.second - line.first).length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            return !(line.direction.length_squared() > kGeometryZeroToleranceSquared);
        }
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        Position origin{};
        Vec3 direction{};
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            origin = line.first;
            direction = line.second - line.first;
        }
        else
        {
            origin = line.point;
            direction = line.direction;
        }

        const float t = (point - origin).dot(direction) / direction.dot(direction);
        return origin + direction * t;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Position& point) noexcept
    {
        // 退化直线由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(line, point)).length_squared();
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Position& point) noexcept
    {
        return sqrt(distance_squared(line, point));
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Line<DataStructure>& line, const Position& point) noexcept
    {
        float scale = 0.0f;
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            scale = ::ID::Math::Detail::line_calc_scale(line.first, line.second, point);
        }
        else
        {
            scale = ::ID::Math::Detail::line_calc_scale(line.point, line.direction, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return distance_squared(line, point) <= tolerance * tolerance;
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
