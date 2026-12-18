#pragma once

/**
 *  `Frustum` 的图元运算定义与视锥共用内部辅助（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  冻结朝向（D11 / D12）：六个平面的法向量指向视锥内部，`signed_distance(plane, point) >= 0` 为内侧；
 *  视锥区域是六个闭半空间的交集。内部的每个面都转成 `frustum_halfspace_3d`（未归一化法向 `normal`
 *  与 `offset = -dot(normal, point)`，内侧判据 `dot(normal, x) + offset >= -tolerance * |normal|`，
 *  两边同除 `|normal|` 即 `signed_distance >= -tolerance`），因此容差只在世界距离单位下出现一次。
 *
 *  内部辅助（命名空间 `Geometry3D::Detail`，函数名统一带 `frustum_` 前缀；`ProximityCalcImpl` 与
 *  `IntersectCalcImpl` 的 3D 实现复用同一份，不各自复制）：
 *  - `frustum_plane` / `frustum_halfspaces` / `frustum_halfspaces_with_lengths`：六个面的访问与半空间表示
 *    （带长度版同时给出各自 `|normal|`，供半空间判据与裁剪复用，不再逐面开方）；
 *  - `frustum_scale`：`geometry_tolerance(scale)` 的 `scale` 口径（六平面 `normal` 与 `point` 全部分量）；
 *  - `frustum_inside` / `frustum_inside_halfspaces`：点是否落在六个半空间的内侧带容差（非有限输入 `false`）；
 *  - `frustum_is_bounded`：视锥区域是否有界（判据见该函数文档块）；
 *  - `frustum_clip_interval`：把线性参数区间对一组半空间逐面裁剪（`IntersectCalc` 的视锥 × 线性图元与
 *    最近点查询的穿越判定共用同一份裁剪核）；
 *  - `frustum_line_of_planes` / `frustum_triple_point`：两平面交线与三平面交点的解算；
 *  - `frustum_vertices` / `frustum_edges`：有界视锥的顶点（上限 20）与棱（上限 15）枚举。
 *
 *  失败语义（D6）：退化（`is_degenerate`）或任一分量非有限时 `contains` 为 `false`，数值 / 图元查询为
 *  NaN 分量；`closest_point` / `distance_squared` / `distance` / `bounds_of` 另外要求视锥区域有界
 *  （`frustum_is_bounded` 为真），无界时走同一失败通道，且该检查先于 `contains`：无界区域的内部点同样
 *  返回 NaN，不返回点本身。平行 / 奇异判据用 `kGeometryRelativeEpsilon`
 *  按参与法向的长度尺度化，不属精确比较。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/FrustumCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Geometry/3D/Frustum.hpp"
#include "IDMath/Calculation/Geometry/PlaneCalc.hpp"
#include "IDMath/Calculation/Geometry/FrustumCalc.hpp"
#include "IDMath/Detail/GeoCalcCommon.hpp"
#include "IDMath/Detail/Simd.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Geometry3D::Detail
{
    /**
     *  @brief 单个闭半空间的内部表示：内侧为 `dot(normal, x) + offset >= -tolerance * |normal|`
     *  @note `normal` 未归一化；容差按 `|normal|` 折算，因此与「先把法向归一化再按世界距离 `tolerance`
     *        比较」等价，省掉每面一次归一化除法
     */
    struct frustum_halfspace_3d
    {
        Vec3  normal;
        float offset;
    };

    /**
     *  @brief 视锥的一条棱：`origin + direction * t`，`t ∈ [t_min, t_max]`
     *  @note `direction` 是两平面法向的叉积（未归一化）；有界视锥的 `t_min` / `t_max` 均为有限值
     */
    struct frustum_edge_3d
    {
        Position origin;
        Vec3     direction;
        float    t_min;
        float    t_max;
    };

    inline constexpr std::size_t kFrustumPlaneCount  = 6;    // 六个面：left / right / bottom / top / near_plane / far_plane
    inline constexpr std::size_t kFrustumVertexLimit = 20;   // C(6,3) 三平面交点上限（凸多面体顶点候选）
    inline constexpr std::size_t kFrustumEdgeLimit   = 15;   // C(6,2) 两平面交线上限（凸多面体棱候选）

    ID_FORCEINLINE constexpr float frustum_nan() noexcept
    {
        return std::numeric_limits<float>::quiet_NaN();
    }

    /**
     *  @brief 六个面的访问器
     *  @param frustum 视锥体
     *  @param index 面下标：0 = `left`、1 = `right`、2 = `bottom`、3 = `top`、4 = `near_plane`、5 = `far_plane`
     *  @return 对应平面的引用；越界返回 `far_plane`（内部循环下标恒在 `0..5`，不用于对外契约）
     *  @note 平面顺序不约束：下标只用于确定性枚举顺序，不代表面的几何主次
     */
    ID_FORCEINLINE constexpr const Plane<PlaneDataStructure::PointAndNormal>& frustum_plane(const Frustum& frustum, std::size_t index) noexcept
    {
        switch (index)
        {
            case 0:  return frustum.left;
            case 1:  return frustum.right;
            case 2:  return frustum.bottom;
            case 3:  return frustum.top;
            case 4:  return frustum.near_plane;
            default: return frustum.far_plane;
        }
    }

    /**
     *  @brief 六个面的半空间表示：`offset = -dot(normal, point)`（平面方程 `dot(normal, x) + offset == 0`）
     *  @param frustum 视锥体
     *  @param out 写入六个半空间（下标与 `frustum_plane` 一致）
     *  @note 不校验退化；调用方在入口用 `is_degenerate` 排除退化与非有限输入
     */
    constexpr void frustum_halfspaces(const Frustum& frustum, frustum_halfspace_3d* out) noexcept
    {
        for (std::size_t index = 0; index < kFrustumPlaneCount; ++index)
        {
            const Plane<PlaneDataStructure::PointAndNormal>& plane = frustum_plane(frustum, index);
            out[index].normal = plane.normal;
            out[index].offset = -plane.normal.dot(plane.point);
        }
    }

    /**
     *  @brief 六个面的半空间表示 + 各自法向长度 `|normal|`
     *  @param frustum 视锥体
     *  @param out 写入六个半空间（与 `frustum_halfspaces` 逐位相同）
     *  @param out_normal_length 写入六个 `sqrt(normal.length_squared())`（下标同上）
     *  @note 半空间判据 `dot(n, x) + offset >= -tolerance * |n|` 要乘上 `|n|`；把这一长度与半空间
     *        一起算一次，后面的多点 / 多棱裁剪不再逐面重算开方（同一输入同一结果）
     */
    constexpr void frustum_halfspaces_with_lengths(const Frustum& frustum, frustum_halfspace_3d* out, float* out_normal_length) noexcept
    {
        using ::ID::Math::Detail::sqrt;
        for (std::size_t index = 0; index < kFrustumPlaneCount; ++index)
        {
            const Plane<PlaneDataStructure::PointAndNormal>& plane = frustum_plane(frustum, index);
            out[index].normal = plane.normal;
            out[index].offset = -plane.normal.dot(plane.point);
            out_normal_length[index] = sqrt(plane.normal.length_squared());
        }
    }

    /**
     *  @brief 六个平面全部分量绝对值的最大者（`geometry_tolerance(scale)` 的 `scale` 口径）
     *  @return `normal` 与 `point` 全部分量绝对值的最大者；与 `PlaneCalc` 对 `PointAndNormal` 平面的
     *          `scale` 构成一致（`offset` 由 `-dot(normal, point)` 导出，不单独计入）
     */
    constexpr float frustum_scale(const Frustum& frustum) noexcept
    {
        using ::ID::Math::Detail::geo_calc_scale;
        return geo_calc_scale(frustum.left.normal, frustum.left.point,
                              frustum.right.normal, frustum.right.point,
                              frustum.bottom.normal, frustum.bottom.point,
                              frustum.top.normal, frustum.top.point,
                              frustum.near_plane.normal, frustum.near_plane.point,
                              frustum.far_plane.normal, frustum.far_plane.point);
    }

    /**
     *  @brief 六个面的预计算视图：一次扫描得到半空间、法向长度、退化标志与 `scale`
     *  @note 单次查询原先要把六平面扫四遍——`is_degenerate`（六次平面退化判定）、`frustum_is_bounded`
     *        与 `frustum_halfspaces_with_lengths`（各六次开方）、`frustum_scale`（36 个分量的串行折叠）。
     *        这里每面只算一次：法向、`offset = -dot(normal, point)`、`|normal|²`、`|normal|`，
     *        同时折叠退化标志与 36 个分量的 `scale`（每面 6 个分量走平衡归约）
     */
    struct frustum_prepared_3d
    {
        frustum_halfspace_3d halfspaces[kFrustumPlaneCount];    // 六个半空间（下标同 frustum_plane）
        float                length_squared[kFrustumPlaneCount];// |normal|²
        float                length[kFrustumPlaneCount];        // |normal| = sqrt(length_squared)
        float                scale;                             // 六平面 normal / point 全部分量的最大绝对值
        bool                 is_usable;                         // 六面均非退化（分量有限且 |normal|² > 零容差平方）
    };

    /**
     *  @brief 一次扫描完成六面的半空间、长度、退化标志与 scale 折叠
     *  @return 预计算视图；`is_usable == false` 时其余字段不作为结果使用
     *  @note 判据与 `is_degenerate(Frustum)`（逐面 `is_degenerate(Plane<PointAndNormal>)`）以及
     *        `frustum_scale` 相同；`scale` 在全部输入有限时与 `frustum_scale` 同值，含非有限分量时按
     *        `frustum_scale` 的 NaN 跳过口径取值（非有限平面本身已由 `is_usable` 排除）
     */
    constexpr frustum_prepared_3d frustum_prepare(const Frustum& frustum) noexcept
    {
        using ::ID::Math::Detail::geo_calc_scale;
        using ::ID::Math::Detail::geo_calc_scale_finite;
        using ::ID::Math::Detail::geo_scalar_is_finite;
        using ::ID::Math::Detail::sqrt;
        frustum_prepared_3d prepared{};
        bool usable = true;
        float scale = 0.0f;
        for (std::size_t index = 0; index < kFrustumPlaneCount; ++index)
        {
            const Plane<PlaneDataStructure::PointAndNormal>& plane = frustum_plane(frustum, index);
            prepared.halfspaces[index].normal = plane.normal;
            prepared.halfspaces[index].offset = -plane.normal.dot(plane.point);
            prepared.length_squared[index] = plane.normal.length_squared();
            prepared.length[index] = sqrt(prepared.length_squared[index]);
            const bool plane_finite = static_cast<bool>(
                geo_scalar_is_finite(plane.normal[0]) & geo_scalar_is_finite(plane.normal[1])
                & geo_scalar_is_finite(plane.normal[2]) & geo_scalar_is_finite(plane.point[0])
                & geo_scalar_is_finite(plane.point[1]) & geo_scalar_is_finite(plane.point[2]));
            usable = static_cast<bool>(usable & plane_finite
                                       & (prepared.length_squared[index] > kGeometryZeroToleranceSquared));
            // `geo_calc_scale_finite` 的前置条件是全部输入有限：先判有限再折叠，未确认有限的本平面
            // 继续走 NaN 跳过口径的 `geo_calc_scale`（与 `frustum_scale` 逐位同值）
            const float plane_scale = plane_finite ? geo_calc_scale_finite(plane.normal, plane.point)
                                                   : geo_calc_scale(plane.normal, plane.point);
            if (plane_scale > scale)
            {
                scale = plane_scale;
            }
        }
        prepared.scale = scale;
        prepared.is_usable = usable;
        return prepared;
    }

    /**
     *  @brief 点是否落在六个半空间的内侧带容差（预计算视图，标量路径）
     *  @return 六个面全部满足时为 `true`；比较为 NaN 时为 `false`（失败关闭）
     *  @note 判据与 `frustum_inside_halfspaces` 逐面同式，只是半空间与法向长度取自预计算视图；
     *        六面全部参与比较（位与累积），不逐面早退
     */
    constexpr bool frustum_inside_prepared(const frustum_prepared_3d& prepared, const Position& point, float tolerance) noexcept
    {
        bool inside = true;
        for (std::size_t index = 0; index < kFrustumPlaneCount; ++index)
        {
            const float signed_term = prepared.halfspaces[index].normal.dot(point) + prepared.halfspaces[index].offset;
            inside = static_cast<bool>(inside & (signed_term >= -(tolerance * prepared.length[index])));
        }
        return inside;
    }

