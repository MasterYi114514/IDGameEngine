#pragma once

/**
 *  `AABB` 的 `convert_structure` 特化与图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化与定义。
 *  轴对齐是表示本身的前提：`half_extent` 就是逐轴半尺寸，因此两式都只是逐分量换算。
 *
 *  D6 语义：退化或非有限输入统一走失败通道（`contains` 为 `false`，数值 / 图元查询为 NaN 分量）；
 *  `contains(box, point)` 与 `distance_squared` / `closest_point` 各自只做一次 `bounds_of` 换算与
 *  退化判定，不再走 `contains → distance_squared → closest_point` 的重复转换链。
 *
 *  容差口径来自 `GeometryTolerance.hpp`：退化判据按 `min <= max` 逐轴判定加分量有限性，
 *  边界包含用 `geometry_tolerance(scale)`，`scale` 由 `Detail/GeoCalcCommon.hpp` 的 `geo_calc_scale` 计算。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/AABBCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Calculation/Geometry/AABBCalc.hpp"
#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Container/MatrixCalc.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"
#include "IDMath/Detail/Simd.hpp"

#include <cstddef>
#include <limits>
#include <span>
#include <type_traits>

namespace ID::Math::Detail
{
    ID_FORCEINLINE constexpr Geometry2D::Position aabb2_nan_position() noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        return Geometry2D::Position{ nan_value, nan_value };
    }

    ID_FORCEINLINE constexpr Geometry3D::Position aabb3_nan_position() noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        return Geometry3D::Position{ nan_value, nan_value, nan_value };
    }

    ID_FORCEINLINE constexpr Vec2 aabb2_nan_vector() noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        return Vec2{ nan_value, nan_value };
    }

    ID_FORCEINLINE constexpr Vec3 aabb3_nan_vector() noexcept
    {
        const float nan_value = std::numeric_limits<float>::quiet_NaN();
        return Vec3{ nan_value, nan_value, nan_value };
    }

    ID_FORCEINLINE constexpr Geometry2D::AABB<Geometry2D::AABBDataStructure::MinMax> aabb2_nan_box() noexcept
    {
        const Geometry2D::Position nan_position = aabb2_nan_position();
        return Geometry2D::AABB<Geometry2D::AABBDataStructure::MinMax>{ nan_position, nan_position };
    }

    ID_FORCEINLINE constexpr Geometry3D::AABB<Geometry3D::AABBDataStructure::MinMax> aabb3_nan_box() noexcept
    {
        const Geometry3D::Position nan_position = aabb3_nan_position();
        return Geometry3D::AABB<Geometry3D::AABBDataStructure::MinMax>{ nan_position, nan_position };
    }

    ID_FORCEINLINE constexpr bool aabb2_minmax_is_degenerate(const Geometry2D::AABB<Geometry2D::AABBDataStructure::MinMax>& box) noexcept
    {
        const bool ordered = static_cast<bool>(less_equal(box.min[0], box.max[0])
                                                & less_equal(box.min[1], box.max[1]));
        return !static_cast<bool>(geo_all_finite(box.min, box.max) & ordered);
    }

    ID_FORCEINLINE constexpr bool aabb3_minmax_is_degenerate(const Geometry3D::AABB<Geometry3D::AABBDataStructure::MinMax>& box) noexcept
    {
        const bool ordered = static_cast<bool>(less_equal(box.min[0], box.max[0])
                                                & less_equal(box.min[1], box.max[1])
                                                & less_equal(box.min[2], box.max[2]));
        return !static_cast<bool>(geo_all_finite(box.min, box.max) & ordered);
    }

    /**
     *  @brief 3D `AABB` 点包含的标量直线路径（`ID_MATH_NO_SIMD` 与常量求值走这里）
     *  @param box 已换算到 `MinMax` 的盒（`bounds_of` 的输出）
     *  @param point 待判定点
     *  @return 与判据一致的结果：非有限 / 逆序盒或非有限点返回 `false`
     *  @note 9 个分量的绝对值各只取一次：同一组幅度既做有序性 / 有限性判定，又做 `scale` 的定点展开
     *        归约（不再出现第二遍扫描）。有限性收敛成一条判据：`scale = max(|分量|)` 有限 ⟺ 全部分量
     *        有限（NaN 由有序性判据与夹取距离的 NaN 传播拦下，±Inf 一定在 `scale` 上体现）；
     *        逐轴夹取距离写成 `max(0, max(min - p, p - max))` 的无分支形式（与三目逐位同值，
     *        运行期不再生成 3 处条件跳转，且 NaN 点分量会传到 `distance_sq` 使比较失败）
     */
    ID_FORCEINLINE constexpr bool aabb3_contains_point_scalar(const Geometry3D::AABB<Geometry3D::AABBDataStructure::MinMax>& box,
                                                             const Geometry3D::Position& point) noexcept
    {
        using ::ID::Math::Detail::geo_abs_magnitude;
        using ::ID::Math::Detail::geo_finite_tolerance;
        using ::ID::Math::Detail::geo_max_finite;
        const float limit = std::numeric_limits<float>::max();

        const float minimum_x = box.min[0];
        const float minimum_y = box.min[1];
        const float minimum_z = box.min[2];
        const float maximum_x = box.max[0];
        const float maximum_y = box.max[1];
        const float maximum_z = box.max[2];
        const float point_x = point[0];
        const float point_y = point[1];
        const float point_z = point[2];

        // 每个输入按分量做平衡比较树，再在三个输入之间取最大（与 geo_calc_scale 在有限输入上同值）
        const float scale_x = geo_max_finite(geo_max_finite(geo_abs_magnitude(minimum_x), geo_abs_magnitude(maximum_x)),
                                             geo_abs_magnitude(point_x));
        const float scale_y = geo_max_finite(geo_max_finite(geo_abs_magnitude(minimum_y), geo_abs_magnitude(maximum_y)),
                                             geo_abs_magnitude(point_y));
        const float scale_z = geo_max_finite(geo_max_finite(geo_abs_magnitude(minimum_z), geo_abs_magnitude(maximum_z)),
                                             geo_abs_magnitude(point_z));
        const float scale = geo_max_finite(geo_max_finite(scale_x, scale_y), scale_z);

        const bool usable = static_cast<bool>(
            (less_equal(minimum_x, maximum_x) & less_equal(minimum_y, maximum_y) & less_equal(minimum_z, maximum_z))
            & less_equal(scale, limit));
        if (!usable)
        {
            return false;
        }

        const float gap_x = geo_max_finite(0.0f, geo_max_finite(minimum_x - point_x, point_x - maximum_x));
        const float gap_y = geo_max_finite(0.0f, geo_max_finite(minimum_y - point_y, point_y - maximum_y));
        const float gap_z = geo_max_finite(0.0f, geo_max_finite(minimum_z - point_z, point_z - maximum_z));
        const float distance_sq = gap_x * gap_x + gap_y * gap_y + gap_z * gap_z;

        const float tolerance = geo_finite_tolerance(scale);
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

#if ID_MATH_SIMD_SSE2
    /**
     *  @brief 3D `AABB` 点包含的 SSE2 直线路径（`Geometry3D::contains(box, point)` 的运行期快路径）
     *  @param box 已换算到 `MinMax` 的盒（`bounds_of` 的输出）
     *  @param point 待判定点
     *  @return 与标量路径同一判据下的结果
     *  @note 判定与标量路径逐位一致，只是把三遍扫描合并成一次装载：
     *        - 有序性 `min <= max` 与有限性 `|v| <= FLT_MAX` 都用 `cmple`（NaN 比较为 false，
     *          与标量 `less_equal` / `geo_scalar_is_finite` 的运行期判据相同）；
     *        - 逐轴夹取距离 `max(max(min - p, p - max), 0)` 对有限输入与标量三目逐位同值
     *          （`max_ps` 在两侧相等或出现 NaN 时返回第二操作数，这里的第二操作数是 `+0`）；
     *        - 距离平方按 `((gx² + gy²) + gz²)` 左结合求和，与标量表达式同序；
     *        - `scale` 取 9 个分量绝对值的最大者：有限输入下最大值与折叠次序无关，
     *          与 `geo_calc_scale` 结果同值，且不再形成 9 级串行比较链。
     *        第 4 通道恒为 `0`（`min` / `max` / `point` 的填充位与 `|0|` 比较恒真），不参与结果。
     */
    ID_FORCEINLINE bool aabb3_contains_point_simd(const Geometry3D::AABB<Geometry3D::AABBDataStructure::MinMax>& box,
                                                  const Geometry3D::Position& point) noexcept
    {
        const __m128 minimum = simd_load3_geometry_f32(box.min.data());
        const __m128 maximum = simd_load3_geometry_f32(box.max.data());
        const __m128 probe = simd_load3_geometry_f32(point.data());

        const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        const __m128 limit = _mm_set1_ps(std::numeric_limits<float>::max());
        const __m128 abs_min = _mm_and_ps(minimum, abs_mask);
        const __m128 abs_max = _mm_and_ps(maximum, abs_mask);
        const __m128 abs_pt = _mm_and_ps(probe, abs_mask);

        // 有序性 `min <= max` 同时拦下盒中 NaN 分量（`cmple` 比较为 false）；有限性用一次
        // `|v| <= max` 判定，输入向量取三组绝对值的逐通道最大者（NaN 在 `max_ps` 里可能被
        // 丢掉，此时必由上一条有序性判据拦下；查询点的 NaN 落在第二操作数一侧会被保留并传播）
        const __m128 ordered = _mm_cmple_ps(minimum, maximum);
        const __m128 merged = _mm_max_ps(_mm_max_ps(abs_min, abs_max), abs_pt);
        if (_mm_movemask_ps(_mm_and_ps(ordered, _mm_cmple_ps(merged, limit))) != 0xF)
        {
            return false;
        }

        const __m128 gap = _mm_max_ps(_mm_max_ps(_mm_sub_ps(minimum, probe), _mm_sub_ps(probe, maximum)), _mm_setzero_ps());
        const __m128 squared = _mm_mul_ps(gap, gap);
        const __m128 sum_xy = _mm_add_ss(squared, _mm_shuffle_ps(squared, squared, _MM_SHUFFLE(1, 1, 1, 1)));
        const float distance_sq = _mm_cvtss_f32(_mm_add_ss(sum_xy, _mm_shuffle_ps(squared, squared, _MM_SHUFFLE(2, 2, 2, 2))));

        // 有限性掩码已确认 9 个分量有限，scale 复用同一组绝对值向量：三通道最大者的水平归约
        // （有限输入下最大值与折叠次序无关）；容差用同值快路径
        const __m128 scale_lanes = _mm_max_ps(merged, _mm_shuffle_ps(merged, merged, _MM_SHUFFLE(1, 1, 1, 1)));
        const float scale = _mm_cvtss_f32(_mm_max_ps(scale_lanes, _mm_shuffle_ps(merged, merged, _MM_SHUFFLE(2, 2, 2, 2))));
        const float tolerance = ::ID::Math::Detail::geo_finite_tolerance(scale);
        return less_equal(distance_sq, tolerance * tolerance);
    }
#endif
} // namespace ID::Math::Detail

