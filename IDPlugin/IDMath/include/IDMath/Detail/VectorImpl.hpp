#pragma once

/**
 *  `Vector` 的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  为什么模板的定义必须在头里：`Vector<T, N>` 的维度 `N` 是模板参数，成员函数的定义
 *  在实例化时才可见；把它们藏进 `src/` 就得为每个 `N` 显式实例化，而 `N` 的取值域是
 *  开放的（`Vector<float, 7>` 也合法）。所以“藏”指的是移出公开头、放进 `Detail/`，
 *  而不是放进翻译单元。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Container/Vector.hpp` 在**末尾**包含，
 *  它自己包含公开头是为了在被直接包含时也能完成声明到定义的顺序。
 */

#include "IDMath/Container/Vector.hpp"
#include "IDMath/Detail/ScalarMath.hpp"
#include "IDMath/Detail/Simd.hpp"

#include <type_traits>
#include <utility>

namespace ID::Math::Detail
{
    // 展开阈值：超过这个维度就退回循环，避免编译期被包展开拖垮
    inline constexpr std::size_t kMaxUnrolledDimension = 8;

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_add(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && sizeof...(I) == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Vector<T, N> result(kUninitialized);
                Detail::vec4_add_f32(a.data(), b.data(), result.data());
                return result;
            }
        }
#endif
        return Vector<T, N>{ static_cast<T>(a[I] + b[I])... };
    }

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_sub(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && sizeof...(I) == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Vector<T, N> result(kUninitialized);
                Detail::vec4_sub_f32(a.data(), b.data(), result.data());
                return result;
            }
        }
#endif
        return Vector<T, N>{ static_cast<T>(a[I] - b[I])... };
    }

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_mul(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && sizeof...(I) == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Vector<T, N> result(kUninitialized);
                Detail::vec4_mul_f32(a.data(), b.data(), result.data());
                return result;
            }
        }
#endif
        return Vector<T, N>{ static_cast<T>(a[I] * b[I])... };
    }

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_scale(const Vector<T, N>& a, T scalar, std::index_sequence<I...>) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && sizeof...(I) == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Vector<T, N> result(kUninitialized);
                Detail::vec4_scale_f32(a.data(), scalar, result.data());
                return result;
            }
        }
#endif
        return Vector<T, N>{ static_cast<T>(a[I] * scalar)... };
    }

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_div(const Vector<T, N>& a, T scalar, std::index_sequence<I...>) noexcept
    {
        return Vector<T, N>{ static_cast<T>(a[I] / scalar)... };
    }

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_negate(const Vector<T, N>& a, std::index_sequence<I...>) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && sizeof...(I) == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Vector<T, N> result(kUninitialized);
                Detail::vec4_negate_f32(a.data(), result.data());
                return result;
            }
        }
#endif
        return Vector<T, N>{ static_cast<T>(-a[I])... };
    }

    // 折叠表达式：完全展开的点积，任何优化级别下都是直线代码。
    // 4 通道 float 用 SIMD 平衡归约 `vec4_dot_f32`：本函数只服务纯数值点积（`Vector::dot`，
    // 性能指标 vector.vec4_dot），与标量左结合求和可能差最后 1~2 ulp。
    // 任何以点积结果做阈值、符号或分支判定的地方一律用下面的 `vector_dot_left`，不用本函数。
    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr T vector_dot(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && sizeof...(I) == 4)
        {
            if (!std::is_constant_evaluated())
            {
                return Detail::vec4_dot_f32(a.data(), b.data());
            }
        }
#endif
        return (T{ 0 } + ... + static_cast<T>(a[I] * b[I]));
    }

    // 标量左结合点积：按 `((0 + p0) + p1) + ...` 的顺序求和、不做 SIMD 归约，因此 SIMD 构建、
    // 标量构建与优化前实现逐位一致（含整条求和为负零时被前导 `0 +` 归成 +0、NaN / ±Inf 传播）。
    // `length_squared()` 用它算被阈值与归一化共用的长度平方：`try_normalize` / `try_normalized` /
    // `is_zero` 的成功失败，以及 `length()` / `normalized()` / `normalize()` 的取值，都直接取决于
    // 这个求和次序；换成平衡归约会让长度平方落在零阈值 1~2 ulp 邻域内的输入换分支。
    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr T vector_dot_left(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
        return (T{ 0 } + ... + static_cast<T>(a[I] * b[I]));
    }

    // 逐分量精确相等：每个分量都用 `==`（NaN 分量不相等，与 IEEE 754 一致）
    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr bool vector_equal(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && sizeof...(I) == 4)
        {
            if (!std::is_constant_evaluated())
            {
                return Detail::vec4_equal_f32(a.data(), b.data());
            }
        }
#endif
        return ((a[I] == b[I]) && ...);
    }
} // namespace ID::Math::Detail

