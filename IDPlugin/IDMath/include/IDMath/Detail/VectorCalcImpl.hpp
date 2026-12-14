#pragma once

/**
 *  `Vector` 自由函数的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/VectorCalc.hpp` 在**末尾**包含。
 */

#include "IDMath/Calculation/Container/VectorCalc.hpp"
#include "IDMath/Detail/ScalarMath.hpp"

#include <cstddef>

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
        const T cos_i = -v.dot(n);
        const T sin2_t = eta * eta * (T{ 1 } - cos_i * cos_i);
        if (sin2_t >= T{ 1 })
        {
            return Vector<T, N>{};
        }
        const T cos_t = Detail::sqrt(T{ 1 } - sin2_t);
        return v * eta + n * (eta * cos_i - cos_t);
    }
} // namespace ID::Math
