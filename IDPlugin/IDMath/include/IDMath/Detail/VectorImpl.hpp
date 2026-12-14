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

#include <utility>

namespace ID::Math::Detail
{
    // 展开阈值：超过这个维度就退回循环，避免编译期被包展开拖垮
    inline constexpr std::size_t kMaxUnrolledDimension = 8;

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_add(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
        return Vector<T, N>{ static_cast<T>(a[I] + b[I])... };
    }

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_sub(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
        return Vector<T, N>{ static_cast<T>(a[I] - b[I])... };
    }

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_mul(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
        return Vector<T, N>{ static_cast<T>(a[I] * b[I])... };
    }

    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<T, N> vector_scale(const Vector<T, N>& a, T scalar, std::index_sequence<I...>) noexcept
    {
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
        return Vector<T, N>{ static_cast<T>(-a[I])... };
    }

    // 折叠表达式：完全展开的点积，任何优化级别下都是直线代码
    template <typename T, std::size_t N, std::size_t... I>
    ID_FORCEINLINE constexpr T vector_dot(const Vector<T, N>& a, const Vector<T, N>& b, std::index_sequence<I...>) noexcept
    {
        return (T{ 0 } + ... + static_cast<T>(a[I] * b[I]));
    }
} // namespace ID::Math::Detail

namespace ID::Math
{
    template <typename T, std::size_t N>
    constexpr T Vector<T, N>::length_squared() const noexcept requires IsDecimal<T>
    {
        if constexpr (N <= Detail::kMaxUnrolledDimension)
        {
            return Detail::vector_dot(*this, *this, std::make_index_sequence<N>{});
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

    // 除以长度换成乘长度倒数：一条 divss + N 条 mulss，而不是 N 条 divss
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
        // 写成 !(> ) 同时挡住零、次正规导致的下溢与 NaN
        if (!(length_sq > kZeroToleranceSquared))
        {
            return false;
        }
        const T inv_length = T{ 1 } / Detail::sqrt(length_sq);
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] *= inv_length;
        }
        return true;
    }

    template <typename T, std::size_t N>
    constexpr bool Vector<T, N>::is_zero() const noexcept requires IsDecimal<T>
    {
        return length_squared() < kZeroToleranceSquared;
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
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] *= scalar;
        }
        return *this;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::operator/(T scalar) const noexcept requires IsArithmetic<T>
    {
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