#if ID_MATH_SIMD_SSE2
    /**
     *  @brief 六个半空间的 SoA 批次（两批 4 通道，每批只用前 3 个通道）
     *  @note 候选点可行性判定（`dot(normal, x) + offset >= -(tolerance * |normal|)`）在最近点查询里
     *        要重复几十次：半空间按面下标转成 SoA 并把阈值 `-(tolerance * |normal|)` 预先算好，
     *        单次判定只剩两批各 3 乘 3 加与一次比较
     */
    struct frustum_halfspaces_batch_3d
    {
        __m128 normal_x[2];
        __m128 normal_y[2];
        __m128 normal_z[2];
        __m128 offset[2];
        __m128 threshold[2];
    };

    ID_FORCEINLINE frustum_halfspaces_batch_3d frustum_make_batches(const frustum_prepared_3d& prepared, float tolerance) noexcept
    {
        frustum_halfspaces_batch_3d batches{};
        for (std::size_t batch = 0; batch < 2; ++batch)
        {
            const std::size_t plane0 = batch * 3;
            const std::size_t plane1 = plane0 + 1;
            const std::size_t plane2 = plane0 + 2;
            // 通道 3 是填充：`normal` / `offset` / `threshold` 全为 0（比较恒真），判定只取前 3 个通道
            batches.normal_x[batch] = _mm_set_ps(0.0f, prepared.halfspaces[plane2].normal[0],
                                                 prepared.halfspaces[plane1].normal[0],
                                                 prepared.halfspaces[plane0].normal[0]);
            batches.normal_y[batch] = _mm_set_ps(0.0f, prepared.halfspaces[plane2].normal[1],
                                                 prepared.halfspaces[plane1].normal[1],
                                                 prepared.halfspaces[plane0].normal[1]);
            batches.normal_z[batch] = _mm_set_ps(0.0f, prepared.halfspaces[plane2].normal[2],
                                                 prepared.halfspaces[plane1].normal[2],
                                                 prepared.halfspaces[plane0].normal[2]);
            batches.offset[batch] = _mm_set_ps(0.0f, prepared.halfspaces[plane2].offset,
                                               prepared.halfspaces[plane1].offset,
                                               prepared.halfspaces[plane0].offset);
            batches.threshold[batch] = _mm_set_ps(0.0f,
                                                  -(tolerance * prepared.length[plane2]),
                                                  -(tolerance * prepared.length[plane1]),
                                                  -(tolerance * prepared.length[plane0]));
        }
        return batches;
    }

    /**
     *  @brief 点是否落在六个半空间的内侧带容差（SSE2 批次版）
     *  @return 六个面全部满足时为 `true`；任何比较为 NaN 时为 `false`
     *  @note 与 `frustum_inside_prepared` 逐面同值：`dot(normal, x)` 仍按 `((nx*px) + ny*py) + nz*pz`
     *        的左结合顺序求和（省掉标量式的前导 `0 +`：它只把整条求和恰为 `-0` 的结果归成 `+0`，
     *        而这里的比较阈值严格为负，±0 的比较结果相同）；六面全部参与比较，不早退
     */
    ID_FORCEINLINE bool frustum_inside_batch(const frustum_halfspaces_batch_3d& batches, const Position& point) noexcept
    {
        const __m128 probe = _mm_set_ps(0.0f, point[2], point[1], point[0]);
        const __m128 px = _mm_shuffle_ps(probe, probe, _MM_SHUFFLE(0, 0, 0, 0));
        const __m128 py = _mm_shuffle_ps(probe, probe, _MM_SHUFFLE(1, 1, 1, 1));
        const __m128 pz = _mm_shuffle_ps(probe, probe, _MM_SHUFFLE(2, 2, 2, 2));
        bool inside = true;
        for (std::size_t batch = 0; batch < 2; ++batch)
        {
            const __m128 term = _mm_add_ps(
                _mm_add_ps(_mm_add_ps(_mm_mul_ps(batches.normal_x[batch], px), _mm_mul_ps(batches.normal_y[batch], py)),
                           _mm_mul_ps(batches.normal_z[batch], pz)),
                batches.offset[batch]);
            const int mask = _mm_movemask_ps(_mm_cmpge_ps(term, batches.threshold[batch]));
            inside = static_cast<bool>(inside & ((mask & 0x7) == 0x7));
        }
        return inside;
    }
