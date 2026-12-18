/**
 *  Quaternion 中依赖三角函数 / 指数函数 / 反三角函数的实现。
 *
 *  为什么在 src：`from_axis_angle` / `try_from_axis_angle` / `from_euler_xyz` / `slerp` /
 *  `angle_between` / `to_axis_angle` / `to_euler_xyz` / `exp` / `log` 依赖
 *  `sin` / `cos` / `acos` / `asin` / `atan2` / `exp`，C++20 里不是常量表达式，
 *  本来就不可能出现在常量表达式里。留在头里只会让每个包含者各自实例化一份，
 *  编译期和代码体积都是白付的代价。
 *
 *  其余成员（`identity` / `nlerp` / `conjugate` / `inverted` / `operator*` /
 *  `rotate` / `to_matrix3` / `to_matrix4` / `from_matrix3` / `from_matrix4` /
 *  `from_to` / `twist_swing` / `try_normalize` / `try_normalized` / `try_inverted`）
 *  是 `constexpr`，必须留在头里。
 *
 *  对外只有声明，所以文件末尾为 `IsDecimal` 允许的两个类型（`float` / `double`）
 *  显式实例化；其它类型过不了约束，不会被漏掉。
 */

#include "IDMath/Container/Quaternion.hpp"
#include "IDMath/Calculation/ScalarCalc.hpp"

#include <cmath>
#include <cstddef>
#include <limits>

namespace ID::Math
{
    namespace
    {
        // 万向锁判据：|sin(pitch)| 达到该阈值即按锁死处理（float 约 1 - 1.9e-6，double 约 1 - 3.6e-15）
        template <typename T>
        ID_FORCEINLINE bool is_gimbal_locked(T sin_pitch) noexcept
        {
            const T threshold = T{ 1 } - T{ 16 } * std::numeric_limits<T>::epsilon();
            return (sin_pitch >= threshold) || (sin_pitch <= -threshold);
        }

        // 四个分量都有限
        template <typename T>
        ID_FORCEINLINE bool is_finite_components(const T (&values)[4]) noexcept
        {
            return Detail::is_finite_value(values[0]) && Detail::is_finite_value(values[1])
                && Detail::is_finite_value(values[2]) && Detail::is_finite_value(values[3]);
        }
    } // namespace

    template <typename T> requires IsDecimal<T>
    Quaternion<T> Quaternion<T>::from_axis_angle(const VectorType& axis, T radians) noexcept
    {
        const VectorType unit_axis = axis.normalized();
        const T half = radians * T{ 0.5 };
        const T s = std::sin(half);
        return Quaternion(unit_axis * s, std::cos(half));
    }

    template <typename T> requires IsDecimal<T>
    bool Quaternion<T>::try_from_axis_angle(const VectorType& axis, T radians, Quaternion& out) noexcept
    {
        if (!Detail::is_finite_value(radians)
            || !Detail::is_finite_value(axis[0]) || !Detail::is_finite_value(axis[1]) || !Detail::is_finite_value(axis[2]))
        {
            return false;
        }

        VectorType unit_axis;
        if (!axis.try_normalized(unit_axis))
        {
            return false; // 零轴（长度平方不大于零阈值）
        }

        const T half = radians * T{ 0.5 };
        out = Quaternion(unit_axis * std::sin(half), std::cos(half));
        return true;
    }

    template <typename T> requires IsDecimal<T>
    Quaternion<T> Quaternion<T>::from_euler_xyz(T x_radians, T y_radians, T z_radians) noexcept
    {
        // 直接半角公式展开 Rz * Ry * Rx：3 次 sin + 3 次 cos，
        // 不再嵌套三次 from_axis_angle（省掉 3 次轴单位化与 2 次四元数乘法）
        const T half_x = x_radians * T{ 0.5 };
        const T half_y = y_radians * T{ 0.5 };
        const T half_z = z_radians * T{ 0.5 };
        const T sx = std::sin(half_x), cx = std::cos(half_x);
        const T sy = std::sin(half_y), cy = std::cos(half_y);
        const T sz = std::sin(half_z), cz = std::cos(half_z);

        return Quaternion{
            cz * cy * sx - sz * sy * cx,
            cz * sy * cx + sz * cy * sx,
            sz * cy * cx - cz * sy * sx,
            cz * cy * cx + sz * sy * sx
        };
    }

    template <typename T> requires IsDecimal<T>
    T Quaternion<T>::angle_between(const Quaternion& q1, const Quaternion& q2) noexcept
    {
        const T length_sq_1 = q1.length_squared();
        const T length_sq_2 = q2.length_squared();
        if (!(length_sq_1 > T{ 0 }) || !(length_sq_2 > T{ 0 }))
        {
            return std::numeric_limits<T>::quiet_NaN(); // 零四元数与含 NaN 的输入
        }

        // 按两者模长归一化后取 |dot|：q 与 -q 表示同一旋转，夹角取最短路径
        const T dot_value = Detail::abs_value(q1.dot(q2)) / Detail::sqrt(length_sq_1 * length_sq_2);
        // 归一化后的点积在舍入下可能略超 1，先夹到 [0, 1]；NaN 输入原样传给 acos
        return T{ 2 } * std::acos(clamp(dot_value, T{ 0 }, T{ 1 }));
    }

