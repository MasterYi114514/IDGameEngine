/**
 *  Quaternion 中依赖三角函数的实现。
 *
 *  为什么在 src：`from_axis_angle` / `from_euler_xyz` / `slerp` 依赖
 *  `sin` / `cos` / `acos`，C++20 里不是常量表达式，本来就不可能出现在常量表达式里。
 *  留在头里只会让每个包含者各自实例化一份，编译期和代码体积都是白付的代价。
 *
 *  其余成员（`identity` / `nlerp` / `conjugate` / `inverted` / `operator*` /
 *  `rotate` / `to_matrix3` / `to_matrix4`）是 `constexpr`，必须留在头里。
 *
 *  对外只有声明，所以文件末尾为 `IsDecimal` 允许的两个类型（`float` / `double`）
 *  显式实例化；其它类型过不了约束，不会被漏掉。
 */

#include "IDMath/Container/Quaternion.hpp"

#include <cmath>

namespace ID::Math
{
    template <typename T> requires IsDecimal<T>
    Quaternion<T> Quaternion<T>::from_axis_angle(const VectorType& axis, T radians) noexcept
    {
        const VectorType unit_axis = axis.normalized();
        const T half = radians * T{ 0.5 };
        const T s = std::sin(half);
        return Quaternion(unit_axis * s, std::cos(half));
    }

    template <typename T> requires IsDecimal<T>
    Quaternion<T> Quaternion<T>::from_euler_xyz(T x_radians, T y_radians, T z_radians) noexcept
    {
        const Quaternion qx = from_axis_angle(VectorType{ T{ 1 }, T{ 0 }, T{ 0 } }, x_radians);
        const Quaternion qy = from_axis_angle(VectorType{ T{ 0 }, T{ 1 }, T{ 0 } }, y_radians);
        const Quaternion qz = from_axis_angle(VectorType{ T{ 0 }, T{ 0 }, T{ 1 } }, z_radians);
        return qz * qy * qx;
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

        // 夹角极小时 sin(theta) 会下溢，直接走 nlerp
        if (cos_theta > T{ 1 } - T{ 1e-6 })
        {
            return nlerp(from, target, t);
        }

        const T theta = std::acos(cos_theta);
        const T sin_theta = std::sin(theta);
        const T w0 = std::sin((T{ 1 } - t) * theta) / sin_theta;
        const T w1 = std::sin(t * theta) / sin_theta;
        return from * w0 + target * w1;
    }

    // ---------------------------------------------------------------- 显式实例化
    // 公开头里只有声明，实例由本库提供。
    template Quaternion<float>  Quaternion<float>::from_axis_angle(const Vector<float, 3>& axis, float radians) noexcept;
    template Quaternion<double> Quaternion<double>::from_axis_angle(const Vector<double, 3>& axis, double radians) noexcept;

    template Quaternion<float>  Quaternion<float>::from_euler_xyz(float x_radians, float y_radians, float z_radians) noexcept;
    template Quaternion<double> Quaternion<double>::from_euler_xyz(double x_radians, double y_radians, double z_radians) noexcept;

    template Quaternion<float>  Quaternion<float>::slerp(const Quaternion<float>& from, const Quaternion<float>& to, float t) noexcept;
    template Quaternion<double> Quaternion<double>::slerp(const Quaternion<double>& from, const Quaternion<double>& to, double t) noexcept;
} // namespace ID::Math
