#pragma once

#include "Vector.hpp"

#include <cmath>

namespace ID::Math
{
    template <typename T, std::size_t N>
    constexpr T Vector<T, N>::length() const noexcept requires IsDecimal<T>
    {
        return std::sqrt(length_squared());
    }

    template <typename T, std::size_t N>
    constexpr T Vector<T, N>::length_squared() const noexcept requires IsDecimal<T>
    {
        T sum = 0;
        for (std::size_t i = 0; i < N; ++i)
        {
            sum += m_data[i] * m_data[i];
        }
        return sum;
    }

    // 出于性能考虑，不对 length() 做零向量检查
    template <typename T, std::size_t N>
    constexpr Vector<T, N>& Vector<T, N>::normalize() noexcept requires IsDecimal<T>
    {
        T len = length();
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] /= len;
        }
        return *this;
    }

    template <typename T, std::size_t N>
    constexpr bool Vector<T, N>::is_zero() const noexcept requires IsDecimal<T>
    {
        constexpr double epsilon_squared = 1e-12;
        return length_squared() < epsilon_squared;
    }

    template <typename T, std::size_t N>
    constexpr T Vector<T, N>::dot(const Vector& other) const noexcept requires IsArithmetic<T>
    {
        T sum = 0;
        for (std::size_t i = 0; i < N; ++i)
        {
            sum += m_data[i] * other.m_data[i];
        }
        return sum;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::cross(const Vector& other) const noexcept requires (IsArithmetic<T> && N == 3)
    {
        return Vector(
            m_data[1] * other.m_data[2] - m_data[2] * other.m_data[1],
            m_data[2] * other.m_data[0] - m_data[0] * other.m_data[2],
            m_data[0] * other.m_data[1] - m_data[1] * other.m_data[0]
        );
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::operator+(const Vector& other) const noexcept requires IsArithmetic<T>
    {
        Vector result;
        for (std::size_t i = 0; i < N; ++i)
        {
            result.m_data[i] = m_data[i] + other.m_data[i];
        }
        return result;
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
        Vector result;
        for (std::size_t i = 0; i < N; ++i)
        {
            result.m_data[i] = m_data[i] - other.m_data[i];
        }
        return result;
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
        Vector result;
        for (std::size_t i = 0; i < N; ++i)
        {
            result.m_data[i] = m_data[i] * other.m_data[i];
        }
        return result;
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
        Vector result;
        for (std::size_t i = 0; i < N; ++i)
        {
            result.m_data[i] = m_data[i] * scalar;
        }
        return result;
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
        Vector result;
        for (std::size_t i = 0; i < N; ++i)
        {
            result.m_data[i] = m_data[i] / scalar;
        }
        return result;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N>& Vector<T, N>::operator/=(T scalar) noexcept requires IsArithmetic<T>
    {
        for (std::size_t i = 0; i < N; ++i)
        {
            m_data[i] /= scalar;
        }
        return *this;
    }

    template <typename T, std::size_t N>
    constexpr Vector<T, N> Vector<T, N>::operator-() const noexcept requires IsArithmetic<T>
    {
        Vector result;
        for (std::size_t i = 0; i < N; ++i)
        {
            result.m_data[i] = -m_data[i];
        }
        return result;
    }
} // namespace CPURenderer::Math
