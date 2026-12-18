#pragma once

/**
 *  `Line` 的 `convert_structure` 特化与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化与定义。
 *  二维的垂直关系与 `Geometry/2D/Line.hpp` 的约定一致：逆时针 90° 得到法向，
 *  顺时针 90° 由法向还原方向。
 *
 *  D6 语义：退化（零方向 / 非有限分量）或非有限输入统一走失败通道——`contains` 返回 `false`，
 *  其余数值 / 图元查询返回 NaN 分量。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/LineCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Line.hpp"
#include "IDMath/Geometry/3D/Line.hpp"
#include "IDMath/Calculation/Geometry/LineCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

#include <limits>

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

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Line<DataStructure>& line) noexcept
    {
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            if (!::ID::Math::Detail::geo_all_finite(line.first, line.second))
            {
                return true;
            }
            return !((line.second - line.first).length_squared() > kGeometryZeroToleranceSquared);
        }
        else if constexpr (DataStructure == LineDataStructure::PointAndDirection)
        {
            if (!::ID::Math::Detail::geo_all_finite(line.point, line.direction))
            {
                return true;
            }
            return !(line.direction.length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            // PointAndNormal：法向与方向等长，判法向即可
            if (!::ID::Math::Detail::geo_all_finite(line.point, line.normal))
            {
                return true;
            }
            return !(line.normal.length_squared() > kGeometryZeroToleranceSquared);
        }
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position origin_of(const Line<DataStructure>& line) noexcept
    {
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            return line.first;
        }
        else
        {
            return line.point;
        }
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 direction_of(const Line<DataStructure>& line) noexcept
    {
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            return line.second - line.first;
        }
        else if constexpr (DataStructure == LineDataStructure::PointAndDirection)
        {
            return line.direction;
        }
        else
        {
            return ::ID::Math::Detail::line_cw_perpendicular(line.normal);
        }
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position point_at(const Line<DataStructure>& line, float t) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_value_is_finite(t))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        return origin_of(line) + direction_of(line) * t;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float parameter_of(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Vec2 direction = direction_of(line);
        return (point - origin_of(line)).dot(direction) / direction.dot(direction);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        const Position origin = origin_of(line);
        const Vec2 direction = direction_of(line);
        const float t = (point - origin).dot(direction) / direction.dot(direction);
        return origin + direction * t;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Position origin = origin_of(line);
        const Vec2 direction = direction_of(line);
        const float t = (point - origin).dot(direction) / direction.dot(direction);
        const Position nearest = origin + direction * t;
        return (point - nearest).length_squared();
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Position& point) noexcept
    {
        return sqrt(distance_squared(line, point));
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        // 一次校验后直接算最近点距离平方，避免 contains→distance_squared→closest_point 的重复退化判定
        const Position origin = origin_of(line);
        const Vec2 direction = direction_of(line);
        const float t = (point - origin).dot(direction) / direction.dot(direction);
        const Position nearest = origin + direction * t;
        const float distance_sq = (point - nearest).length_squared();

        float scale = 0.0f;
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            scale = ::ID::Math::Detail::geo_calc_scale(line.first, line.second, point);
        }
        else if constexpr (DataStructure == LineDataStructure::PointAndDirection)
        {
            scale = ::ID::Math::Detail::geo_calc_scale(line.point, line.direction, point);
        }
        else
        {
            scale = ::ID::Math::Detail::geo_calc_scale(line.point, line.normal, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float signed_distance(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Vec2 direction = direction_of(line);
        const Vec2 offset = point - origin_of(line);
        // 二维叉积标量 cross(d, offset) = d.x * offset.y - d.y * offset.x，正值在方向左侧
        const float cross_value = direction[0] * offset[1] - direction[1] * offset[0];
        return cross_value / sqrt(direction.length_squared());
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 left_normal(const Line<DataStructure>& line) noexcept
    {
        if (is_degenerate(line))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec2{ nan_value, nan_value };
        }
        const Vec2 direction = direction_of(line);
        const float inverse_length = 1.0f / sqrt(direction.length_squared());
        return Vec2{ -direction[1] * inverse_length, direction[0] * inverse_length };
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr PlaneSide side_of(const Line<DataStructure>& line, const Position& point, float tolerance) noexcept
    {
        const float signed_value = signed_distance(line, point);
        if (::ID::Math::Detail::less(tolerance, signed_value))
        {
            return PlaneSide::Positive;
        }
        if (::ID::Math::Detail::less(signed_value, -tolerance))
        {
            return PlaneSide::Negative;
        }
        return PlaneSide::OnPlane;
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
            if (!::ID::Math::Detail::geo_all_finite(line.first, line.second))
            {
                return true;
            }
            return !((line.second - line.first).length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            if (!::ID::Math::Detail::geo_all_finite(line.point, line.direction))
            {
                return true;
            }
            return !(line.direction.length_squared() > kGeometryZeroToleranceSquared);
        }
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position origin_of(const Line<DataStructure>& line) noexcept
    {
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            return line.first;
        }
        else
        {
            return line.point;
        }
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 direction_of(const Line<DataStructure>& line) noexcept
    {
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            return line.second - line.first;
        }
        else
        {
            return line.direction;
        }
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position point_at(const Line<DataStructure>& line, float t) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_value_is_finite(t))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }
        return origin_of(line) + direction_of(line) * t;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float parameter_of(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Vec3 direction = direction_of(line);
        return (point - origin_of(line)).dot(direction) / direction.dot(direction);
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }
        const Position origin = origin_of(line);
        const Vec3 direction = direction_of(line);
        const float t = (point - origin).dot(direction) / direction.dot(direction);
        return origin + direction * t;
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Position origin = origin_of(line);
        const Vec3 direction = direction_of(line);
        const float t = (point - origin).dot(direction) / direction.dot(direction);
        const Position nearest = origin + direction * t;
        return (point - nearest).length_squared();
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Position& point) noexcept
    {
        return sqrt(distance_squared(line, point));
    }

    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Line<DataStructure>& line, const Position& point) noexcept
    {
        if (is_degenerate(line) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        const Position origin = origin_of(line);
        const Vec3 direction = direction_of(line);
        const float t = (point - origin).dot(direction) / direction.dot(direction);
        const Position nearest = origin + direction * t;
        const float distance_sq = (point - nearest).length_squared();

        float scale = 0.0f;
        if constexpr (DataStructure == LineDataStructure::TwoPoints)
        {
            scale = ::ID::Math::Detail::geo_calc_scale(line.first, line.second, point);
        }
        else
        {
            scale = ::ID::Math::Detail::geo_calc_scale(line.point, line.direction, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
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
