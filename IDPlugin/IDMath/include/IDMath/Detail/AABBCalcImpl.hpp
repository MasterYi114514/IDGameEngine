#pragma once

/**
 *  `AABB` 的 `convert_structure` 特化与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化与定义。
 *  轴对齐是表示本身的前提：`half_extent` 就是逐轴半尺寸，因此两式都只是逐分量换算。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据按 `min <= max` 逐轴判定，
 *  边界包含用 `geometry_tolerance(scale)`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/AABBCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Calculation/Geometry/AABBCalc.hpp"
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
    ID_FORCEINLINE constexpr float aabb_calc_scale(const ValueTypes&... values) noexcept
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

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const AABB<DataStructure>& box) noexcept
    {
        if constexpr (DataStructure == AABBDataStructure::MinMax)
        {
            return !(box.min[0] <= box.max[0]) || !(box.min[1] <= box.max[1]);
        }
        else
        {
            const AABBMinMax minmax = convert_structure<DataStructure, AABBDataStructure::MinMax>(box);
            return !(minmax.min[0] <= minmax.max[0]) || !(minmax.min[1] <= minmax.max[1]);
        }
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const AABB<DataStructure>& box) noexcept
    {
        if constexpr (DataStructure == AABBDataStructure::MinMax)
        {
            return box;
        }
        else
        {
            return convert_structure<DataStructure, AABBDataStructure::MinMax>(box);
        }
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        if (is_degenerate(box))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value };
        }

        const AABBMinMax minmax = bounds_of(box);
        return Position{ clamp(point.x(), minmax.min.x(), minmax.max.x()),
                         clamp(point.y(), minmax.min.y(), minmax.max.y()) };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        // 退化包围盒由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(box, point)).length_squared();
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        return sqrt(distance_squared(box, point));
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        const float tolerance = geometry_tolerance(::ID::Math::Detail::aabb_calc_scale(minmax.min, minmax.max, point));
        return distance_squared(box, point) <= tolerance * tolerance;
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

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const AABB<DataStructure>& box) noexcept
    {
        if constexpr (DataStructure == AABBDataStructure::MinMax)
        {
            return !(box.min[0] <= box.max[0]) || !(box.min[1] <= box.max[1]) || !(box.min[2] <= box.max[2]);
        }
        else
        {
            const AABBMinMax minmax = convert_structure<DataStructure, AABBDataStructure::MinMax>(box);
            return !(minmax.min[0] <= minmax.max[0]) || !(minmax.min[1] <= minmax.max[1]) || !(minmax.min[2] <= minmax.max[2]);
        }
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> bounds_of(const AABB<DataStructure>& box) noexcept
    {
        if constexpr (DataStructure == AABBDataStructure::MinMax)
        {
            return box;
        }
        else
        {
            return convert_structure<DataStructure, AABBDataStructure::MinMax>(box);
        }
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        if (is_degenerate(box))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Position{ nan_value, nan_value, nan_value };
        }

        const AABBMinMax minmax = bounds_of(box);
        return Position{ clamp(point.x(), minmax.min.x(), minmax.max.x()),
                         clamp(point.y(), minmax.min.y(), minmax.max.y()),
                         clamp(point.z(), minmax.min.z(), minmax.max.z()) };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        // 退化包围盒由 closest_point 的 NaN 分量传播出 NaN，不额外分支
        return (point - closest_point(box, point)).length_squared();
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        return sqrt(distance_squared(box, point));
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        const float tolerance = geometry_tolerance(::ID::Math::Detail::aabb_calc_scale(minmax.min, minmax.max, point));
        return distance_squared(box, point) <= tolerance * tolerance;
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
