#pragma once

/**
 *  `Quaternion` 的 constexpr 实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  依赖三角函数的 `from_axis_angle` / `from_euler_xyz` / `slerp` 不在这里：它们进不了
 *  常量表达式，实现在 `src/Container/Quaternion.cpp`，公开头里有声明。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Container/Quaternion.hpp` 在**末尾**包含，
 *  它自己包含公开头是为了在被直接包含时也能完成声明到定义的顺序。
 */

#include "IDMath/Container/Quaternion.hpp"
#include "IDMath/Detail/ScalarMath.hpp"

#include <cstddef>

namespace ID::Math
{
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T Quaternion<T>::dot(const Quaternion& other) const noexcept
    {
        return m_data[0] * other.m_data[0] + m_data[1] * other.m_data[1]
             + m_data[2] * other.m_data[2] + m_data[3] * other.m_data[3];
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T Quaternion<T>::length_squared() const noexcept
    {
        return dot(*this);
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T Quaternion<T>::length() const noexcept
    {
        return Detail::sqrt(length_squared());
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::normalized() const noexcept
    {
        const T inv_length = T{ 1 } / length();
        return Quaternion{ m_data[0] * inv_length, m_data[1] * inv_length, m_data[2] * inv_length, m_data[3] * inv_length };
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T>& Quaternion<T>::normalize() noexcept
    {
        const T inv_length = T{ 1 } / length();
        m_data[0] *= inv_length;
        m_data[1] *= inv_length;
        m_data[2] *= inv_length;
        m_data[3] *= inv_length;
        return *this;
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::conjugate() const noexcept
    {
        return Quaternion{ -m_data[0], -m_data[1], -m_data[2], m_data[3] };
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::inverted() const noexcept
    {
        const T inv_length_squared = T{ 1 } / length_squared();
        return Quaternion{ -m_data[0] * inv_length_squared,
                           -m_data[1] * inv_length_squared,
                           -m_data[2] * inv_length_squared,
                            m_data[3] * inv_length_squared };
    }

    // Hamilton 积：q1 * q2 表示“先 q2 后 q1”
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Quaternion<T> Quaternion<T>::operator*(const Quaternion& other) const noexcept
    {
        const T ax = m_data[0], ay = m_data[1], az = m_data[2], aw = m_data[3];
        const T bx = other.m_data[0], by = other.m_data[1], bz = other.m_data[2], bw = other.m_data[3];
        return Quaternion{
            aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz
        };
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T>& Quaternion<T>::operator*=(const Quaternion& other) noexcept
    {
        return *this = *this * other;
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::operator+(const Quaternion& other) const noexcept
    {
        return Quaternion{ m_data[0] + other.m_data[0], m_data[1] + other.m_data[1],
                           m_data[2] + other.m_data[2], m_data[3] + other.m_data[3] };
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::operator-(const Quaternion& other) const noexcept
    {
        return Quaternion{ m_data[0] - other.m_data[0], m_data[1] - other.m_data[1],
                           m_data[2] - other.m_data[2], m_data[3] - other.m_data[3] };
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::operator-() const noexcept
    {
        return Quaternion{ -m_data[0], -m_data[1], -m_data[2], -m_data[3] };
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::operator*(T scalar) const noexcept
    {
        return Quaternion{ m_data[0] * scalar, m_data[1] * scalar, m_data[2] * scalar, m_data[3] * scalar };
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T>& Quaternion<T>::operator*=(T scalar) noexcept
    {
        m_data[0] *= scalar;
        m_data[1] *= scalar;
        m_data[2] *= scalar;
        m_data[3] *= scalar;
        return *this;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr typename Quaternion<T>::VectorType Quaternion<T>::rotate(const VectorType& v) const noexcept
    {
        const VectorType u{ m_data[0], m_data[1], m_data[2] };
        const VectorType t = u.cross(v) * T{ 2 };
        return v + t * m_data[3] + u.cross(t);
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr typename Quaternion<T>::Matrix3 Quaternion<T>::to_matrix3() const noexcept
    {
        const T x = m_data[0], y = m_data[1], z = m_data[2], w = m_data[3];
        const T xx = x * x, yy = y * y, zz = z * z;
        const T xy = x * y, xz = x * z, yz = y * z;
        const T wx = w * x, wy = w * y, wz = w * z;

        Matrix3 result(UninitializedTag{});
        result(0, 0) = T{ 1 } - T{ 2 } * (yy + zz);
        result(0, 1) = T{ 2 } * (xy - wz);
        result(0, 2) = T{ 2 } * (xz + wy);
        result(1, 0) = T{ 2 } * (xy + wz);
        result(1, 1) = T{ 1 } - T{ 2 } * (xx + zz);
        result(1, 2) = T{ 2 } * (yz - wx);
        result(2, 0) = T{ 2 } * (xz - wy);
        result(2, 1) = T{ 2 } * (yz + wx);
        result(2, 2) = T{ 1 } - T{ 2 } * (xx + yy);
        return result;
    }

    template <typename T> requires IsDecimal<T>
    constexpr typename Quaternion<T>::Matrix4 Quaternion<T>::to_matrix4() const noexcept
    {
        const Matrix3 r = to_matrix3();
        Matrix4 result(UninitializedTag{});
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t col = 0; col < 3; ++col)
            {
                result(row, col) = r(row, col);
            }
            result(row, 3) = T{ 0 };
            result(3, row) = T{ 0 };
        }
        result(3, 3) = T{ 1 };
        return result;
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::nlerp(const Quaternion& from, const Quaternion& to, T t) noexcept
    {
        const Quaternion target = (from.dot(to) < T{ 0 }) ? -to : to;
        return (from * (T{ 1 } - t) + target * t).normalized();
    }
} // namespace ID::Math