namespace ID::Math::Geometry2D
{
    using AABBMinMax = AABB<AABBDataStructure::MinMax>;
    using AABBCenterHalfExtent = AABB<AABBDataStructure::CenterAndHalfExtent>;

    template <>
    ID_FORCEINLINE constexpr AABBCenterHalfExtent convert_structure<AABBDataStructure::MinMax, AABBDataStructure::CenterAndHalfExtent>(const AABBMinMax& box) noexcept
    {
        const Vec2 half_extent_value = (box.max - box.min) * 0.5f;
        return AABBCenterHalfExtent{ box.min + half_extent_value, half_extent_value };
    }

    template <>
    ID_FORCEINLINE constexpr AABBMinMax convert_structure<AABBDataStructure::CenterAndHalfExtent, AABBDataStructure::MinMax>(const AABBCenterHalfExtent& box) noexcept
    {
        return AABBMinMax{ box.center - box.half_extent, box.center + box.half_extent };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const AABB<DataStructure>& box) noexcept
    {
        return ::ID::Math::Detail::aabb2_minmax_is_degenerate(bounds_of(box));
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

    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> from_points(std::span<const Position> points) noexcept
    {
        const std::size_t count = points.size();
        if (count == 0)
        {
            return ::ID::Math::Detail::aabb2_nan_box();
        }

        for (const Position& point : points)
        {
            if (!::ID::Math::Detail::geo_all_finite(point))
            {
                return ::ID::Math::Detail::aabb2_nan_box();
            }
        }

        Position minimum = points[0];
        Position maximum = points[0];
        for (std::size_t i = 1; i < count; ++i)
        {
            const Position& point = points[i];
            minimum = Position{ min(minimum.x(), point.x()), min(minimum.y(), point.y()) };
            maximum = Position{ max(maximum.x(), point.x()), max(maximum.y(), point.y()) };
        }
        return AABBMinMax{ minimum, maximum };
    }

    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> merged(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        const AABBMinMax minmax_a = bounds_of(box_a);
        const AABBMinMax minmax_b = bounds_of(box_b);
        if (::ID::Math::Detail::aabb2_minmax_is_degenerate(minmax_a) || ::ID::Math::Detail::aabb2_minmax_is_degenerate(minmax_b))
        {
            return ::ID::Math::Detail::aabb2_nan_box();
        }
        return AABBMinMax{ Position{ min(minmax_a.min.x(), minmax_b.min.x()), min(minmax_a.min.y(), minmax_b.min.y()) },
                           Position{ max(minmax_a.max.x(), minmax_b.max.x()), max(minmax_a.max.y(), minmax_b.max.y()) } };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> expanded(const AABB<DataStructure>& box, const Vec2& expansion) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb2_minmax_is_degenerate(minmax) || !::ID::Math::Detail::geo_all_finite(expansion))
        {
            return ::ID::Math::Detail::aabb2_nan_box();
        }
        return AABBMinMax{ minmax.min - expansion, minmax.max + expansion };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position center(const AABB<DataStructure>& box) noexcept
    {
        if constexpr (DataStructure == AABBDataStructure::CenterAndHalfExtent)
        {
            if (is_degenerate(box))
            {
                return ::ID::Math::Detail::aabb2_nan_position();
            }
            return box.center;
        }
        else
        {
            if (::ID::Math::Detail::aabb2_minmax_is_degenerate(box))
            {
                return ::ID::Math::Detail::aabb2_nan_position();
            }
            return box.min + (box.max - box.min) * 0.5f;
        }
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec2 half_extent(const AABB<DataStructure>& box) noexcept
    {
        if constexpr (DataStructure == AABBDataStructure::CenterAndHalfExtent)
        {
            if (is_degenerate(box))
            {
                return ::ID::Math::Detail::aabb2_nan_vector();
            }
            return box.half_extent;
        }
        else
        {
            if (::ID::Math::Detail::aabb2_minmax_is_degenerate(box))
            {
                return ::ID::Math::Detail::aabb2_nan_vector();
            }
            return (box.max - box.min) * 0.5f;
        }
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position corner(const AABB<DataStructure>& box, std::size_t index) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb2_minmax_is_degenerate(minmax))
        {
            return ::ID::Math::Detail::aabb2_nan_position();
        }
        const float x = (index & 1u) != 0 ? minmax.max.x() : minmax.min.x();
        const float y = (index & 2u) != 0 ? minmax.max.y() : minmax.min.y();
        return Position{ x, y };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float area(const AABB<DataStructure>& box) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb2_minmax_is_degenerate(minmax))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return (minmax.max.x() - minmax.min.x()) * (minmax.max.y() - minmax.min.y());
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb2_minmax_is_degenerate(minmax) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return ::ID::Math::Detail::aabb2_nan_position();
        }
        return Position{ clamp(point.x(), minmax.min.x(), minmax.max.x()),
                         clamp(point.y(), minmax.min.y(), minmax.max.y()) };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb2_minmax_is_degenerate(minmax) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Position nearest{ clamp(point.x(), minmax.min.x(), minmax.max.x()),
                                clamp(point.y(), minmax.min.y(), minmax.max.y()) };
        return (point - nearest).length_squared();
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
        if (::ID::Math::Detail::aabb2_minmax_is_degenerate(minmax) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return false;
        }
        // 逐轴夹取的距离平方：与 closest_point 后 (point − nearest).length_squared() 逐位相同
        // （两点之差就是夹取后的差值，平方不保留符号），不再构造中间点对象
        const float gap_x = point.x() < minmax.min.x() ? minmax.min.x() - point.x()
                          : (point.x() > minmax.max.x() ? point.x() - minmax.max.x() : 0.0f);
        const float gap_y = point.y() < minmax.min.y() ? minmax.min.y() - point.y()
                          : (point.y() > minmax.max.y() ? point.y() - minmax.max.y() : 0.0f);
        const float distance_sq = gap_x * gap_x + gap_y * gap_y;
        const float tolerance = geometry_tolerance(::ID::Math::Detail::geo_calc_scale(minmax.min, minmax.max, point));
        return ::ID::Math::Detail::less_equal(distance_sq, tolerance * tolerance);
    }

    template <AABBDataStructure OuterDataStructure, AABBDataStructure InnerDataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<OuterDataStructure>& outer, const AABB<InnerDataStructure>& inner) noexcept
    {
        const AABBMinMax outer_minmax = bounds_of(outer);
        const AABBMinMax inner_minmax = bounds_of(inner);
        if (::ID::Math::Detail::aabb2_minmax_is_degenerate(outer_minmax)
            || ::ID::Math::Detail::aabb2_minmax_is_degenerate(inner_minmax))
        {
            return false;
        }
        const float tolerance = geometry_tolerance(
            ::ID::Math::Detail::geo_calc_scale(outer_minmax.min, outer_minmax.max, inner_minmax.min, inner_minmax.max));
        return ::ID::Math::Detail::less_equal(outer_minmax.min.x() - tolerance, inner_minmax.min.x())
            && ::ID::Math::Detail::less_equal(outer_minmax.min.y() - tolerance, inner_minmax.min.y())
            && ::ID::Math::Detail::less_equal(inner_minmax.max.x(), outer_minmax.max.x() + tolerance)
            && ::ID::Math::Detail::less_equal(inner_minmax.max.y(), outer_minmax.max.y() + tolerance);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> transformed(const Matrix<float, 3, 3>& matrix, const AABB<DataStructure>& box) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (!::ID::Math::Detail::geo_is_affine_2d(matrix) || ::ID::Math::Detail::aabb2_minmax_is_degenerate(minmax))
        {
            return ::ID::Math::Detail::aabb2_nan_box();
        }

        Position minimum{};
        Position maximum{};
        for (std::size_t index = 0; index < 4; ++index)
        {
            const Position source{ (index & 1u) != 0 ? minmax.max.x() : minmax.min.x(),
                                   (index & 2u) != 0 ? minmax.max.y() : minmax.min.y() };
            Position transformed_point{};
            if (!transform_point(matrix, source, transformed_point)
                || !::ID::Math::Detail::geo_all_finite(transformed_point))
            {
                return ::ID::Math::Detail::aabb2_nan_box();
            }
            if (index == 0)
            {
                minimum = transformed_point;
                maximum = transformed_point;
            }
            else
            {
                minimum = Position{ min(minimum.x(), transformed_point.x()), min(minimum.y(), transformed_point.y()) };
                maximum = Position{ max(maximum.x(), transformed_point.x()), max(maximum.y(), transformed_point.y()) };
            }
        }
        return AABBMinMax{ minimum, maximum };
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    using AABBMinMax = AABB<AABBDataStructure::MinMax>;
    using AABBCenterHalfExtent = AABB<AABBDataStructure::CenterAndHalfExtent>;

    template <>
    ID_FORCEINLINE constexpr AABBCenterHalfExtent convert_structure<AABBDataStructure::MinMax, AABBDataStructure::CenterAndHalfExtent>(const AABBMinMax& box) noexcept
    {
        const Vec3 half_extent_value = (box.max - box.min) * 0.5f;
        return AABBCenterHalfExtent{ box.min + half_extent_value, half_extent_value };
    }

    template <>
    ID_FORCEINLINE constexpr AABBMinMax convert_structure<AABBDataStructure::CenterAndHalfExtent, AABBDataStructure::MinMax>(const AABBCenterHalfExtent& box) noexcept
    {
        return AABBMinMax{ box.center - box.half_extent, box.center + box.half_extent };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr bool is_degenerate(const AABB<DataStructure>& box) noexcept
    {
        return ::ID::Math::Detail::aabb3_minmax_is_degenerate(bounds_of(box));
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

    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> from_points(std::span<const Position> points) noexcept
    {
        const std::size_t count = points.size();
        if (count == 0)
        {
            return ::ID::Math::Detail::aabb3_nan_box();
        }

        for (const Position& point : points)
        {
            if (!::ID::Math::Detail::geo_all_finite(point))
            {
                return ::ID::Math::Detail::aabb3_nan_box();
            }
        }

        Position minimum = points[0];
        Position maximum = points[0];
        for (std::size_t i = 1; i < count; ++i)
        {
            const Position& point = points[i];
            minimum = Position{ min(minimum.x(), point.x()), min(minimum.y(), point.y()), min(minimum.z(), point.z()) };
            maximum = Position{ max(maximum.x(), point.x()), max(maximum.y(), point.y()), max(maximum.z(), point.z()) };
        }
        return AABBMinMax{ minimum, maximum };
    }

    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> merged(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept
    {
        const AABBMinMax minmax_a = bounds_of(box_a);
        const AABBMinMax minmax_b = bounds_of(box_b);
        if (::ID::Math::Detail::aabb3_minmax_is_degenerate(minmax_a) || ::ID::Math::Detail::aabb3_minmax_is_degenerate(minmax_b))
        {
            return ::ID::Math::Detail::aabb3_nan_box();
        }
        return AABBMinMax{
            Position{ min(minmax_a.min.x(), minmax_b.min.x()), min(minmax_a.min.y(), minmax_b.min.y()), min(minmax_a.min.z(), minmax_b.min.z()) },
            Position{ max(minmax_a.max.x(), minmax_b.max.x()), max(minmax_a.max.y(), minmax_b.max.y()), max(minmax_a.max.z(), minmax_b.max.z()) } };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> expanded(const AABB<DataStructure>& box, const Vec3& expansion) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb3_minmax_is_degenerate(minmax) || !::ID::Math::Detail::geo_all_finite(expansion))
        {
            return ::ID::Math::Detail::aabb3_nan_box();
        }
        return AABBMinMax{ minmax.min - expansion, minmax.max + expansion };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position center(const AABB<DataStructure>& box) noexcept
    {
        if constexpr (DataStructure == AABBDataStructure::CenterAndHalfExtent)
        {
            if (is_degenerate(box))
            {
                return ::ID::Math::Detail::aabb3_nan_position();
            }
            return box.center;
        }
        else
        {
            if (::ID::Math::Detail::aabb3_minmax_is_degenerate(box))
            {
                return ::ID::Math::Detail::aabb3_nan_position();
            }
            return box.min + (box.max - box.min) * 0.5f;
        }
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Vec3 half_extent(const AABB<DataStructure>& box) noexcept
    {
        if constexpr (DataStructure == AABBDataStructure::CenterAndHalfExtent)
        {
            if (is_degenerate(box))
            {
                return ::ID::Math::Detail::aabb3_nan_vector();
            }
            return box.half_extent;
        }
        else
        {
            if (::ID::Math::Detail::aabb3_minmax_is_degenerate(box))
            {
                return ::ID::Math::Detail::aabb3_nan_vector();
            }
            return (box.max - box.min) * 0.5f;
        }
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position corner(const AABB<DataStructure>& box, std::size_t index) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb3_minmax_is_degenerate(minmax))
        {
            return ::ID::Math::Detail::aabb3_nan_position();
        }
        const float x = (index & 1u) != 0 ? minmax.max.x() : minmax.min.x();
        const float y = (index & 2u) != 0 ? minmax.max.y() : minmax.min.y();
        const float z = (index & 4u) != 0 ? minmax.max.z() : minmax.min.z();
        return Position{ x, y, z };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float volume(const AABB<DataStructure>& box) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb3_minmax_is_degenerate(minmax))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const float dx = minmax.max.x() - minmax.min.x();
        const float dy = minmax.max.y() - minmax.min.y();
        const float dz = minmax.max.z() - minmax.min.z();
        return dx * dy * dz;
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float surface_area(const AABB<DataStructure>& box) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb3_minmax_is_degenerate(minmax))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const float dx = minmax.max.x() - minmax.min.x();
        const float dy = minmax.max.y() - minmax.min.y();
        const float dz = minmax.max.z() - minmax.min.z();
        return 2.0f * (dx * dy + dy * dz + dz * dx);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr Position closest_point(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb3_minmax_is_degenerate(minmax) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return ::ID::Math::Detail::aabb3_nan_position();
        }
        return Position{ clamp(point.x(), minmax.min.x(), minmax.max.x()),
                         clamp(point.y(), minmax.min.y(), minmax.max.y()),
                         clamp(point.z(), minmax.min.z(), minmax.max.z()) };
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Position& point) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (::ID::Math::Detail::aabb3_minmax_is_degenerate(minmax) || !::ID::Math::Detail::geo_all_finite(point))
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        const Position nearest{ clamp(point.x(), minmax.min.x(), minmax.max.x()),
                                clamp(point.y(), minmax.min.y(), minmax.max.y()),
                                clamp(point.z(), minmax.min.z(), minmax.max.z()) };
        return (point - nearest).length_squared();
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
#if ID_MATH_SIMD_SSE2
        if (!std::is_constant_evaluated())
        {
            return ::ID::Math::Detail::aabb3_contains_point_simd(minmax, point);
        }
#endif
        // 逐轴夹取的距离平方与 closest_point 后 (point − nearest).length_squared() 逐位相同
        // （两点之差就是夹取后的差值，平方不保留符号），不再构造中间点对象；
        // 有序性 / 有限性 / scale 折叠在同一组绝对值上完成
        return ::ID::Math::Detail::aabb3_contains_point_scalar(minmax, point);
    }

    template <AABBDataStructure OuterDataStructure, AABBDataStructure InnerDataStructure>
    ID_FORCEINLINE constexpr bool contains(const AABB<OuterDataStructure>& outer, const AABB<InnerDataStructure>& inner) noexcept
    {
        const AABBMinMax outer_minmax = bounds_of(outer);
        const AABBMinMax inner_minmax = bounds_of(inner);
        if (::ID::Math::Detail::aabb3_minmax_is_degenerate(outer_minmax)
            || ::ID::Math::Detail::aabb3_minmax_is_degenerate(inner_minmax))
        {
            return false;
        }
        const float tolerance = geometry_tolerance(
            ::ID::Math::Detail::geo_calc_scale(outer_minmax.min, outer_minmax.max, inner_minmax.min, inner_minmax.max));
        return ::ID::Math::Detail::less_equal(outer_minmax.min.x() - tolerance, inner_minmax.min.x())
            && ::ID::Math::Detail::less_equal(outer_minmax.min.y() - tolerance, inner_minmax.min.y())
            && ::ID::Math::Detail::less_equal(outer_minmax.min.z() - tolerance, inner_minmax.min.z())
            && ::ID::Math::Detail::less_equal(inner_minmax.max.x(), outer_minmax.max.x() + tolerance)
            && ::ID::Math::Detail::less_equal(inner_minmax.max.y(), outer_minmax.max.y() + tolerance)
            && ::ID::Math::Detail::less_equal(inner_minmax.max.z(), outer_minmax.max.z() + tolerance);
    }

    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr AABB<AABBDataStructure::MinMax> transformed(const Matrix<float, 4, 4>& matrix, const AABB<DataStructure>& box) noexcept
    {
        const AABBMinMax minmax = bounds_of(box);
        if (!is_affine(matrix) || ::ID::Math::Detail::aabb3_minmax_is_degenerate(minmax))
        {
            return ::ID::Math::Detail::aabb3_nan_box();
        }

        Position minimum{};
        Position maximum{};
        for (std::size_t index = 0; index < 8; ++index)
        {
            const Position source{ (index & 1u) != 0 ? minmax.max.x() : minmax.min.x(),
                                   (index & 2u) != 0 ? minmax.max.y() : minmax.min.y(),
                                   (index & 4u) != 0 ? minmax.max.z() : minmax.min.z() };
            Position transformed_point{};
            if (!transform_point(matrix, source, transformed_point)
                || !::ID::Math::Detail::geo_all_finite(transformed_point))
            {
                return ::ID::Math::Detail::aabb3_nan_box();
            }
            if (index == 0)
            {
                minimum = transformed_point;
                maximum = transformed_point;
            }
            else
            {
                minimum = Position{ min(minimum.x(), transformed_point.x()),
                                    min(minimum.y(), transformed_point.y()),
                                    min(minimum.z(), transformed_point.z()) };
                maximum = Position{ max(maximum.x(), transformed_point.x()),
                                    max(maximum.y(), transformed_point.y()),
                                    max(maximum.z(), transformed_point.z()) };
            }
        }
        return AABBMinMax{ minimum, maximum };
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
