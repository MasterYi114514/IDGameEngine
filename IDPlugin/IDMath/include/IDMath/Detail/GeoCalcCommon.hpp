#pragma once

/**
 *  图元运算共享的内部辅助（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  本文件是几何图元实现层的单一内部辅助来源，承载七类公共逻辑：
 *  - `geo_calc_scale`：`geometry_tolerance(scale)` 的 `scale` 口径——参与计算的全部输入数值
 *    （标量取自身绝对值，可下标类型 `Vec2` / `Vec3` / `Position` / `Quat` 取全部分量）绝对值的
 *    最大者；各公开函数文档块里 `scale` 的构成说明保持不变；`geo_calc_scale_finite` 是它在
 *    “已确认全部输入有限”热路径上的平衡归约等价版本（结果逐位一致，见其文档块）；
 *  - 有限性判据 `geo_value_is_finite` / `geo_all_finite`：供 D6 语义收敛使用，NaN 与 ±Inf 都返回
 *    `false`（可在常量表达式里求值）；
 *  - `geo_is_affine_2d`：2D 3x3 仿射矩阵判定（末行逐位等于 `(0, 0, 1)` 且全部元素有限），
 *    与 `MatrixCalc` 的 3D `is_affine` 口径一致；
 *  - 线性图元参数域辅助 `geo_clamp_parameter` / `geo_clip_interval` / `geo_bound_equal`：2D 与 3D
 *    相交层逐字相同的参数夹取、定义域求交与区间端点比较口径，只在 `IntersectCalcImpl.hpp` 里使用；
 *  - `geo_extract_triangle`：把 `Triangle` 的两种表示统一还原成三个顶点（`ThreePoints` 直接取，
 *    `PointAndEdges` 按 `vertex_a + 边` 还原），2D / 3D 共用；
 *  - `geo_sat_axis_separated`：2D / 3D SAT 共用的单轴分离判定，轴为未单位化向量、容差按 `tol * |axis|`
 *    折算，只在投影出现正间隙时才开方（避免每轴归一化除法与无谓开方），NaN 输入按分离处理（失败关闭）；
 *  - `geo_linear_ball_interval`：线性图元 × 圆 / 球的解算核（`a t² + b t + c <= 0` 与参数定义域求交）：
 *    稳定二次求根；判别式落在容差带 `[-4 a tol (2 radius + tol), 0]` 内、或 `disc > 0` 的两实根整体落在
 *    有界定义域之外时，有界定义域（`Ray` / `Segment`）取域内最近点并按 `radius + tol` 判是否命中（命中给
 *    该点单点区间）；`disc <= 0` 的无界定义域（`Line`）取切点单点；2D 圆与 3D 球共用。
 *
 *  合并说明：全部图元实现与相交层的 `scale` 折叠实现只有本文件的 `geo_calc_scale` 一份，各
 *  `XxxCalcImpl.hpp` 与 `IntersectCalcImpl.hpp` 一律引用它，不再保留本地副本。
 *
 *  谁能包含它：只允许 `Detail/XxxCalcImpl.hpp` 内部的图元实现头包含。
 */

