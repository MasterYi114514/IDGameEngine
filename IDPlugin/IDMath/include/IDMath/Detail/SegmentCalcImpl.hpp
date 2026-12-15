#pragma once

/**
 *  `Segment` 的 `convert_structure` 特化与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化与定义。
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据用零容差平方，边界包含用 `geometry_tolerance(scale)`。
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
#include "IDMath/Detail/GeoCalcChecker.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Detail
{
    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec2` / `Vec3` / `Position`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     *  @note 各 `XxxCalcImpl.hpp` 各自持有一份：不新建 `Detail/` 实现头，公开头之间也不互相依赖
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float segment_calc_scale(const ValueTypes&... values) noexcept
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
            return !((segment.end - segment.start).length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            return !(segment.direction.length_squared() > kGeometryZeroToleranceSquared);
        }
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
        if (is_degenerate(segment))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        Vec2 direction{};
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            direction = segment.end - segment.start;
        }
        else
        {
            direction = segment.direction;
        }

        const float t = clamp((point - segment.start).dot(direction) / direction.dot(direction), 0.0f, 1.0f);
        return segment.start + direction * t;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        // 退化线段由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(segment, point)).length_squared();
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        return sqrt(distance_squared(segment, point));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        float scale = 0.0f;
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            scale = ::ID::Math::Detail::segment_calc_scale(segment.start, segment.end, point);
        }
        else
        {
            scale = ::ID::Math::Detail::segment_calc_scale(segment.start, segment.direction, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return distance_squared(segment, point) <= tolerance * tolerance;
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
            return !((segment.end - segment.start).length_squared() > kGeometryZeroToleranceSquared);
        }
        else
        {
            return !(segment.direction.length_squared() > kGeometryZeroToleranceSquared);
        }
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
        if (is_degenerate(segment))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        Vec3 direction{};
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            direction = segment.end - segment.start;
        }
        else
        {
            direction = segment.direction;
        }

        const float t = clamp((point - segment.start).dot(direction) / direction.dot(direction), 0.0f, 1.0f);
        return segment.start + direction * t;
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        // 退化线段由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(segment, point)).length_squared();
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        return sqrt(distance_squared(segment, point));
    }

    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const Segment<DataStructure>& segment, const Position& point) noexcept
    {
        float scale = 0.0f;
        if constexpr (DataStructure == SegmentDataStructure::TwoPoints)
        {
            scale = ::ID::Math::Detail::segment_calc_scale(segment.start, segment.end, point);
        }
        else
        {
            scale = ::ID::Math::Detail::segment_calc_scale(segment.start, segment.direction, point);
        }

        const float tolerance = geometry_tolerance(scale);
        return distance_squared(segment, point) <= tolerance * tolerance;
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
