#pragma once

/**
 *  `Segment` 的 `convert_structure` 特化与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化与定义。
 *
 *  D6 语义：退化（零方向 / 非有限分量）或非有限输入统一走失败通道——`contains` 返回 `false`，
 *  其余数值 / 图元查询返回 NaN 分量。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方与分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/SegmentCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Calculation/Geometry/SegmentCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

#include <limits>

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

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Segment<DataStructure>& segment) noexcept
    {
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            if (!::ID::Math::Detail::geo_all_finite(segment.start, segment.end))
            {
                return true;
            }
            return !((segment.end - segment.start).length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            if (!::ID::Math::Detail::geo_all_finite(segment.start, segment.direction))
            {
                return true;
            }
            return !(segment.direction.length_squared() > kGeometryZeroToleranceSquared);
        }
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position origin_of(const Segment<DataStructure>& segment) noexcept
    {
        return segment.start;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 direction_of(const Segment<DataStructure>& segment) noexcept
    {
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            return segment.end - segment.start;
        }
        else
        {
            return segment.direction;
        }
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position point_at(const Segment<DataStructure>& segment, float t) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_value_is_finite(t))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        return segment.start + direction_of(segment) * t;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float parameter_of(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Vec2 direction = direction_of(segment);
        return (point - segment.start).dot(direction) / direction.dot(direction);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float length(const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(segment))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return sqrt(direction_of(segment).length_squared());
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position midpoint(const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(segment))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }
        return segment.start + direction_of(segment) * 0.5f;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Segment<DataStructure>& segment) noexcept
    {
        Position end_point{};
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            end_point = segment.end;
        }
        else
        {
            end_point = segment.start + segment.direction;
        }

        return AABB<AABBDataStructure::MinMax>{ Position{ min(segment.start.x(), end_point.x()), min(segment.start.y(), end_point.y()) },
                                                Position{ max(segment.start.x(), end_point.x()), max(segment.start.y(), end_point.y()) } };
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        const Vec2 direction = direction_of(segment);
        const float t = clamp((point - segment.start).dot(direction) / direction.dot(direction), 0.0f, 1.0f);
        return segment.start + direction * t;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        const Vec2 direction = direction_of(segment);
        const float t = clamp((point - segment.start).dot(direction) / direction.dot(direction), 0.0f, 1.0f);
        const Position nearest = segment.start + direction * t;
        return (point - nearest).length_squared();
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        return sqrt(distance_squared(segment, point));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        const Vec2 direction = direction_of(segment);
        const float t = clamp((point - segment.start).dot(direction) / direction.dot(direction), 0.0f, 1.0f);
        const Position nearest = segment.start + direction * t;
        const float distance_sq = (point - nearest).length_squared();

        float scale = 0.0f;
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            scale = ::ID::Math::Detail::geo_calc_scale(segment.start, segment.end, point);
        }
        else
        {
            scale = ::ID::Math::Detail::geo_calc_scale(segment.start, segment.direction, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float signed_distance(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Vec2 direction = direction_of(segment);
        const Vec2 offset = point - segment.start;
        const float cross_value = direction[0] * offset[1] - direction[1] * offset[0];
        return cross_value / sqrt(direction.length_squared());
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 left_normal(const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(segment))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Vec2{ nan_value, nan_value };
        }
        const Vec2 direction = direction_of(segment);
        const float inverse_length = 1.0f / sqrt(direction.length_squared());
        return Vec2{ -direction[1] * inverse_length, direction[0] * inverse_length };
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr PlaneSide side_of(const Segment<DataStructure>& segment, const Position& point, float tolerance) noexcept
    {
        const float signed_value = signed_distance(segment, point);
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

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const Segment<DataStructure>& segment) noexcept
    {
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            if (!::ID::Math::Detail::geo_all_finite(segment.start, segment.end))
            {
                return true;
            }
            return !((segment.end - segment.start).length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            if (!::ID::Math::Detail::geo_all_finite(segment.start, segment.direction))
            {
                return true;
            }
            return !(segment.direction.length_squared() > kGeometryZeroToleranceSquared);
        }
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position origin_of(const Segment<DataStructure>& segment) noexcept
    {
        return segment.start;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 direction_of(const Segment<DataStructure>& segment) noexcept
    {
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            return segment.end - segment.start;
        }
        else
        {
            return segment.direction;
        }
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position point_at(const Segment<DataStructure>& segment, float t) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_value_is_finite(t))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }
        return segment.start + direction_of(segment) * t;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float parameter_of(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Vec3 direction = direction_of(segment);
        return (point - segment.start).dot(direction) / direction.dot(direction);
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float length(const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(segment))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return sqrt(direction_of(segment).length_squared());
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position midpoint(const Segment<DataStructure>& segment) noexcept
    {
        if (is_degenerate(segment))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }
        return segment.start + direction_of(segment) * 0.5f;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Segment<DataStructure>& segment) noexcept
    {
        Position end_point{};
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            end_point = segment.end;
        }
        else
        {
            end_point = segment.start + segment.direction;
        }

        return AABB<AABBDataStructure::MinMax>{ Position{ min(segment.start.x(), end_point.x()), min(segment.start.y(), end_point.y()), min(segment.start.z(), end_point.z()) },
                                                Position{ max(segment.start.x(), end_point.x()), max(segment.start.y(), end_point.y()), max(segment.start.z(), end_point.z()) } };
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_all_finite(point))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        const Vec3 direction = direction_of(segment);
        const float t = clamp((point - segment.start).dot(direction) / direction.dot(direction), 0.0f, 1.0f);
        return segment.start + direction * t;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }

        const Vec3 direction = direction_of(segment);
        const float t = clamp((point - segment.start).dot(direction) / direction.dot(direction), 0.0f, 1.0f);
        const Position nearest = segment.start + direction * t;
        return (point - nearest).length_squared();
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        return sqrt(distance_squared(segment, point));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        if (is_degenerate(segment) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }

        const Vec3 direction = direction_of(segment);
        const float t = clamp((point - segment.start).dot(direction) / direction.dot(direction), 0.0f, 1.0f);
        const Position nearest = segment.start + direction * t;
        const float distance_sq = (point - nearest).length_squared();

        float scale = 0.0f;
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            scale = ::ID::Math::Detail::geo_calc_scale(segment.start, segment.end, point);
        }
        else
        {
            scale = ::ID::Math::Detail::geo_calc_scale(segment.start, segment.direction, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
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