#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Detail/ScalarMath.hpp"
#include "IDMath/Detail/Simd.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Detail
{
    /**
     *  @brief 单个标量是否有限（可在常量表达式里求值，NaN 与 ±Inf 都返回 `false`）
     *  @param value 待判定标量（浮点类型，按自身类型取 `std::numeric_limits<T>::max()` 作上下界）
     *  @return 有限时返回 `true`
     *  @note 上下界取自 `std::numeric_limits<T>::max()` 而不是固定的 `float` 上界，避免将来
     *        `double` 路径被 `float` 上界误判为 `Inf`；类型由 `static_assert` 限定为浮点标量，
     *        整数类型没有 NaN / ±Inf，传入即编译失败以免掩盖转换口径
     *  @note 用与 `±max` 的序比较而不是 `value - value == 0`：后者在 ±Inf 上会触发常量求值的
     *        非法浮点运算（Inf - Inf），此处避开该写法，运行期与常量求值语义一致
     */
    template <typename T>
    ID_FORCEINLINE constexpr bool geo_scalar_is_finite(T value) noexcept
    {
        static_assert(std::is_floating_point_v<T>, "geo_scalar_is_finite 只接受浮点标量：整数类型没有 NaN / ±Inf");
        constexpr T kMax = std::numeric_limits<T>::max();
        if (!std::is_constant_evaluated())
        {
            // 运行期：一条 `|value| <= max`（NaN 为 false、±Inf 越界为 false、±0 与次正规为 true），
            // 与常量路径的逐项比较对每个浮点取值结果相同
            return std::fabs(value) <= kMax;
        }
        return (value == value) && (value <= kMax) && (value >= -kMax);
    }

    /**
     *  @brief 绝对值幅度（供 `geometry_tolerance` 的 `scale` 折叠使用）
     *  @note 运行期用 `std::fabs`（单条位清指令），常量求值路径手写三目；NaN 两侧都是 NaN，
     *        后续 `magnitude > scale` 比较不成立仍被跳过，跳过口径不变
     */
    ID_FORCEINLINE constexpr float geo_abs_magnitude(float value) noexcept
    {
        if (!std::is_constant_evaluated())
        {
            return std::fabs(value);
        }
        return value < 0.0f ? -value : value;
    }
    /**
     *  @brief 该次调用参与计算的全部输入数值的绝对值最大值（`geometry_tolerance` 的 `scale` 口径）
     *  @param values 各输入：标量按自身绝对值，可下标类型（`Vec2` / `Vec3` / `Position` / `Quat`）按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     *  @note 行为与原先各 `XxxCalcImpl.hpp` 内的 `*_calc_scale` 完全等价：NaN 分量不参与比较、被跳过
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float geo_calc_scale(const ValueTypes&... values) noexcept
    {
        float scale = 0.0f;
        const auto accumulate = [&scale](const auto& value) constexpr noexcept
        {
            using PlainType = std::remove_cvref_t<decltype(value)>;
            if constexpr (std::is_arithmetic_v<PlainType>)
            {
                const float magnitude = geo_abs_magnitude(static_cast<float>(value));
                if (magnitude > scale)
                {
                    scale = magnitude;
                }
            }
            else
            {
                for (std::size_t i = 0; i < PlainType::kDimension; ++i)
                {
                    const float magnitude = geo_abs_magnitude(static_cast<float>(value[i]));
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

    /**
     *  @brief 两个非负幅度的较大者
     *  @param lhs / rhs 已取绝对值的幅度（前置条件：有限且非负，NaN 不在前提内）
     *  @return 较大者；两者相等时返回 `rhs`
     *  @note 只给平衡归约的定点展开使用：`a > b ? a : b` 是单条 `maxss` / `cmov`，
     *        不引入分支，也不做 NaN 跳过（NaN 跳过由 `geo_calc_scale` 承担）
     */
    ID_FORCEINLINE constexpr float geo_max_finite(float lhs, float rhs) noexcept
    {
        return lhs > rhs ? lhs : rhs;
    }

    /**
     *  @brief 单个输入的绝对值最大分量（标量 1 个，2/3/4 通道定点展开成平衡比较树）
     *  @param value 标量或带 `kDimension` 与 `operator[]` 的定长容器
     *  @return 分量绝对值的最大值；全零返回 `+0`
     *  @note 逐维展开成定长比较树而不是数组 + 循环：`geo_calc_scale_finite` 以前的定长数组 +
     *        动态长度锦标赛循环在 MSVC 32 位目标上不会被展开，会留下栈数组往返与两层循环控制；
     *        2/3/4 通道按两两合并写死，依赖链深度 `ceil(log2(kDimension))`
     */
    template <typename ValueType>
    ID_FORCEINLINE constexpr float geo_max_abs_component(const ValueType& value) noexcept
    {
        using PlainType = std::remove_cvref_t<ValueType>;
        if constexpr (std::is_arithmetic_v<PlainType>)
        {
            return geo_abs_magnitude(static_cast<float>(value));
        }
        else if constexpr (PlainType::kDimension == 2)
        {
            return geo_max_finite(geo_abs_magnitude(static_cast<float>(value[0])),
                                  geo_abs_magnitude(static_cast<float>(value[1])));
        }
        else if constexpr (PlainType::kDimension == 3)
        {
            return geo_max_finite(geo_max_finite(geo_abs_magnitude(static_cast<float>(value[0])),
                                                 geo_abs_magnitude(static_cast<float>(value[1]))),
                                  geo_abs_magnitude(static_cast<float>(value[2])));
        }
        else if constexpr (PlainType::kDimension == 4)
        {
            return geo_max_finite(geo_max_finite(geo_abs_magnitude(static_cast<float>(value[0])),
                                                 geo_abs_magnitude(static_cast<float>(value[1]))),
                                  geo_max_finite(geo_abs_magnitude(static_cast<float>(value[2])),
                                                 geo_abs_magnitude(static_cast<float>(value[3]))));
        }
        else
        {
            float scale = 0.0f;
            for (std::size_t i = 0; i < PlainType::kDimension; ++i)
            {
                const float magnitude = geo_abs_magnitude(static_cast<float>(value[i]));
                if (magnitude > scale)
                {
                    scale = magnitude;
                }
            }
            return scale;
        }
    }

    /**
     *  @brief 与 `geo_calc_scale` 同取值的定点展开版本（只给已确认输入有限的内部热路径使用）
     *  @param values 各输入：标量按自身绝对值，可下标类型按全部分量
     *  @return 最大绝对值；全零输入返回 `0`
     *  @note 有限输入下最大值与折叠次序无关，结果与 `geo_calc_scale` 逐位一致（±0 的符号差异进入
     *        `geometry_tolerance` 后被绝对值吞掉）；每个输入先按分量做平衡比较树（`geo_max_abs_component`），
     *        再在参数之间取最大，全程不落栈数组、不含运行期循环
     *  @note **前置条件：全部输入分量有限**：这里不做 `geo_calc_scale` 的“NaN 分量不参与比较”跳过，
     *        未确认有限的调用点必须继续用 `geo_calc_scale`；常量求值直接转交 `geo_calc_scale`，
     *        因此常量表达式里仍保留 NaN 跳过语义
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr float geo_calc_scale_finite(const ValueTypes&... values) noexcept
    {
        if (std::is_constant_evaluated())
        {
            return geo_calc_scale(values...);
        }
        float scale = 0.0f;
        const auto update = [&scale](const auto& value) constexpr noexcept
        {
            scale = geo_max_finite(scale, geo_max_abs_component(value));
        };
        (update(values), ...);
        return scale;
    }

    /**
     *  @brief `geometry_tolerance` 在“scale 已确认有限且非负”下的热路径同值版本
     *  @param scale 由 `geo_calc_scale` / `geo_calc_scale_finite` 给出的绝对值最大者（有限且 `>= +0`）
     *  @return `kGeometryRelativeEpsilon * max(1, |scale|)`，与 `geometry_tolerance(scale)` 逐位一致
     *  @note `geometry_tolerance` 里的 `abs(scale)` 走 `abs_value`（`value < 0 ? -value : value`），
     *        编译成比较 + 选值的多条指令；`scale` 是非负绝对值最大者时 `|scale| == scale`，
     *        这里只留 `max(1, scale)` 一条比较与一条乘法。**前置条件：`scale` 有限且非负**
     */
    ID_FORCEINLINE constexpr float geo_finite_tolerance(float scale) noexcept
    {
        return kGeometryRelativeEpsilon * (scale > 1.0f ? scale : 1.0f);
    }

    /**
     *  @brief 单精度平方根：SSE2 可用时运行期一条 `sqrtss`，否则（`ID_MATH_NO_SIMD` 与常量求值）走 `Detail::sqrt`
     *  @param value 被开方数
     *  @return 与 `std::sqrt(float)` 逐位一致的平方根（两者都是 IEEE 正确舍入）
     *  @note 只有落在阈值 / 容差依赖链上的单精度开方走本函数；MSVC x86 目标上 `std::sqrt(float)`
     *        会落到 `__libm_sse2_sqrt_precise` 的库调用，一次库调用就抵掉整条判据的开销
     */
    ID_FORCEINLINE constexpr float geo_sqrt_f32(float value) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if (!std::is_constant_evaluated())
        {
            return ::ID::Math::Detail::simd_sqrt_f32(value);
        }
#endif
        return sqrt(value);
    }

    /**
     *  @brief 单个数值 / 定长可下标对象是否全部分量有限
     *  @param value 标量或带 `kDimension` 与 `operator[]` 的对象
     *  @return NaN 与 ±Inf 返回 `false`，全部有限返回 `true`
     *  @note 分量不做窄化转换，按分量自身类型交给 `geo_scalar_is_finite` 取 `numeric_limits<T>::max()` 作上下界
     */
    template <typename ValueType>
    ID_FORCEINLINE constexpr bool geo_value_is_finite(const ValueType& value) noexcept
    {
        using PlainType = std::remove_cvref_t<ValueType>;
        if constexpr (std::is_arithmetic_v<PlainType>)
        {
            return geo_scalar_is_finite(value);
        }
        else
        {
            // 位与而不是短路与：全部分量都参与判定，运行时不产生逐分量分支
            bool finite = geo_scalar_is_finite(value[0]);
            for (std::size_t i = 1; i < PlainType::kDimension; ++i)
            {
                finite = static_cast<bool>(finite & geo_scalar_is_finite(value[i]));
            }
            return finite;
        }
    }

    /**
     *  @brief 一组数值 / 定长可下标对象是否全部分量有限
     *  @return 每个实参的每个分量都有限时返回 `true`
     */
    template <typename... ValueTypes>
    ID_FORCEINLINE constexpr bool geo_all_finite(const ValueTypes&... values) noexcept
    {
        // 位与折叠：不让短路求值在运行期产生逐参数早退分支，判定结果不变
        return static_cast<bool>((geo_value_is_finite(values) & ...));
    }

    /**
     *  @brief 2D 3x3 矩阵是否是可用的仿射变换矩阵
     *  @param matrix 待判定矩阵
     *  @return 末行逐位等于 `(0, 0, 1)` 且全部 9 个元素有限时返回 `true`
     *  @note 与 3D `is_affine` 同口径：逐位相等、不做容差，平移在最后一列；末行比较按该矩阵自身的元素类型
     */
    template <typename MatrixType>
    ID_FORCEINLINE constexpr bool geo_is_affine_2d(const MatrixType& matrix) noexcept
    {
        using PlainType = std::remove_cvref_t<MatrixType>;
        for (std::size_t row = 0; row < PlainType::kRows; ++row)
        {
            for (std::size_t col = 0; col < PlainType::kCols; ++col)
            {
                if (!geo_scalar_is_finite(matrix(row, col)))
                {
                    return false;
                }
            }
        }
        return matrix(2, 0) == 0.0f && matrix(2, 1) == 0.0f && matrix(2, 2) == 1.0f;
    }

    /**
     *  @brief 把单个参数夹到定义域 `[t_min, t_max]`，容差内越界夹到边界
     *  @param t 待检查参数（原地写回夹取后的值）
     *  @return 参数在定义域内或与边界的距离不超过 `kGeometryZeroTolerance` 时为 `true`；超出容差或 NaN 为 `false`
     *  @note 2D 与 3D 相交层共用同一份夹取口径；`t_min` / `t_max` 可以取 `±infinity`（线性图元的无界定义域）
     */
    ID_FORCEINLINE constexpr bool geo_clamp_parameter(float& t, float t_min, float t_max) noexcept
    {
        if (!(t == t))
        {
            return false;
        }
        if (t < t_min)
        {
            if (t < t_min - kGeometryZeroTolerance)
            {
                return false;
            }
            t = t_min;
        }
        else if (t > t_max)
        {
            if (t > t_max + kGeometryZeroTolerance)
            {
                return false;
            }
            t = t_max;
        }
        return true;
    }

    /**
     *  @brief 把参数区间与线性定义域求交，边界按 `kGeometryZeroTolerance` 夹取
     *  @param t_near 原区间下端（原地写回夹取后的值）
     *  @param t_far 原区间上端（原地写回夹取后的值）
     *  @return 与定义域有交（含容差内相切）时为 `true`；原区间无序、NaN 或容差外分离为 `false`
     *  @note 非有限端点不进入“比较不成立即不更新”的失败开放路径：NaN 端点被 `!(t_near <= t_far)` 直接拦下；
     *        `±infinity` 端点只有落在无界定义域内（`t_min == -infinity` 或 `t_max == infinity`，即 `Line`）
     *        时才保留，其余在下面的域比较里被判为分离并返回 `false`；调用方必须在把参数送进来之前
     *        判输入有限（`intersect_slab_*` 与各入口的 `is_degenerate` 已做）
     */
    ID_FORCEINLINE constexpr bool geo_clip_interval(float& t_near, float& t_far, float t_min, float t_max) noexcept
    {
        if (!(t_near <= t_far))
        {
            return false;
        }
        if (t_far < t_min - kGeometryZeroTolerance || t_near > t_max + kGeometryZeroTolerance)
        {
            return false;
        }
        if (t_near < t_min)
        {
            t_near = t_min;
        }
        if (t_far > t_max)
        {
            t_far = t_max;
        }
        if (t_near > t_far)
        {
            if (t_far < t_min)
            {
                t_near = t_min;
                t_far = t_min;
            }
            else if (t_near > t_max)
            {
                t_near = t_max;
                t_far = t_max;
            }
            else
            {
                return false;
            }
        }
        return true;
    }

    /**
     *  @brief 参数区间端点相等：同为无穷按精确相等，有限值按 `kGeometryZeroTolerance`
     *  @return 两参数相等或相差不超过 `kGeometryZeroTolerance` 时返回 `true`
     */
    ID_FORCEINLINE constexpr bool geo_bound_equal(float a, float b) noexcept
    {
        if (a == b)
        {
            return true;
        }
        return abs_value(a - b) <= kGeometryZeroTolerance;
    }

    /**
     *  @brief 线性图元参数与圆 / 球的相交区间（`a t² + b t + c <= 0` 的参数集合与定义域求交）
     *  @param a 方向模平方（`|direction|²`），必须为有限的严格正数
     *  @param b 二次项一次系数（`2 * offset · direction`）
     *  @param c 常数项（`|offset|² - radius²`，`offset` 为线性图元原点减圆心 / 球心）
     *  @param radius 圆半径 / 球半径
     *  @param tolerance 世界距离单位下的容差（相切判据用 `radius + tolerance`）
     *  @param t_min 参数定义域下界（`Line` 取 `-infinity`）
     *  @param t_max 参数定义域上界（`Line` / `Ray` 取 `+infinity`）
     *  @param out_t_near 成功时写回区间下端
     *  @param out_t_far 成功时写回区间上端
     *  @return 有交时为 `true`；参数非有限、方向退化、相离或与定义域无交时为 `false`（不修改出参）
     *  @note 相切判定与 `Circle`×`Circle` / `Sphere`×`Sphere` 同一相对容差口径：圆心 / 球心到线性图元
     *        （含定义域）所在点集的距离不超过 `radius + tolerance`，等价于判别式 `disc >= -4 a tol (2 r + tol)`
     *        （`disc == 4 a (r² - 距离²)`）。`disc > 0` 时用稳定二次求根（两实根互不抵消），两实根整体落在
     *        有界定义域之外时改判定义域内最近点（`clamp(-b / (2 a), t_min, t_max)`）到圆心 / 球心的距离是否
     *        不超过 `radius + tolerance`（`Line` 的无界定义域下夹取恒成功，不进入该补判）；`disc <= 0` 时取
     *        切点参数 `t0 = -b / (2 a)`：无界定义域（`Line`，`t_min`/`t_max` 为 `±infinity`）给单点区间
     *        `[t0, t0]`，有界定义域（`Ray` / `Segment`）把 `t0` 夹到定义域后按 `|offset + t d|² <= (r + tol)²`
     *        判定，命中时给该点单点区间，否则失败（切点落在定义域外时不能拿它当交点）
     */
    constexpr bool geo_linear_ball_interval(float a, float b, float c, float radius, float tolerance,
                                            float t_min, float t_max,
                                            float& out_t_near, float& out_t_far) noexcept
    {
        if (!(a > 0.0f) || !geo_all_finite(a, b, c, radius, tolerance))
        {
            return false;
        }
        const float discriminant = b * b - 4.0f * a * c;
        // (r + tol)² - r²：容差折算到判别式与定义域内最近点判据的同一增量
        const float radius_margin = tolerance * (2.0f * radius + tolerance);
        if (!(discriminant >= -4.0f * a * radius_margin))
        {
            return false;
        }

        float t_near = 0.0f;
        float t_far = 0.0f;
        bool interval_in_domain = false;
        if (discriminant > 0.0f)
        {
            // 稳定二次求根：q 与 b 同号，避免 b² ≈ 4ac 时的相消；disc > 0 时 q 恒非零（q == 0 需要 disc == 0）
            const float root = sqrt(discriminant);
            const float q = -0.5f * (b + (b >= 0.0f ? root : -root));
            const float first = q / a;
            const float second = c / q;
            t_near = first < second ? first : second;
            t_far = first < second ? second : first;
            if (!geo_all_finite(t_near, t_far))
            {
                return false;
            }
            interval_in_domain = geo_clip_interval(t_near, t_far, t_min, t_max);
        }
        if (!interval_in_domain)
        {
            // 判别式落在容差带内（disc <= 0），或两实根整体落在有界定义域之外（disc > 0 且夹取失败）：
            // 两种情况同一几何口径，都改判定义域内最近点到圆心 / 球心的距离是否在 radius + tolerance 内
            const float t_closest = -b / (2.0f * a);
            float t_inside = t_closest;
            if (t_inside < t_min)
            {
                t_inside = t_min;
            }
            else if (t_inside > t_max)
            {
                t_inside = t_max;
            }
            if (discriminant > 0.0f || t_inside != t_closest)
            {
                const float value = (a * t_inside + b) * t_inside + c - radius_margin;
                if (!(value <= 0.0f))
                {
                    return false;
                }
            }
            t_near = t_inside;
            t_far = t_inside;
            if (!geo_all_finite(t_near, t_far))
            {
                return false;
            }
            if (!geo_clip_interval(t_near, t_far, t_min, t_max))
            {
                return false;
            }
        }

        out_t_near = t_near;
        out_t_far = t_far;
        return true;
    }

    /**
     *  @brief 取三角形的三个顶点（`PointAndEdges` 按 `vertex_a + 边` 还原）
     *  @param triangle 2D 或 3D 三角形（任意表示）
     *  @param vertex_a 输出第一个顶点
     *  @param vertex_b 输出第二个顶点
     *  @param vertex_c 输出第三个顶点
     *  @note 顶点类型由调用方的出参推导（2D / 3D 各自对应的 `Position`）；本模板只按 `vertex_b` 是否存在
     *        区分两种表示，不做退化或有限性检查（调用方在入口用 `is_degenerate` 排除）
     */
    template <typename TriangleType, typename PointType>
    ID_FORCEINLINE constexpr void geo_extract_triangle(const TriangleType& triangle,
                                                       PointType& vertex_a,
                                                       PointType& vertex_b,
                                                       PointType& vertex_c) noexcept
    {
        vertex_a = triangle.vertex_a;
        if constexpr (requires { triangle.vertex_b; })
        {
            vertex_b = triangle.vertex_b;
            vertex_c = triangle.vertex_c;
        }
        else
        {
            vertex_b = vertex_a + triangle.edge_ab;
            vertex_c = vertex_a + triangle.edge_ac;
        }
    }

    /**
     *  @brief 单根 SAT 轴上的分离判定（轴未单位化，容差按 `tol * |axis|` 折算）
     *  @param min_a / max_a 第一侧在轴上的投影区间
     *  @param min_b / max_b 第二侧在轴上的投影区间
     *  @param axis_length_squared 该轴的模平方（`|axis|²`）；只在出现正间隙时才开方
     *  @param tolerance 世界距离单位下的容差（容差内相切算不分离）
     *  @return 两侧在容差外分离时为 `true`；投影重叠或间隙不超过 `tolerance * |axis|` 时为 `false`
     *  @note 投影与容差同乘 `|axis|`，与“先把轴归一化再按 `tolerance` 比较”等价，省掉每轴的归一化除法；
     *        NaN 投影按 `true`（分离）返回，使非有限输入走失败关闭路径
     */
    ID_FORCEINLINE constexpr bool geo_sat_axis_separated(float min_a, float max_a, float min_b, float max_b,
                                                         float axis_length_squared, float tolerance) noexcept
    {
        const float gap_low = min_a - max_b;
        const float gap_high = min_b - max_a;
        const float gap = gap_low > gap_high ? gap_low : gap_high;
        if (gap <= 0.0f)
        {
            return false;
        }
        return !(gap <= tolerance * sqrt(axis_length_squared));
    }
} // namespace ID::Math::Detail
