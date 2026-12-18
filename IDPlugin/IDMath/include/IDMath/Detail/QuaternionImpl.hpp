#pragma once

/**
 *  `Quaternion` 的 constexpr 实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  依赖三角函数 / 指数函数的成员（`from_axis_angle` / `try_from_axis_angle` / `from_euler_xyz` /
 *  `slerp` / `angle_between` / `to_axis_angle` / `to_euler_xyz` / `exp` / `log`）不在这里：
 *  它们进不了常量表达式，实现在 `src/Container/Quaternion.cpp`，公开头里有声明。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Container/Quaternion.hpp` 在**末尾**包含，
 *  它自己包含公开头是为了在被直接包含时也能完成声明到定义的顺序。
 */

#include "IDMath/Container/Quaternion.hpp"
#include "IDMath/Detail/ScalarMath.hpp"
#include "IDMath/Detail/Simd.hpp"

#include <cstddef>
#include <limits>
#include <type_traits>

namespace ID::Math::Detail
{
    // 四元数失败通道的约定返回值：四个分量都是 NaN
    template <typename T>
    ID_FORCEINLINE constexpr Quaternion<T> quaternion_nan() noexcept
    {
        const T nan_value = std::numeric_limits<T>::quiet_NaN();
        return Quaternion<T>{ nan_value, nan_value, nan_value, nan_value };
    }

    template <typename T>
    ID_FORCEINLINE constexpr TwistSwing<T> twist_swing_nan() noexcept
    {
        TwistSwing<T> result{};
        result.twist = quaternion_nan<T>();
        result.swing = quaternion_nan<T>();
        return result;
    }
} // namespace ID::Math::Detail