    template <typename T> requires IsDecimal<T>
    AxisAngle<T> Quaternion<T>::to_axis_angle() const noexcept
    {
        AxisAngle<T> result{};
        if (!is_finite_components(m_data) || !(length_squared() > T{ 0 }))
        {
            const T nan_value = std::numeric_limits<T>::quiet_NaN();
            result.axis = VectorType{ nan_value, nan_value, nan_value };
            result.angle = nan_value;
            return result;
        }

        // 实部为负时取等价表示 -q：角度因此总在 [0, π]
        const T sign = Detail::less(m_data[3], T{ 0 }) ? T{ -1 } : T{ 1 };
        const T x = sign * m_data[0];
        const T y = sign * m_data[1];
        const T z = sign * m_data[2];
        const T w = sign * m_data[3];

        // 符号不改变平方值（(±a)² 与 a² 逐位相同），虚部模长直接用原始分量算，省 3 次乘法
        const T imaginary_length = std::sqrt(m_data[0] * m_data[0] + m_data[1] * m_data[1] + m_data[2] * m_data[2]);
        result.angle = T{ 2 } * std::atan2(imaginary_length, w);
        if (imaginary_length > T{ 0 })
        {
            const T inv_length = T{ 1 } / imaginary_length;
            result.axis = VectorType{ x * inv_length, y * inv_length, z * inv_length };
        }
        else
        {
            result.axis = VectorType{ T{ 0 }, T{ 0 }, T{ 1 } }; // 零旋转：轴的约定取值
        }
        return result;
    }

    template <typename T> requires IsDecimal<T>
    EulerAngles<T> Quaternion<T>::to_euler_xyz() const noexcept
    {
        EulerAngles<T> result{};
        if (!is_finite_components(m_data) || !(length_squared() > T{ 0 }))
        {
            const T nan_value = std::numeric_limits<T>::quiet_NaN();
            result.x = nan_value;
            result.y = nan_value;
            result.z = nan_value;
            return result;
        }

        // R = Rz(z) * Ry(y) * Rx(x) 的元素，与 to_matrix3() 一致
        const T x = m_data[0], y = m_data[1], z = m_data[2], w = m_data[3];
        const T r00 = T{ 1 } - T{ 2 } * (y * y + z * z);
        const T r01 = T{ 2 } * (x * y - w * z);
        const T r02 = T{ 2 } * (x * z + w * y);
        const T r10 = T{ 2 } * (x * y + w * z);
        const T r20 = T{ 2 } * (x * z - w * y);
        const T r21 = T{ 2 } * (y * z + w * x);
        const T r22 = T{ 1 } - T{ 2 } * (x * x + y * y);

        const T sin_pitch = -r20;
        if (is_gimbal_locked(sin_pitch))
        {
            // 万向锁：yaw 取 0、pitch 取 ±π/2，roll 由剩余分量合成
            const T pitch_sign = (sin_pitch >= T{ 0 }) ? T{ 1 } : T{ -1 };
            result.z = T{ 0 };
            result.y = pitch_sign * kHalfPi<T>;
            result.x = (pitch_sign > T{ 0 }) ? std::atan2(r01, r02) : std::atan2(-r01, -r02);
            return result;
        }

        result.y = std::asin(clamp(sin_pitch, T{ -1 }, T{ 1 }));
        result.x = std::atan2(r21, r22);
        result.z = std::atan2(r10, r00);
        return result;
    }

    template <typename T> requires IsDecimal<T>
    Quaternion<T> Quaternion<T>::exp() const noexcept
    {
        if (!is_finite_components(m_data))
        {
            return Detail::quaternion_nan<T>();
        }

        const T x = m_data[0], y = m_data[1], z = m_data[2], w = m_data[3];
        const T imaginary_length = std::sqrt(x * x + y * y + z * z);
        const T real_scale = std::exp(w);
        if (!(imaginary_length > T{ 0 }))
        {
            // 虚部为 0（含零四元数）：零旋转，结果为 e^w · identity
            return Quaternion{ T{ 0 }, T{ 0 }, T{ 0 }, real_scale };
        }

        const T scale = real_scale * std::sin(imaginary_length) / imaginary_length;
        return Quaternion{ x * scale, y * scale, z * scale, real_scale * std::cos(imaginary_length) };
    }

