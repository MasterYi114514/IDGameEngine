#pragma once

/**
 *  `Vector` 自由函数的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Container/VectorCalc.hpp` 在**末尾**包含。
 *
 *  `angle_between` / `signed_angle_2d` 依赖 `acos` / `atan2`，C++20 下不是常量表达式；
 *  它们是函数模板（`T` 与 `N` 从实参推导），因此只能留在头里，没法像 `Quaternion`
 *  那三个运行期函数一样放进 `src/` 显式实例化。
 */

#include "IDMath/Calculation/Container/VectorCalc.hpp"
#include "IDMath/Detail/ScalarMath.hpp"

#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace ID::Math::Detail
{
    // 失败通道的约定返回值：N 个分量都是 NaN
    template <typename T, std::size_t N>
    ID_FORCEINLINE constexpr Vector<T, N> vector_nan() noexcept
    {
        const T nan_value = std::numeric_limits<T>::quiet_NaN();
        Vector<T, N> result(kUninitialized);
        for (std::size_t i = 0; i < N; ++i)
        {
            result[i] = nan_value;
        }
        return result;
    }
} // namespace ID::Math::Detail

namespace ID::Math
{
    template <typename T, std::size_t N> requires IsArithmetic<T>
    ID_FORCEINLINE constexpr T dot(const Vector<T, N>& a, const Vector<T, N>& b) noexcept
    {
        return a.dot(b);
    }