namespace ID::Math
{
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T Quaternion<T>::dot(const Quaternion& other) const noexcept
    {
        // 保持标量左结合求和 `(((p0 + p1) + p2) + p3)`，不开 4 通道 SIMD 归约：
        // `length_squared()` 直接由它得出，而四元数的失败通道（`try_normalize` / `try_normalized` /
        // `try_inverted`）、`slerp` 的小夹角阈值（`cos_theta > 1 - 1e-6`）与 `nlerp` 的最短路径
        // 符号判定（`dot < 0`）都按点积结果分支；换成平衡归约会改变阈值 1~2 ulp 邻域内的分支。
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
    ID_FORCEINLINE constexpr bool Quaternion<T>::operator==(const Quaternion& other) const noexcept
    {
        return m_data[0] == other.m_data[0] && m_data[1] == other.m_data[1]
            && m_data[2] == other.m_data[2] && m_data[3] == other.m_data[3];
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool Quaternion<T>::operator!=(const Quaternion& other) const noexcept
    {
        return !(*this == other);
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::normalized() const noexcept
    {
        const T inv_length = T{ 1 } / length();
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float>)
        {
            if (!std::is_constant_evaluated())
            {
                Quaternion result(UninitializedTag{});
                Detail::vec4_scale_f32(m_data, inv_length, result.m_data);
                return result;
            }
        }
#endif
        return Quaternion{ m_data[0] * inv_length, m_data[1] * inv_length, m_data[2] * inv_length, m_data[3] * inv_length };
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T>& Quaternion<T>::normalize() noexcept
    {
        const T inv_length = T{ 1 } / length();
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float>)
        {
            if (!std::is_constant_evaluated())
            {
                Detail::vec4_scale_f32(m_data, inv_length, m_data);
                return *this;
            }
        }
#endif
        m_data[0] *= inv_length;
        m_data[1] *= inv_length;
        m_data[2] *= inv_length;
        m_data[3] *= inv_length;
        return *this;
    }

    template <typename T> requires IsDecimal<T>
    constexpr bool Quaternion<T>::try_normalize() noexcept
    {
        const T length_sq = length_squared();
        // 写成 !(> ) 同时挡住零、次正规导致的下溢与 NaN；长度平方非有限（极大分量溢出为 inf）
        // 同样走失败通道，不把单位化写成零四元数
        if (!(length_sq > kZeroToleranceSquared) || !Detail::is_finite_value(length_sq))
        {
            return false;
        }
        const T inv_length = T{ 1 } / Detail::sqrt(length_sq);
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float>)
        {
            if (!std::is_constant_evaluated())
            {
                Detail::vec4_scale_f32(m_data, inv_length, m_data);
                return true;
            }
        }
#endif
        m_data[0] *= inv_length;
        m_data[1] *= inv_length;
        m_data[2] *= inv_length;
        m_data[3] *= inv_length;
        return true;
    }

    template <typename T> requires IsDecimal<T>
    constexpr bool Quaternion<T>::try_normalized(Quaternion& out) const noexcept
    {
        const T length_sq = length_squared();
        if (!(length_sq > kZeroToleranceSquared) || !Detail::is_finite_value(length_sq))
        {
            return false;
        }
        const T inv_length = T{ 1 } / Detail::sqrt(length_sq);
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float>)
        {
            if (!std::is_constant_evaluated())
            {
                Detail::vec4_scale_f32(m_data, inv_length, out.m_data);
                return true;
            }
        }
#endif
        out.m_data[0] = m_data[0] * inv_length;
        out.m_data[1] = m_data[1] * inv_length;
        out.m_data[2] = m_data[2] * inv_length;
        out.m_data[3] = m_data[3] * inv_length;
        return true;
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

    template <typename T> requires IsDecimal<T>
    constexpr bool Quaternion<T>::try_inverted(Quaternion& out) const noexcept
    {
        const T length_sq = length_squared();
        if (!(length_sq > kZeroToleranceSquared))
        {
            return false;
        }
        const T inv_length_squared = T{ 1 } / length_sq;
        out.m_data[0] = -m_data[0] * inv_length_squared;
        out.m_data[1] = -m_data[1] * inv_length_squared;
        out.m_data[2] = -m_data[2] * inv_length_squared;
        out.m_data[3] = m_data[3] * inv_length_squared;
        return true;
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

    // 展开成 v(1 - 2|u|²) + 2u(u·v) + 2w(u × v)：与 v + 2w(u × v) + 2u × (u × v) 代数等价，
    // 但只用一次叉积、没有中间向量，且与 to_matrix3() * v 逐项一致
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr typename Quaternion<T>::VectorType Quaternion<T>::rotate(const VectorType& v) const noexcept
    {
        const T x = m_data[0], y = m_data[1], z = m_data[2], w = m_data[3];
        const VectorType imaginary_part{ x, y, z };
        const VectorType axis_cross_v = imaginary_part.cross(v);
        const T twice_dot = T{ 2 } * (x * v[0] + y * v[1] + z * v[2]);
        const T scale_v = T{ 1 } - T{ 2 } * (x * x + y * y + z * z);
        return v * scale_v + imaginary_part * twice_dot + axis_cross_v * (T{ 2 } * w);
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

    // ---------------------------------------------------------------- 由矩阵构造
    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::from_matrix3(const Matrix3& matrix) noexcept
    {
        const T m00 = matrix(0, 0), m01 = matrix(0, 1), m02 = matrix(0, 2);
        const T m10 = matrix(1, 0), m11 = matrix(1, 1), m12 = matrix(1, 2);
        const T m20 = matrix(2, 0), m21 = matrix(2, 1), m22 = matrix(2, 2);

        if (!Detail::is_finite_value(m00) || !Detail::is_finite_value(m01) || !Detail::is_finite_value(m02)
            || !Detail::is_finite_value(m10) || !Detail::is_finite_value(m11) || !Detail::is_finite_value(m12)
            || !Detail::is_finite_value(m20) || !Detail::is_finite_value(m21) || !Detail::is_finite_value(m22))
        {
            return Detail::quaternion_nan<T>();
        }

        // Shepperd 分支：比较迹与三个对角元，选开方量最大的那一支。
        // 选定分支的开方量恒 > 1（trace > 0 时 trace + 1 > 1；对角线分支在 trace <= 0 下
        // 1 + m_ii - m_jj - m_kk > 1），因此 0.25 * s > 0.5，后续单位化不会退化。
        const T trace = m00 + m11 + m22;
        Quaternion result(UninitializedTag{});
        if (trace > T{ 0 })
        {
            const T s = Detail::sqrt(trace + T{ 1 }) * T{ 2 };
            result.m_data[3] = T{ 0.25 } * s;
            result.m_data[0] = (m21 - m12) / s;
            result.m_data[1] = (m02 - m20) / s;
            result.m_data[2] = (m10 - m01) / s;
        }
        else if (m00 > m11 && m00 > m22)
        {
            const T s = Detail::sqrt(T{ 1 } + m00 - m11 - m22) * T{ 2 };
            result.m_data[3] = (m21 - m12) / s;
            result.m_data[0] = T{ 0.25 } * s;
            result.m_data[1] = (m01 + m10) / s;
            result.m_data[2] = (m02 + m20) / s;
        }
        else if (m11 > m22)
        {
            const T s = Detail::sqrt(T{ 1 } + m11 - m00 - m22) * T{ 2 };
            result.m_data[3] = (m02 - m20) / s;
            result.m_data[0] = (m01 + m10) / s;
            result.m_data[1] = T{ 0.25 } * s;
            result.m_data[2] = (m12 + m21) / s;
        }
        else
        {
            const T s = Detail::sqrt(T{ 1 } + m22 - m00 - m11) * T{ 2 };
            result.m_data[3] = (m10 - m01) / s;
            result.m_data[0] = (m02 + m20) / s;
            result.m_data[1] = (m12 + m21) / s;
            result.m_data[2] = T{ 0.25 } * s;
        }

        // 单位化既保证输出是单位四元数，也让非正交输入的结果落在最近旋转附近
        return result.normalized();
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::from_matrix4(const Matrix4& matrix) noexcept
    {
        Matrix3 rotation(kUninitialized);
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t col = 0; col < 3; ++col)
            {
                rotation(row, col) = matrix(row, col);
            }
        }
        return from_matrix3(rotation);
    }

    // ---------------------------------------------------------------- 由方向构造
    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::from_to(const VectorType& from_direction, const VectorType& to_direction) noexcept
    {
        for (std::size_t i = 0; i < 3; ++i)
        {
            if (!Detail::is_finite_value(from_direction[i]) || !Detail::is_finite_value(to_direction[i]))
            {
                return Detail::quaternion_nan<T>();
            }
        }

        VectorType from_unit;
        VectorType to_unit;
        if (!from_direction.try_normalized(from_unit) || !to_direction.try_normalized(to_unit))
        {
            return Detail::quaternion_nan<T>(); // 零方向：最短旋转未定义
        }

        const T cos_angle = from_unit.dot(to_unit);
        const VectorType rotation_axis = from_unit.cross(to_unit);

        // 一次单位化同时覆盖同向（叉积为零、实部为 1 → 单位四元数）与一般情形；
        // 反向时实部 1 + cos 趋零、模长退化，落到下面的 180° 分支
        Quaternion candidate(rotation_axis[0], rotation_axis[1], rotation_axis[2], T{ 1 } + cos_angle);
        Quaternion unit_result;
        if (candidate.try_normalized(unit_result))
        {
            return unit_result;
        }

        // 180° 旋转的轴不唯一：取与 from 最不对齐的坐标轴 e（|from[i]| 最小的轴，
        // 相同时取编号最小者），轴为 normalize(from × e)；|cross| >= sqrt(2/3)，不会退化
        const T abs_x = Detail::abs_value(from_unit[0]);
        const T abs_y = Detail::abs_value(from_unit[1]);
        const T abs_z = Detail::abs_value(from_unit[2]);
        VectorType reference_axis;
        if (abs_x <= abs_y && abs_x <= abs_z)
        {
            reference_axis = from_unit.cross(VectorType{ T{ 1 }, T{ 0 }, T{ 0 } });
        }
        else if (abs_y <= abs_z)
        {
            reference_axis = from_unit.cross(VectorType{ T{ 0 }, T{ 1 }, T{ 0 } });
        }
        else
        {
            reference_axis = from_unit.cross(VectorType{ T{ 0 }, T{ 0 }, T{ 1 } });
        }

        VectorType half_turn_axis;
        if (!reference_axis.try_normalized(half_turn_axis))
        {
            return identity(); // 数学上不可达：单位向量与最不对齐坐标轴叉积的模长 >= sqrt(2/3)
        }
        return Quaternion{ half_turn_axis, T{ 0 } };
    }

    // ---------------------------------------------------------------- twist-swing
    template <typename T> requires IsDecimal<T>
    constexpr TwistSwing<T> Quaternion<T>::twist_swing(const VectorType& axis) const noexcept
    {
        VectorType unit_axis;
        if (!axis.try_normalized(unit_axis))
        {
            return Detail::twist_swing_nan<T>(); // 零轴、非有限轴或长度平方溢出为 inf 的轴
        }

        // 非有限四元数与零四元数都是非法输入：返回 NaN 分量
        if (!Detail::is_finite_value(m_data[0]) || !Detail::is_finite_value(m_data[1])
            || !Detail::is_finite_value(m_data[2]) || !Detail::is_finite_value(m_data[3])
            || (m_data[0] == T{ 0 } && m_data[1] == T{ 0 } && m_data[2] == T{ 0 } && m_data[3] == T{ 0 }))
        {
            return Detail::twist_swing_nan<T>();
        }

        // twist 是 q 在 (1, axis) 平面上的投影：虚部沿轴的分量 + 实部
        const VectorType imaginary_part{ m_data[0], m_data[1], m_data[2] };
        Quaternion twist_candidate(unit_axis * imaginary_part.dot(unit_axis), m_data[3]);
        Quaternion twist_unit;
        if (!twist_candidate.try_normalized(twist_unit))
        {
            // 数学奇异点：w == 0 且虚部垂直于 axis（180° 旋转，绕 axis 的扭转分量为零，
            // 投影退化为零四元数）。此时 twist 不唯一，约定可观察回退 twist = identity、swing = q
            if (m_data[3] == T{ 0 })
            {
                TwistSwing<T> singular{};
                singular.twist = identity();
                singular.swing = *this;
                return singular;
            }
            return Detail::twist_swing_nan<T>(); // 其余退化情形（零四元数已在上方返回）
        }

        // q = swing * twist → swing = q * twist⁻¹；twist 是单位四元数，逆即共轭
        TwistSwing<T> result{};
        result.twist = twist_unit;
        result.swing = *this * twist_unit.conjugate();
        return result;
    }

    template <typename T> requires IsDecimal<T>
    constexpr Quaternion<T> Quaternion<T>::nlerp(const Quaternion& from, const Quaternion& to, T t) noexcept
    {
        const Quaternion target = (from.dot(to) < T{ 0 }) ? -to : to;
        return (from * (T{ 1 } - t) + target * t).normalized();
    }
} // namespace ID::Math