    template <typename T> requires IsDecimal<T>
    Quaternion<T> Quaternion<T>::log() const noexcept
    {
        if (!is_finite_components(m_data))
        {
            return Detail::quaternion_nan<T>(); // 非有限输入
        }

        const T x = m_data[0], y = m_data[1], z = m_data[2], w = m_data[3];
        // 虚部模平方算一次：既用于零四元数判据（与 dot(*this) 同一左结合求和顺序），
        // 也直接开方成虚部模长，避免再算一遍 length_squared()
        const T imaginary_length_squared = x * x + y * y + z * z;
        if (!((imaginary_length_squared + w * w) > T{ 0 }))
        {
            return Detail::quaternion_nan<T>(); // 零四元数
        }

        const T imaginary_length = std::sqrt(imaginary_length_squared);
        if (!(imaginary_length > T{ 0 }))
        {
            // 虚部为 0：实部为正（零旋转）→ 零四元数；
            // 实部为负（180° 旋转、轴不确定）→ 约定轴 (1, 0, 0)
            if (w > T{ 0 })
            {
                return Quaternion{ T{ 0 }, T{ 0 }, T{ 0 }, T{ 0 } };
            }
            return Quaternion{ kPi<T>, T{ 0 }, T{ 0 }, T{ 0 } };
        }

        const T theta = std::atan2(imaginary_length, w); // 主分支，取值 [0, π]
        const T scale = theta / imaginary_length;
        return Quaternion{ x * scale, y * scale, z * scale, T{ 0 } };
    }

    template <typename T> requires IsDecimal<T>
    Quaternion<T> Quaternion<T>::slerp(const Quaternion& from, const Quaternion& to, T t) noexcept
    {
        T cos_theta = from.dot(to);
        Quaternion target = to;
        if (cos_theta < T{ 0 })
        {
            cos_theta = -cos_theta;
            target = -to;
        }

        // 精确端点：t = 0 取 from、t = 1 取最短路径目标 target（必要时为 -to），
        // 不依赖三角函数的舍入
        if (t == T{ 0 })
        {
            return from;
        }
        if (t == T{ 1 })
        {
            return target;
        }

        // 夹角极小时 sin(theta) 会下溢，直接走 nlerp 的插值式；
        // target 已按最短路径取好符号，不再调用 nlerp 里重复的点积符号判定
        if (cos_theta > T{ 1 } - T{ 1e-6 })
        {
            return (from * (T{ 1 } - t) + target * t).normalized();
        }

        // sin(θ) 由 sqrt(1 - cos²θ) 得出（本分支下 cos ∈ [0, 1 - 1e-6]，开方量恒正），
        // 再由 sin((1-t)θ) = cos(tθ)·sinθ - cosθ·sin(tθ) 得
        // w0 = cos(tθ) - cosθ·w1、w1 = sin(tθ)/sinθ：
        // 三角函数从 4 次（acos/sinθ/sin((1-t)θ)/sin(tθ)）降到 3 次（acos/sin(tθ)/cos(tθ)），
        // 除法从 2 次降到 1 次
        const T theta = std::acos(cos_theta);
        const T sin_theta = Detail::sqrt(T{ 1 } - cos_theta * cos_theta);
        const T sin_t = std::sin(t * theta);
        const T cos_t = std::cos(t * theta);
        const T w1 = sin_t / sin_theta;
        const T w0 = cos_t - cos_theta * w1;
        return from * w0 + target * w1;
    }

    // ---------------------------------------------------------------- 显式实例化
    // 公开头里只有声明，实例由本库提供。
    template Quaternion<float>  Quaternion<float>::from_axis_angle(const Vector<float, 3>& axis, float radians) noexcept;
    template Quaternion<double> Quaternion<double>::from_axis_angle(const Vector<double, 3>& axis, double radians) noexcept;

    template bool Quaternion<float>::try_from_axis_angle(const Vector<float, 3>& axis, float radians, Quaternion<float>& out) noexcept;
    template bool Quaternion<double>::try_from_axis_angle(const Vector<double, 3>& axis, double radians, Quaternion<double>& out) noexcept;

    template Quaternion<float>  Quaternion<float>::from_euler_xyz(float x_radians, float y_radians, float z_radians) noexcept;
    template Quaternion<double> Quaternion<double>::from_euler_xyz(double x_radians, double y_radians, double z_radians) noexcept;

    template float  Quaternion<float>::angle_between(const Quaternion<float>& q1, const Quaternion<float>& q2) noexcept;
    template double Quaternion<double>::angle_between(const Quaternion<double>& q1, const Quaternion<double>& q2) noexcept;

    template AxisAngle<float>  Quaternion<float>::to_axis_angle() const noexcept;
    template AxisAngle<double> Quaternion<double>::to_axis_angle() const noexcept;

    template EulerAngles<float>  Quaternion<float>::to_euler_xyz() const noexcept;
    template EulerAngles<double> Quaternion<double>::to_euler_xyz() const noexcept;

    template Quaternion<float>  Quaternion<float>::exp() const noexcept;
    template Quaternion<double> Quaternion<double>::exp() const noexcept;

    template Quaternion<float>  Quaternion<float>::log() const noexcept;
    template Quaternion<double> Quaternion<double>::log() const noexcept;

    template Quaternion<float>  Quaternion<float>::slerp(const Quaternion<float>& from, const Quaternion<float>& to, float t) noexcept;
    template Quaternion<double> Quaternion<double>::slerp(const Quaternion<double>& from, const Quaternion<double>& to, double t) noexcept;
} // namespace ID::Math