namespace ID::Math
{
    template <typename T, std::size_t N>
    constexpr T Vector<T, N>::length_squared() const noexcept requires IsDecimal<T>
    {
        // 用标量左结合求和而不是 `vector_dot`：这条长度平方被上面的阈值与归一化入口共用，
        // 求和次序一变就会改变零阈值邻域内的分支（见 `vector_dot_left` 的说明）
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_dot_left(*this, *this, std::make_index_sequence<N>{});
        }
        else
        {
            T sum = T{ 0 };
            for (std::size_t i = 0; i < N; ++i)
            {
                sum += m_data[i] * m_data[i];
            }
            return sum;
        }
    }

    template <typename T, std::size_t N>
    constexpr T Vector<T, N>::length() const noexcept requires IsDecimal<T>
    {
        return Detail::sqrt(length_squared());
    }

    // 除以长度换成乘长度倒数：一条 divss + N 条 mulss，而不是 N 条 divss；
    // 常规量级下与逐分量除法差 ≤1 ulp，极小 / 次正规长度下倒数为 inf，结果与除法不同
    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::normalized() const noexcept requires IsDecimal<T>
    {
        const T inv_length = T{ 1 } / length();
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_scale(*this, inv_length, std::make_index_sequence<N>{});
        }
        else
        {
            Vector result(kUninitialized);
            for (std::size_t i = 0; i < N; ++i)
            {
                result.m_data[i] = m_data[i] * inv_length;
            }
            return result;
        }
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N>& Vector<T, N>::normalize() noexcept requires IsDecimal<T>
    {
        const T inv_length = T{ 1 } / length();
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && N == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Detail::vec4_scale_f32(m_data, inv_length, m_data);
                return *this;
            }
        }
#endif
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] *= inv_length;
        }
        return *this;
    }

    template <typename T, std::size_t N>
    constexpr bool Vector<T, N>::try_normalize() noexcept requires IsDecimal<T>
    {
        const T length_sq = length_squared();
        // 写成 !(> ) 同时挡住零、次正规导致的下溢与 NaN；长度平方非有限（极大分量溢出为 inf）
        // 同样走失败通道，不把单位化写成零向量
        if (!(length_sq > kZeroToleranceSquared) || !Detail::is_finite_value(length_sq))
        {
            return false;
        }
        const T inv_length = T{ 1 } / Detail::sqrt(length_sq);
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && N == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Detail::vec4_scale_f32(m_data, inv_length, m_data);
                return true;
            }
        }
#endif
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] *= inv_length;
        }
        return true;
    }

    template <typename T, std::size_t N>
    constexpr bool Vector<T, N>::try_normalized(Vector& out) const noexcept requires IsDecimal<T>
    {
        const T length_sq = length_squared();
        // 与 try_normalize 同一个阈值：零向量、次正规下溢、长度平方非有限（溢出为 inf）与 NaN
        // 都走失败通道且不写 out
        if (!(length_sq > kZeroToleranceSquared) || !Detail::is_finite_value(length_sq))
        {
            return false;
        }
        const T inv_length = T{ 1 } / Detail::sqrt(length_sq);
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            out = Detail::vector_scale(*this, inv_length, std::make_index_sequence<N>{});
        }
        else
        {
            for (std::size_t i = 0; i < N; ++i)
            {
                out.m_data[i] = m_data[i] * inv_length;
            }
        }
        return true;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::normalized_or_zero() const noexcept requires IsDecimal<T>
    {
        Vector result(kUninitialized);
        if (!try_normalized(result))
        {
            return Vector{}; // 退化输入：返回零向量（失败路径才不会多做一次清零）
        }
        return result;
    }

    template <typename T, std::size_t N>
    constexpr bool Vector<T, N>::operator==(const Vector& other) const noexcept requires IsArithmetic<T>
    {
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_equal(*this, other, std::make_index_sequence<N>{});
        }
        else
        {
            for (std::size_t i = 0; i < N; ++i)
            {
                if (!(m_data[i] == other.m_data[i]))
                {
                    return false;
                }
            }
            return true;
        }
    }

    template <typename T, std::size_t N>
    constexpr bool Vector<T, N>::operator!=(const Vector& other) const noexcept requires IsArithmetic<T>
    {
        return !(*this == other);
    }

    template <typename T, std::size_t N>
    constexpr bool Vector<T, N>::is_zero() const noexcept requires IsDecimal<T>
    {
        return Detail::less(length_squared(), kZeroToleranceSquared);
    }

    template <typename T, std::size_t N>
    constexpr T Vector<T, N>::dot(const Vector& other) const noexcept requires IsArithmetic<T>
    {
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_dot(*this, other, std::make_index_sequence<N>{});
        }
        else
        {
            T sum = T{ 0 };
            for (std::size_t i = 0; i < N; ++i)
            {
                sum += m_data[i] * other.m_data[i];
            }
            return sum;
        }
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::cross(const Vector& other) const noexcept requires (IsArithmetic<T> && N == 3)
    {
        // 不用 `Detail` 的 SSE 打包实现：3 通道向量的装载、重排与写回开销超过省下的乘减，
        // 实测比下面这段标量公式（编译器自动向量化）慢，所以运行期路径与常量求值共用同一份标量代码
        return Vector(
            m_data[1] * other.m_data[2] - m_data[2] * other.m_data[1],
            m_data[2] * other.m_data[0] - m_data[0] * other.m_data[2],
            m_data[0] * other.m_data[1] - m_data[1] * other.m_data[0]);
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::operator+(const Vector& other) const noexcept requires IsArithmetic<T>
    {
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_add(*this, other, std::make_index_sequence<N>{});
        }
        else
        {
            Vector result(kUninitialized);
            for (std::size_t i = 0; i < N; ++i)
            {
                result.m_data[i] = m_data[i] + other.m_data[i];
            }
            return result;
        }
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N>& Vector<T, N>::operator+=(const Vector& other) noexcept requires IsArithmetic<T>
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && N == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Detail::vec4_add_f32(m_data, other.m_data, m_data);
                return *this;
            }
        }