#endif

    /**
     *  @brief 视锥区域是否有界（预计算视图）
     *  @param prepared 六面预计算视图（法向与长度直接取自这里，不再逐面重算开方）
     *  @return 六个半空间的交集有界时为 `true`；法向张成不足三维或存在非零平移方向时为 `false`
     *  @note 判据与实现与 `frustum_is_bounded(Frustum)` 完全相同（同一段循环、同一运算顺序），
     *        只是六个法向的 `|normal|²` 与 `|normal|` 由 `frustum_prepare` 算过一次
     */
    constexpr bool frustum_is_bounded_prepared(const frustum_prepared_3d& prepared) noexcept
    {
        using ::ID::Math::Detail::abs_value;
        using ::ID::Math::Detail::sqrt;
        const float relative_squared = kGeometryRelativeEpsilon * kGeometryRelativeEpsilon;

        Vec3 normals[kFrustumPlaneCount]{};
        float normal_length_squared[kFrustumPlaneCount]{};
        float normal_length[kFrustumPlaneCount]{};
        for (std::size_t index = 0; index < kFrustumPlaneCount; ++index)
        {
            normals[index] = prepared.halfspaces[index].normal;
            normal_length_squared[index] = prepared.length_squared[index];
            normal_length[index] = prepared.length[index];
        }

        Vec3 first{};
        Vec3 second{};
        float first_length_squared = 0.0f;
        Vec3 axis{};
        float axis_length = 0.0f;
        bool has_first = false;
        bool has_second = false;
        bool has_third = false;
        for (std::size_t index = 0; index < kFrustumPlaneCount; ++index)
        {
            const Vec3& candidate = normals[index];
            if (!has_first)
            {
                first = candidate;
                first_length_squared = normal_length_squared[index];
                has_first = true;
            }
            else if (!has_second)
            {
                const float cross_sq = first.cross(candidate).length_squared();
                if (cross_sq > relative_squared * first_length_squared * normal_length_squared[index])
                {
                    second = candidate;
                    has_second = true;
                    // 前两个法向定下来后，与第三个的叉积轴开始不变，提前算一次供后续候选重用
                    axis = first.cross(second);
                    axis_length = sqrt(axis.length_squared());
                }
            }
            else
            {
                const float determinant = abs_value(axis.dot(candidate));
                if (determinant > kGeometryRelativeEpsilon * axis_length * normal_length[index])
                {
                    has_third = true;
                    break;
                }
            }
        }
        if (!has_third)
        {
            return false;
        }

        for (std::size_t index_a = 0; index_a < kFrustumPlaneCount; ++index_a)
        {
            const Vec3& normal_a = normals[index_a];
            for (std::size_t index_b = index_a + 1; index_b < kFrustumPlaneCount; ++index_b)
            {
                const Vec3& normal_b = normals[index_b];
                const Vec3 direction = normal_a.cross(normal_b);
                const float direction_sq = direction.length_squared();
                if (!(direction_sq > relative_squared * normal_length_squared[index_a] * normal_length_squared[index_b]))
                {
                    continue;
                }
                const float direction_length = sqrt(direction_sq);
                for (int sign = 0; sign < 2; ++sign)
                {
                    const Vec3 ray = sign == 0 ? direction : Vec3{ -direction.x(), -direction.y(), -direction.z() };
                    bool is_feasible = true;
                    for (std::size_t index_k = 0; index_k < kFrustumPlaneCount; ++index_k)
                    {
                        // 该方向由 index_a / index_b 两个约束的叉积给出，`n_a·d` 与 `n_b·d` 的浮点残差
                        // 符号不定，精确比较会把两者符号相反的方向对双双判为不可行
                        if (index_k == index_a || index_k == index_b)
                        {
                            continue;
                        }
                        const float residual = normals[index_k].dot(ray);
                        if (!(residual >= -kGeometryRelativeEpsilon * normal_length[index_k] * direction_length))
                        {
                            is_feasible = false;
                            break;
                        }
                    }
                    if (is_feasible)
                    {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    /**
     *  @brief 点是否落在六个半空间的内侧带容差（`dot(n, x) + offset >= -tolerance * |n|` 全部成立）
     *  @param halfspaces 六个半空间（`frustum_halfspaces` / `frustum_halfspaces_with_lengths` 的输出）
     *  @param normal_length 六个 `|normal|`（同上）
     *  @param point 待判定点
     *  @param tolerance 世界距离单位下的绝对容差（调用方按 `geometry_tolerance(scale)` 给出）
     *  @return 六个面全部满足时为 `true`；点非有限或比较为 NaN 时返回 `false`（失败关闭）
     *  @note 半空间形式与 `signed_distance(plane, point) >= -tolerance` 同解（两边乘 `|normal|`），
     *        省掉每面一次除法；六个面全部参与比较（位与累积），不逐面早退
     */
    constexpr bool frustum_inside_halfspaces(const frustum_halfspace_3d* halfspaces, const float* normal_length,
                                             const Position& point, float tolerance) noexcept
    {
        if (!::ID::Math::Detail::geo_value_is_finite(point))
        {
            return false;
        }
        bool inside = true;
        for (std::size_t index = 0; index < kFrustumPlaneCount; ++index)
        {
            const float signed_term = halfspaces[index].normal.dot(point) + halfspaces[index].offset;
            inside = static_cast<bool>(inside & (signed_term >= -(tolerance * normal_length[index])));
        }
        return inside;
    }

    /**
     *  @brief 点是否落在六个半空间的内侧带容差（`signed_distance >= -tolerance` 全部成立）
     *  @param frustum 视锥体
     *  @param point 待判定点
     *  @param tolerance 世界距离单位下的绝对容差（调用方按 `geometry_tolerance(scale)` 给出）
     *  @return 六个面全部满足时为 `true`；任一分量非有限时为 `false`
     *  @note 转成半空间后走 `frustum_inside_halfspaces`（同一判据的半空间形式，与公开 `contains`
     *        同一口径）；需要反复判多个点时由调用方用 `frustum_inside_halfspaces` 复用半空间
     */
    constexpr bool frustum_inside(const Frustum& frustum, const Position& point, float tolerance) noexcept
    {
        frustum_halfspace_3d halfspaces[kFrustumPlaneCount]{};
        float normal_length[kFrustumPlaneCount]{};
        frustum_halfspaces_with_lengths(frustum, halfspaces, normal_length);
        return frustum_inside_halfspaces(halfspaces, normal_length, point, tolerance);
    }

    /**
     *  @brief 视锥区域是否有界
     *  @param frustum 视锥体（法向指向内部）
     *  @return 六个半空间的交集有界时为 `true`；法向张成不足三维或存在非零平移方向时为 `false`
     *  @note 判据：把区域写成 `{x : dot(n_i, x) + offset_i >= 0}`，它有界等价于「六个法向张成 R³ 且反向锥
     *        `{d : dot(n_i, d) >= 0}` 只有零向量」。实现分两步：① 依次找第一、第二个不平行的法向与第三个
     *        与之线性无关的法向（平行 / 共面判据用 `kGeometryRelativeEpsilon` 按法向长度尺度化），找不齐
     *        即秩 < 3，存在非零平移方向 → 无界；② 秩为 3 时反向锥是尖锥，其极端射线必由两个起作用约束
     *        决定，方向为 `±cross(n_i, n_j)`；对每个条件良好的法向对检查该方向是否满足其余四个约束
     *        `dot(n_k, d) >= -kGeometryRelativeEpsilon * |n_k| * |d|`，命中即存在平移方向 → 无界。
     *        贡献该方向的两个约束（`k == index_a || k == index_b`）由构造恒为 `n_a·d = n_b·d = 0`，
     *        浮点三元积残差符号不定，因此跳过不判；其余四个约束按法向与方向长度尺度化的相对容差比较，
     *        避免把一般倾斜的全秩无界视锥（缺一面的楔形 / 棱柱）因残差符号误判为有界。
     *        六个法向与各自的 `length_squared()` / `|normal|` 取自 `frustum_prepare` 的预计算视图
     *        （每个量只算一次，判定式与运算顺序与逐次重算逐位一致）
     */
    constexpr bool frustum_is_bounded(const Frustum& frustum) noexcept
    {
        // 六面的法向与长度由 `frustum_prepare` 一次算好；判定本身与旧实现同式同序
        return frustum_is_bounded_prepared(frustum_prepare(frustum));
    }

    /**
     *  @brief 把线性参数区间对一组半空间逐面裁剪，再与线性图元的参数定义域求交
     *  @param halfspaces 半空间数组（内侧为 `dot(normal, x) + offset >= -tolerance * |normal|`）
     *  @param count 半空间个数
     *  @param origin 线性图元原点（`t = 0` 处）
     *  @param direction 线性图元方向（`point(t) = origin + direction * t`）
     *  @param t_min 参数定义域下界（`Line` 取 `-infinity`）
     *  @param t_max 参数定义域上界（`Line` / `Ray` 取 `+infinity`）
     *  @param tolerance 世界距离单位下的绝对容差（半空间边界各向外扩 `tolerance`）
     *  @param out_t_near 成功时写回裁剪后区间下端
     *  @param out_t_far 成功时写回裁剪后区间上端
     *  @param normal_length 可选的六个 `|normal|`（`frustum_halfspaces_with_lengths` 的输出）；
     *         为空时逐面现算，传数组时复用（同一输入同一结果，只省开方）
     *  @return 裁剪后区间非空（含容差内相切）时为 `true`；某面整条线在外侧、区间为空或中途出现 NaN 时为
     *          `false`（不修改出参）
     *  @note 逐面判据：`b = dot(n, origin) + offset + tolerance * |n|`、`a = dot(n, direction)`，约束为
     *        `a * t + b >= 0`；`|a| <= kGeometryRelativeEpsilon * |n| * |direction|` 视为与该面平行（`b < 0`
     *        即整条线在外侧、失败）。面裁剪完成后用 `Detail::geo_clip_interval` 与 `[t_min, t_max]` 求交
     *        （参数域边界按 `kGeometryZeroTolerance` 夹取）。结果端点在有界交时为有限值；无界视锥下可为
     *        `±infinity`（例如整条直线落在视锥内）
     */
    constexpr bool frustum_clip_interval(const frustum_halfspace_3d* halfspaces, std::size_t count,
                                         const Position& origin, const Vec3& direction,
                                         float t_min, float t_max, float tolerance,
                                         float& out_t_near, float& out_t_far,
                                         const float* normal_length = nullptr) noexcept
    {
        using ::ID::Math::Detail::abs_value;
        using ::ID::Math::Detail::geo_clip_interval;
        using ::ID::Math::Detail::geo_scalar_is_finite;
        using ::ID::Math::Detail::sqrt;
        const float infinity = std::numeric_limits<float>::infinity();
        const float direction_length = sqrt(direction.length_squared());
        float t_near = -infinity;
        float t_far = infinity;
        for (std::size_t index = 0; index < count; ++index)
        {
            const Vec3 normal = halfspaces[index].normal;
            const float plane_length = normal_length != nullptr ? normal_length[index] : sqrt(normal.length_squared());
            const float denominator = normal.dot(direction);
            const float numerator = normal.dot(origin) + halfspaces[index].offset + tolerance * plane_length;
            if (!geo_scalar_is_finite(denominator) || !geo_scalar_is_finite(numerator))
            {
                return false;
            }
            if (!(abs_value(denominator) > kGeometryRelativeEpsilon * plane_length * direction_length))
            {
                if (numerator < 0.0f)
                {
                    return false;
                }
                continue;
            }
            const float boundary = -numerator / denominator;
            if (denominator > 0.0f)
            {
                if (boundary > t_near)
                {
                    t_near = boundary;
                }
            }
            else if (boundary < t_far)
            {
                t_far = boundary;
            }
            if (!(t_near <= t_far))
            {
                return false;
            }
        }
        if (!geo_clip_interval(t_near, t_far, t_min, t_max))
        {
            return false;
        }
        out_t_near = t_near;
        out_t_far = t_far;
        return true;
    }

    /**
     *  @brief 两张平面的交线解算（`origin + direction * t`）
     *  @param frustum 视锥体
     *  @param index_a / index_b 平面下标（`0..5`，含义见 `frustum_plane`）
     *  @param out_origin 成功时写回交线上离世界原点最近的点
     *  @param out_direction 成功时写回交线方向 `cross(n_a, n_b)`（未归一化）
     *  @return 两平面不平行且交点有限时为 `true`；平行（`|cross|² <= kGeometryRelativeEpsilon² * |n_a|² * |n_b|²`）
     *          或结果非有限时为 `false`
     *  @note 解 `dot(n_a, x) = dot(n_a, point_a)`、`dot(n_b, x) = dot(n_b, point_b)`：交线上离原点最近的点为
     *        `(c_a * cross(n_b, d) + c_b * cross(d, n_a)) / |d|²`，`d = cross(n_a, n_b)`
     */
    constexpr bool frustum_line_of_planes(const Frustum& frustum, std::size_t index_a, std::size_t index_b,
                                          Position& out_origin, Vec3& out_direction) noexcept
    {
        using ::ID::Math::Detail::geo_all_finite;
        const Plane<PlaneDataStructure::PointAndNormal>& plane_a = frustum_plane(frustum, index_a);
        const Plane<PlaneDataStructure::PointAndNormal>& plane_b = frustum_plane(frustum, index_b);
        const Vec3 direction = plane_a.normal.cross(plane_b.normal);
        const float direction_sq = direction.length_squared();
        if (!(direction_sq > kGeometryRelativeEpsilon * kGeometryRelativeEpsilon
                            * plane_a.normal.length_squared() * plane_b.normal.length_squared()))
        {
            return false;
        }
        const float term_a = plane_a.normal.dot(plane_a.point);
        const float term_b = plane_b.normal.dot(plane_b.point);
        const Vec3 point_vector = (plane_b.normal.cross(direction) * term_a + direction.cross(plane_a.normal) * term_b) / direction_sq;
        if (!geo_all_finite(point_vector))
        {
            return false;
        }
        out_origin = Position{ point_vector.x(), point_vector.y(), point_vector.z() };
        out_direction = direction;
        return true;
    }

    /**
     *  @brief 三张平面的交点解算（克莱姆公式）
     *  @param frustum 视锥体
     *  @param index_a / index_b / index_c 平面下标（`0..5`）
     *  @param out_point 成功时写回交点
     *  @return 三平面不奇异（`|dot(n_a, cross(n_b, n_c))| > kGeometryRelativeEpsilon * |n_a| * |n_b| * |n_c|`）
     *          且解算结果有限时为 `true`
     *  @note 解 `dot(n_i, x) = dot(n_i, point_i)`：`x = (c_a * cross(n_b, n_c) + c_b * cross(n_c, n_a)
     *        + c_c * cross(n_a, n_b)) / det`；不判断该点是否落在视锥内（由调用方用 `frustum_inside` 筛选）
     */
    constexpr bool frustum_triple_point(const Frustum& frustum, std::size_t index_a, std::size_t index_b, std::size_t index_c,
                                        Position& out_point) noexcept
    {
        using ::ID::Math::Detail::abs_value;
        using ::ID::Math::Detail::geo_all_finite;
        using ::ID::Math::Detail::sqrt;
        const Plane<PlaneDataStructure::PointAndNormal>& plane_a = frustum_plane(frustum, index_a);
        const Plane<PlaneDataStructure::PointAndNormal>& plane_b = frustum_plane(frustum, index_b);
        const Plane<PlaneDataStructure::PointAndNormal>& plane_c = frustum_plane(frustum, index_c);
        const Vec3 cross_bc = plane_b.normal.cross(plane_c.normal);
        const float determinant = plane_a.normal.dot(cross_bc);
        const float singular_limit = kGeometryRelativeEpsilon * sqrt(plane_a.normal.length_squared()
                                                                     * plane_b.normal.length_squared()
                                                                     * plane_c.normal.length_squared());
        if (!(abs_value(determinant) > singular_limit))
        {
            return false;
        }
        const float term_a = plane_a.normal.dot(plane_a.point);
        const float term_b = plane_b.normal.dot(plane_b.point);
        const float term_c = plane_c.normal.dot(plane_c.point);
        const Vec3 point_vector = (cross_bc * term_a
                                 + plane_c.normal.cross(plane_a.normal) * term_b
                                 + plane_a.normal.cross(plane_b.normal) * term_c) / determinant;
        if (!geo_all_finite(point_vector))
        {
            return false;
        }
        out_point = Position{ point_vector.x(), point_vector.y(), point_vector.z() };
        return true;
    }

    /**
     *  @brief 收集落在视锥内的三平面交点（凸多面体的顶点候选）
     *  @param frustum 视锥体
     *  @param tolerance 顶点可行性判定的绝对容差（`geometry_tolerance(scale)`）
     *  @param out 写入顶点数组（容量至少 `kFrustumVertexLimit`）
     *  @return 写入的顶点个数（按 `index_a < index_b < index_c` 的字典序依次枚举，不排序、不去重）
     *  @note 只判可行性；有界视锥保证真实顶点都在其中（非简单顶点由多组三平面给出同一点）。
     *        六个半空间与各自 `|normal|` 整个枚举只算一次，候选点复用同一份
     */
    constexpr std::size_t frustum_vertices(const Frustum& frustum, float tolerance, Position* out) noexcept
    {
        frustum_halfspace_3d halfspaces[kFrustumPlaneCount]{};
        float normal_length[kFrustumPlaneCount]{};
        frustum_halfspaces_with_lengths(frustum, halfspaces, normal_length);
        std::size_t count = 0;
        for (std::size_t index_a = 0; index_a < kFrustumPlaneCount; ++index_a)
        {
            for (std::size_t index_b = index_a + 1; index_b < kFrustumPlaneCount; ++index_b)
            {
                for (std::size_t index_c = index_b + 1; index_c < kFrustumPlaneCount; ++index_c)
                {
                    Position vertex{};
                    if (!frustum_triple_point(frustum, index_a, index_b, index_c, vertex))
                    {
                        continue;
                    }
                    if (!frustum_inside_halfspaces(halfspaces, normal_length, vertex, tolerance))
                    {
                        continue;
                    }
                    out[count] = vertex;
                    ++count;
                }
            }
        }
        return count;
    }

    /**
     *  @brief 收集视锥的棱（每对平面的交线按六个半空间裁剪成区间）
     *  @param frustum 视锥体
     *  @param tolerance 裁剪用的绝对容差（`geometry_tolerance(scale)`）
     *  @param out 写入棱数组（容量至少 `kFrustumEdgeLimit`）
     *  @return 写入的棱条数（按 `index_a < index_b` 的字典序依次枚举）
     *  @note 平行平面（`|cross|²` 落在相对阈值内）与裁剪为空的交线跳过；有界视锥的端点均为有限值，
     *        无界视锥的端点可为 `±infinity`（调用方在有界前提下使用）
     */
    constexpr std::size_t frustum_edges(const Frustum& frustum, float tolerance, frustum_edge_3d* out) noexcept
    {
        const float infinity = std::numeric_limits<float>::infinity();
        frustum_halfspace_3d halfspaces[kFrustumPlaneCount]{};
        float normal_length[kFrustumPlaneCount]{};
        frustum_halfspaces_with_lengths(frustum, halfspaces, normal_length);
        std::size_t count = 0;
        for (std::size_t index_a = 0; index_a < kFrustumPlaneCount; ++index_a)
        {
            for (std::size_t index_b = index_a + 1; index_b < kFrustumPlaneCount; ++index_b)
            {
                Position origin{};
                Vec3 direction{};
                if (!frustum_line_of_planes(frustum, index_a, index_b, origin, direction))
                {
                    continue;
                }
                float t_near = 0.0f;
                float t_far = 0.0f;
                if (!frustum_clip_interval(halfspaces, kFrustumPlaneCount, origin, direction, -infinity, infinity, tolerance, t_near, t_far, normal_length))
                {
                    continue;
                }
                out[count] = frustum_edge_3d{ origin, direction, t_near, t_far };
                ++count;
            }
        }
        return count;
    }

    /**
     *  @brief 两张平面的交线解算（预计算视图版）
     *  @note 与 `frustum_line_of_planes` 同式同序：法向、`|normal|²` 与 `-dot(normal, point)` 取自
     *        `frustum_prepare`，不再重算两面的法向长度与 `dot(normal, point)`
     */
    constexpr bool frustum_line_of_planes_prepared(const frustum_prepared_3d& prepared, std::size_t index_a, std::size_t index_b,
                                                   Position& out_origin, Vec3& out_direction) noexcept
    {
        using ::ID::Math::Detail::geo_all_finite;
        const Vec3& normal_a = prepared.halfspaces[index_a].normal;
        const Vec3& normal_b = prepared.halfspaces[index_b].normal;
        const Vec3 direction = normal_a.cross(normal_b);
        const float direction_sq = direction.length_squared();
        if (!(direction_sq > kGeometryRelativeEpsilon * kGeometryRelativeEpsilon
                            * prepared.length_squared[index_a] * prepared.length_squared[index_b]))
        {
            return false;
        }
        // offset = -dot(normal, point) 只翻符号位，取负还原后与原 `dot(normal, point)` 逐位相同
        const float term_a = -prepared.halfspaces[index_a].offset;
        const float term_b = -prepared.halfspaces[index_b].offset;
        const Vec3 point_vector = (normal_b.cross(direction) * term_a + direction.cross(normal_a) * term_b) / direction_sq;
        if (!geo_all_finite(point_vector))
        {
            return false;
        }
        out_origin = Position{ point_vector.x(), point_vector.y(), point_vector.z() };
        out_direction = direction;
        return true;
    }

    /**
     *  @brief 三张平面的交点解算（预计算视图版）
     *  @note 与 `frustum_triple_point` 同式同序：法向、`|normal|²` 与 `dot(normal, point)` 取自预计算视图
     */
    constexpr bool frustum_triple_point_prepared(const frustum_prepared_3d& prepared, std::size_t index_a, std::size_t index_b, std::size_t index_c,
                                                 Position& out_point) noexcept
    {
        using ::ID::Math::Detail::abs_value;
        using ::ID::Math::Detail::geo_all_finite;
        using ::ID::Math::Detail::sqrt;
        const Vec3& normal_a = prepared.halfspaces[index_a].normal;
        const Vec3& normal_b = prepared.halfspaces[index_b].normal;
        const Vec3& normal_c = prepared.halfspaces[index_c].normal;
        const Vec3 cross_bc = normal_b.cross(normal_c);
        const float determinant = normal_a.dot(cross_bc);
        const float singular_limit = kGeometryRelativeEpsilon * sqrt(prepared.length_squared[index_a]
                                                                     * prepared.length_squared[index_b]
                                                                     * prepared.length_squared[index_c]);
        if (!(abs_value(determinant) > singular_limit))
        {
            return false;
        }
        const float term_a = -prepared.halfspaces[index_a].offset;
        const float term_b = -prepared.halfspaces[index_b].offset;
        const float term_c = -prepared.halfspaces[index_c].offset;
        const Vec3 point_vector = (cross_bc * term_a
                                 + normal_c.cross(normal_a) * term_b
                                 + normal_a.cross(normal_b) * term_c) / determinant;
        if (!geo_all_finite(point_vector))
        {
            return false;
        }
        out_point = Position{ point_vector.x(), point_vector.y(), point_vector.z() };
        return true;
    }

    /**
     *  @brief 视锥点最近点的候选枚举核：六个面投影、每对平面的交线、三平面交点依次提交
     *  @param frustum 视锥体（取六个平面的原始 `point`，平面投影与 `PlaneCalc::closest_point` 同式）
     *  @param prepared 六面预计算视图（半空间、法向长度与裁剪阈值都取自这里）
     *  @param point 有限查询点（调用方已校验）
     *  @param tolerance 世界距离单位下的绝对容差
     *  @param inside 候选点的可行性判定（标量路径为 `frustum_inside_prepared`，运行期 SSE2 路径为批次判定）
     *  @return 查询点本身（在视锥内时）或最近的可行候选；无可行候选时返回 NaN 分量
     *  @note 候选枚举顺序与判定式与旧实现逐项相同；`inside` 由调用方给出，使标量 / 常量求值路径与
     *        SSE2 批次判定共用同一段枚举逻辑
     */
    template <typename InsideFn>
    constexpr Position frustum_closest_candidates(const Frustum& frustum, const frustum_prepared_3d& prepared,
                                                  const Position& point, float tolerance, InsideFn inside) noexcept
    {
        using ::ID::Math::Detail::geo_all_finite;
        using ::ID::Math::Detail::geo_scalar_is_finite;
        const float nan_value = frustum_nan();
        const Position failed{ nan_value, nan_value, nan_value };
        if (inside(point))
        {
            return point;
        }

        float best_distance_sq = std::numeric_limits<float>::infinity();
        Position best_point = failed;
        const auto offer = [&point, &inside, &best_distance_sq, &best_point](const Position& candidate) constexpr noexcept
        {
            if (!geo_all_finite(candidate) || !inside(candidate))
            {
                return;
            }
            const float distance_sq = (candidate - point).length_squared();
            if (distance_sq < best_distance_sq)
            {
                best_distance_sq = distance_sq;
                best_point = candidate;
            }
        };

        // ① 六个面的正交投影（平面已由 prepared.is_usable 确认非退化，投影式与 PlaneCalc 的 closest_point 相同）
        for (std::size_t index = 0; index < kFrustumPlaneCount; ++index)
        {
            const Plane<PlaneDataStructure::PointAndNormal>& plane = frustum_plane(frustum, index);
            const Vec3& normal = prepared.halfspaces[index].normal;
            const float signed_term = normal.dot(point - plane.point);
            const float denominator = normal.dot(normal);
            offer(point - normal * (signed_term / denominator));
        }
        // ② 每对平面的交线裁剪成区间后取区间上离 point 最近的点
        const float infinity = std::numeric_limits<float>::infinity();
        for (std::size_t index_a = 0; index_a < kFrustumPlaneCount; ++index_a)
        {
            for (std::size_t index_b = index_a + 1; index_b < kFrustumPlaneCount; ++index_b)
            {
                Position origin{};
                Vec3 direction{};
                if (!frustum_line_of_planes_prepared(prepared, index_a, index_b, origin, direction))
                {
                    continue;
                }
                float t_near = 0.0f;
                float t_far = 0.0f;
                if (!frustum_clip_interval(prepared.halfspaces, kFrustumPlaneCount, origin, direction, -infinity, infinity, tolerance, t_near, t_far, prepared.length))
                {
                    continue;
                }
                const float length_sq = direction.length_squared();
                if (!(length_sq > 0.0f))
                {
                    continue;
                }
                float parameter = (point - origin).dot(direction) / length_sq;
                if (parameter < t_near)
                {
                    parameter = t_near;
                }
                else if (parameter > t_far)
                {
                    parameter = t_far;
                }
                if (!geo_scalar_is_finite(parameter))
                {
                    continue;
                }
                offer(origin + direction * parameter);
            }
        }
        // ③ 三平面交点（凸多面体的顶点）
        for (std::size_t index_a = 0; index_a < kFrustumPlaneCount; ++index_a)
        {
            for (std::size_t index_b = index_a + 1; index_b < kFrustumPlaneCount; ++index_b)
            {
                for (std::size_t index_c = index_b + 1; index_c < kFrustumPlaneCount; ++index_c)
                {
                    Position vertex{};
                    if (frustum_triple_point_prepared(prepared, index_a, index_b, index_c, vertex))
                    {
                        offer(vertex);
                    }
                }
            }
        }

        if (!(best_distance_sq < infinity))
        {
            return failed;
        }
        return best_point;
    }

#if ID_MATH_SIMD_SSE2
    /**
     *  @brief 视锥点最近点的运行期 SSE2 路径（候选点可行性判定走 SoA 批次）
     */
    ID_FORCEINLINE Position frustum_closest_point_simd(const Frustum& frustum, const frustum_prepared_3d& prepared,
                                                      const Position& point, float tolerance) noexcept
    {
        const frustum_halfspaces_batch_3d batches = frustum_make_batches(prepared, tolerance);
        const auto inside = [&batches](const Position& candidate) noexcept
        {
            return frustum_inside_batch(batches, candidate);
        };
        return frustum_closest_candidates(frustum, prepared, point, tolerance, inside);
    }
#endif
} // namespace ID::Math::Geometry3D::Detail

namespace ID::Math::Geometry3D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Frustum& frustum) noexcept
    {
        return is_degenerate(frustum.left)
            || is_degenerate(frustum.right)
            || is_degenerate(frustum.bottom)
            || is_degenerate(frustum.top)
            || is_degenerate(frustum.near_plane)
            || is_degenerate(frustum.far_plane);
    }

    constexpr bool contains(const Frustum& frustum, const Position& point) noexcept
    {
        using ::ID::Math::Detail::geo_calc_scale_finite;
        using ::ID::Math::Detail::geo_value_is_finite;
        if (!geo_value_is_finite(point))
        {
            return false;
        }
        // 六面的半空间、长度、退化标志与 scale 一次扫描算出（原路径 `is_degenerate` / `frustum_scale` /
        // `frustum_halfspaces_with_lengths` 各扫一遍）
        const Detail::frustum_prepared_3d prepared = Detail::frustum_prepare(frustum);
        if (!prepared.is_usable)
        {
            return false;
        }
        const float scale = max(prepared.scale, geo_calc_scale_finite(point));
        return Detail::frustum_inside_prepared(prepared, point, geometry_tolerance(scale));
    }

    constexpr Position closest_point(const Frustum& frustum, const Position& point) noexcept
    {
        using ::ID::Math::Detail::geo_all_finite;
        using ::ID::Math::Detail::geo_calc_scale_finite;
        const float nan_value = Detail::frustum_nan();
        const Position failed{ nan_value, nan_value, nan_value };
        if (!geo_all_finite(point))
        {
            return failed;
        }
        // 六面的半空间、长度、退化标志与 scale 一次扫描算出（原路径扫了四遍）
        const Detail::frustum_prepared_3d prepared = Detail::frustum_prepare(frustum);
        if (!prepared.is_usable)
        {
            return failed;
        }
        // 有界检查先于 contains：无界区域的内部点不得返回点本身，与公开头「区域无界时返回 NaN」一致
        if (!Detail::frustum_is_bounded_prepared(prepared))
        {
            return failed;
        }
        const float scale = max(prepared.scale, geo_calc_scale_finite(point));
        const float tolerance = geometry_tolerance(scale);
#if ID_MATH_SIMD_SSE2
        if (!std::is_constant_evaluated())
        {
            // 候选点可行性判定（一次查询要重复几十次）走 SoA 批次，逐面同一判据
            return Detail::frustum_closest_point_simd(frustum, prepared, point, tolerance);
        }
#endif
        const auto inside = [&prepared, tolerance](const Position& candidate) constexpr noexcept
        {
            return Detail::frustum_inside_prepared(prepared, candidate, tolerance);
        };
        return Detail::frustum_closest_candidates(frustum, prepared, point, tolerance, inside);
    }

    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Position& point) noexcept
    {
        const Position nearest = closest_point(frustum, point);
        if (!::ID::Math::Detail::geo_value_is_finite(nearest))
        {
            return Detail::frustum_nan();
        }
        return (point - nearest).length_squared();
    }

    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Position& point) noexcept
    {
        return sqrt(distance_squared(frustum, point));
    }

    constexpr AABB<AABBDataStructure::MinMax> bounds_of(const Frustum& frustum) noexcept
    {
        using ::ID::Math::Detail::geo_all_finite;
        const float nan_value = Detail::frustum_nan();
        const AABB<AABBDataStructure::MinMax> failed{ Position{ nan_value, nan_value, nan_value }, Position{ nan_value, nan_value, nan_value } };
        // 六面的半空间 / 长度 / 退化标志 / scale 一次算出，有界检查与容差共用同一份
        const Detail::frustum_prepared_3d prepared = Detail::frustum_prepare(frustum);
        if (!prepared.is_usable || !Detail::frustum_is_bounded_prepared(prepared))
        {
            return failed;
        }

        Position vertices[Detail::kFrustumVertexLimit]{};
        const std::size_t count = Detail::frustum_vertices(frustum, geometry_tolerance(prepared.scale), vertices);
        if (count < 4)
        {
            return failed;
        }

        Vec3 minimum{ vertices[0].x(), vertices[0].y(), vertices[0].z() };
        Vec3 maximum = minimum;
        for (std::size_t index = 1; index < count; ++index)
        {
            const Vec3 current{ vertices[index].x(), vertices[index].y(), vertices[index].z() };
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                if (current[axis] < minimum[axis])
                {
                    minimum[axis] = current[axis];
                }
                if (current[axis] > maximum[axis])
                {
                    maximum[axis] = current[axis];
                }
            }
        }
        if (!geo_all_finite(minimum, maximum))
        {
            return failed;
        }
        return AABB<AABBDataStructure::MinMax>{ Position{ minimum[0], minimum[1], minimum[2] }, Position{ maximum[0], maximum[1], maximum[2] } };
    }
} // namespace ID::Math::Geometry3D