    template <typename T> requires IsArithmetic<T>
    ID_FORCEINLINE constexpr Vector<T, 3> cross(const Vector<T, 3>& a, const Vector<T, 3>& b) noexcept
    {
        return a.cross(b);
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T length(const Vector<T, N>& v) noexcept
    {
        return v.length();
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T length_squared(const Vector<T, N>& v) noexcept
    {
        return v.length_squared();
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> normalize(const Vector<T, N>& v) noexcept
    {
        return v.normalized();
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> normalized_or_zero(const Vector<T, N>& v) noexcept
    {
        return v.normalized_or_zero();
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool try_normalized(const Vector<T, N>& v, Vector<T, N>& out) noexcept
    {
        return v.try_normalized(out);
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T distance(const Vector<T, N>& a, const Vector<T, N>& b) noexcept
    {
        return (a - b).length();
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T distance_squared(const Vector<T, N>& a, const Vector<T, N>& b) noexcept
    {
        return (a - b).length_squared();
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> lerp(const Vector<T, N>& from, const Vector<T, N>& to, T t) noexcept
    {
        Vector<T, N> result(kUninitialized);
        for (std::size_t i = 0; i < N; ++i)
        {
            result[i] = from[i] + (to[i] - from[i]) * t;
        }
        return result;
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> min(const Vector<T, N>& a, const Vector<T, N>& b) noexcept
    {
        Vector<T, N> result(kUninitialized);
        for (std::size_t i = 0; i < N; ++i)
        {
            result[i] = a[i] < b[i] ? a[i] : b[i];
        }
        return result;
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> max(const Vector<T, N>& a, const Vector<T, N>& b) noexcept
    {
        Vector<T, N> result(kUninitialized);
        for (std::size_t i = 0; i < N; ++i)
        {
            result[i] = a[i] > b[i] ? a[i] : b[i];
        }
        return result;
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> clamp(const Vector<T, N>& v, const Vector<T, N>& low, const Vector<T, N>& high) noexcept
    {
        Vector<T, N> result(kUninitialized);
        for (std::size_t i = 0; i < N; ++i)
        {
            result[i] = clamp(v[i], low[i], high[i]);
        }
        return result;
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> saturate(const Vector<T, N>& v) noexcept
    {
        Vector<T, N> result(kUninitialized);
        for (std::size_t i = 0; i < N; ++i)
        {
            result[i] = saturate(v[i]);
        }
        return result;
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> abs(const Vector<T, N>& v) noexcept
    {
        Vector<T, N> result(kUninitialized);
        for (std::size_t i = 0; i < N; ++i)
        {
            result[i] = abs(v[i]);
        }
        return result;
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> reflect(const Vector<T, N>& v, const Vector<T, N>& n) noexcept
    {
        return v - n * (T{ 2 } * v.dot(n));
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> refract(const Vector<T, N>& v, const Vector<T, N>& n, T eta) noexcept
    {
        // 全反射判据用标量左结合求和而不是 `Vector::dot`：4 维 float 的 `dot` 走 4 通道 SIMD
        // 平衡归约，会让 `sin2_t >= 1` 在阈值 1~2 ulp 邻域内因构建不同（SIMD / `ID_MATH_NO_SIMD`）
        // 而翻转（见 `vector_dot_left` 的说明）
        T dot_value = T{ 0 };
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            dot_value = Detail::vector_dot_left(v, n, std::make_index_sequence<N>{});
        }
        else
        {
            for (std::size_t i = 0; i < N; ++i)
            {
                dot_value += v[i] * n[i];
            }
        }
        const T cos_i = -dot_value;
        const T sin2_t = eta * eta * (T{ 1 } - cos_i * cos_i);
        if (sin2_t >= T{ 1 })
        {
            return Vector<T, N>{};
        }
        const T cos_t = Detail::sqrt(T{ 1 } - sin2_t);
        return v * eta + n * (eta * cos_i - cos_t);
    }

    // ---------------------------------------------------------------- 逐分量近似与有限性
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool is_finite(const Vector<T, N>& v) noexcept
    {
        for (std::size_t i = 0; i < N; ++i)
        {
            if (!Detail::is_finite_value(v[i]))
            {
                return false;
            }
        }
        return true;
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool approx_equal(const Vector<T, N>& a, const Vector<T, N>& b, T tolerance) noexcept
    {
        for (std::size_t i = 0; i < N; ++i)
        {
            if (!Detail::less_equal(Detail::abs_value(a[i] - b[i]), tolerance))
            {
                return false; // NaN 分量与超容差分量都走这里
            }
        }
        return true;
    }

    // ---------------------------------------------------------------- 角度与 2D 辅助
    template <typename T, std::size_t N> requires (IsDecimal<T> && (N == 2 || N == 3))
    T angle_between(const Vector<T, N>& a, const Vector<T, N>& b) noexcept
    {
        if (!is_finite(a) || !is_finite(b))
        {
            return std::numeric_limits<T>::quiet_NaN(); // 非有限输入：与公开契约一致
        }

        const T a_squared = a.length_squared();
        const T b_squared = b.length_squared();
        if (!(a_squared > T{ 0 }) || !(b_squared > T{ 0 }))
        {
            return std::numeric_limits<T>::quiet_NaN(); // 零向量
        }

        const T cosine = a.dot(b) / (Detail::sqrt(a_squared) * Detail::sqrt(b_squared));
        return std::acos(clamp(cosine, T{ -1 }, T{ 1 }));
    }

    template <typename T> requires IsDecimal<T>
    T signed_angle_2d(const Vector<T, 2>& from, const Vector<T, 2>& to) noexcept
    {
        if (!is_finite(from) || !is_finite(to))
        {
            return std::numeric_limits<T>::quiet_NaN(); // 非有限输入：与公开契约一致
        }
        if (!(from.length_squared() > T{ 0 }) || !(to.length_squared() > T{ 0 }))
        {
            return std::numeric_limits<T>::quiet_NaN(); // 零向量
        }

        const T cross_z = from[0] * to[1] - from[1] * to[0];
        const T dot_value = from[0] * to[0] + from[1] * to[1];
        return std::atan2(cross_z, dot_value); // 逆时针为正，范围 (-π, π]
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 2> perpendicular_2d(const Vector<T, 2>& v) noexcept
    {
        if (!is_finite(v))
        {
            return Detail::vector_nan<T, 2>();
        }
        return Vector<T, 2>{ -v[1], v[0] };
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> project_onto(const Vector<T, N>& v, const Vector<T, N>& onto) noexcept
    {
        if (!is_finite(v) || !is_finite(onto))
        {
            return Detail::vector_nan<T, N>();
        }
        const T scale = v.dot(onto) / onto.dot(onto);
        return onto * scale;
    }

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> reject_from(const Vector<T, N>& v, const Vector<T, N>& onto) noexcept
    {
        if (!is_finite(v) || !is_finite(onto))
        {
            return Detail::vector_nan<T, N>();
        }
        return v - project_onto(v, onto);
    }

    template <typename T> requires IsDecimal<T>
    constexpr OrthonormalBasis<T> orthonormal_basis(const Vector<T, 3>& normal) noexcept
    {
        OrthonormalBasis<T> result{};

        Vector<T, 3> unit_normal;
        if (!is_finite(normal) || !normal.try_normalized(unit_normal))
        {
            const Vector<T, 3> nan_vector = Detail::vector_nan<T, 3>();
            result.tangent = nan_vector;
            result.bitangent = nan_vector;
            return result;
        }

        // Duff 等人的分支无关构造：按法向 z 分量的符号选隐式轴，直接得到与法向正交的切向量。
        // 分母 `sign + nz` 只在 `nz == -sign` 时为 0，而 `nz == -sign` 只有 `nz == ±1` 且符号相反
        // 才可能，本式的 `sign` 取法让那种组合不出现（`nz = ±1` 时 `sign` 与 `nz` 同号）。
        const T nx = unit_normal[0];
        const T ny = unit_normal[1];
        const T nz = unit_normal[2];
        const T basis_sign = (nz >= T{ 0 }) ? T{ 1 } : T{ -1 };
        const T a = T{ -1 } / (basis_sign + nz);
        const T b = nx * ny * a;

        result.tangent = Vector<T, 3>{ T{ 1 } + basis_sign * nx * nx * a, basis_sign * b, -basis_sign * nx };
        // 由叉积给出第二切向量：保证 tangent × bitangent == normal（右手关系）且两者精确正交
        result.bitangent = unit_normal.cross(result.tangent);
        return result;
    }
} // namespace ID::Math