#endif
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] += other.m_data[i];
        }
        return *this;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::operator-(const Vector& other) const noexcept requires IsArithmetic<T>
    {
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_sub(*this, other, std::make_index_sequence<N>{});
        }
        else
        {
            Vector result(kUninitialized);
            for (std::size_t i = 0; i < N; ++i)
            {
                result.m_data[i] = m_data[i] - other.m_data[i];
            }
            return result;
        }
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N>& Vector<T, N>::operator-=(const Vector& other) noexcept requires IsArithmetic<T>
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && N == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Detail::vec4_sub_f32(m_data, other.m_data, m_data);
                return *this;
            }
        }
#endif
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] -= other.m_data[i];
        }
        return *this;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::operator*(const Vector& other) const noexcept requires IsArithmetic<T>
    {
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_mul(*this, other, std::make_index_sequence<N>{});
        }
        else
        {
            Vector result(kUninitialized);
            for (std::size_t i = 0; i < N; ++i)
            {
                result.m_data[i] = m_data[i] * other.m_data[i];
            }
            return result;
        }
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N>& Vector<T, N>::operator*=(const Vector& other) noexcept requires IsArithmetic<T>
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && N == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Detail::vec4_mul_f32(m_data, other.m_data, m_data);
                return *this;
            }
        }
#endif
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] *= other.m_data[i];
        }
        return *this;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::operator*(T scalar) const noexcept requires IsArithmetic<T>
    {
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_scale(*this, scalar, std::make_index_sequence<N>{});
        }
        else
        {
            Vector result(kUninitialized);
            for (std::size_t i = 0; i < N; ++i)
            {
                result.m_data[i] = m_data[i] * scalar;
            }
            return result;
        }
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N>& Vector<T, N>::operator*=(T scalar) noexcept requires IsArithmetic<T>
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && N == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Detail::vec4_scale_f32(m_data, scalar, m_data);
                return *this;
            }
        }
#endif
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] *= scalar;
        }
        return *this;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::operator/(T scalar) const noexcept requires IsArithmetic<T>
    {
        if constexpr (std::is_integral_v<T>)
        {
            // 整型的 1/scalar 会被截断成 0，必须保留真除法
            if constexpr (N <= Detail::kMaxUnrolledDimension)
            {
                return Detail::vector_div(*this, scalar, std::make_index_sequence<N>{});
            }
            else
            {
                Vector result(kUninitialized);
                for (std::size_t i = 0; i < N; ++i)
                {
                    result.m_data[i] = m_data[i] / scalar;
                }
                return result;
            }
        }
        else
        {
            // 浮点统一为乘倒数（与 operator/= 口径一致）：一条除法 + N 条乘法；
            // 常规量级与逐分量除法差 ≤1 ulp，极小 / 次正规除数下 T{ 1 } / scalar 可能溢出为 inf
            return *this * (T{ 1 } / scalar);
        }
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N>& Vector<T, N>::operator/=(T scalar) noexcept requires IsArithmetic<T>
    {
        if constexpr (std::is_integral_v<T>)
        {
            // 整型的 1/scalar 会被截断成 0，必须保留真除法
            for (std::size_t i = 0; i < N; ++i)
            {
                m_data[i] /= scalar;
            }
        }
        else
        {
            const T inv_scalar = T{ 1 } / scalar;
#if ID_MATH_SIMD_SSE2
            if constexpr (std::is_same_v<T, float> && N == 4)
            {
                if (!std::is_constant_evaluated())
                {
                    Detail::vec4_scale_f32(m_data, inv_scalar, m_data);
                    return *this;
                }
            }
#endif
            for (std::size_t i = 0; i < N; ++i)
            {
                m_data[i] *= inv_scalar;
            }
        }
        return *this;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::operator-() const noexcept requires IsArithmetic<T>
    {
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_negate(*this, std::make_index_sequence<N>{});
        }
        else
        {
            Vector result(kUninitialized);
            for (std::size_t i = 0; i < N; ++i)
            {
                result.m_data[i] = -m_data[i];
            }
            return result;
        }
    }

    // 数乘的对称形式：scalar * vector，等价于 vector * scalar
    template <typename T, std::size_t N> requires IsArithmetic<T>
    constexpr Vector<T, N> operator*(T scalar, const Vector<T, N>& vector) noexcept
    {
        return vector * scalar;
    }
} // namespace ID::Math
