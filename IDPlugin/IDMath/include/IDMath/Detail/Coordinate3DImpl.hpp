#pragma once

/**
 *  `Geometry3D::BasicCoordinate<T>` 的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  这里放 `constexpr` 成员与 `compose` / `lerp` 两个自由函数：
 *  定义必须对调用点可见，否则 `constexpr` 调用无法在编译期求值。
 *  `from_axis_angle` / `from_euler_xyz` / `try_from_axis_angle` 依赖 `sin`/`cos`，进不了
 *  常量表达式，它们在这里直接转发到 `Quaternion<T>` 的对应入口——那份实现在
 *  `src/Container/Quaternion.cpp`，因此调用方必须链接 `IDMath`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Geometry/3D/Coordinate.hpp` 在**末尾**包含。
 *
 *  定义都是 `constexpr`（隐式 inline），因此多个翻译单元同时包含不会重复定义。
 */

#include "IDMath/Geometry/3D/Coordinate.hpp"
#include "IDMath/Detail/ScalarMath.hpp"

#include <cstddef>

namespace ID::Math::Geometry3D::Detail
{
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool is_finite_vector(const Vector<T, 3>& value) noexcept
    {
        return ::ID::Math::Detail::is_finite_value(value[0])
            && ::ID::Math::Detail::is_finite_value(value[1])
            && ::ID::Math::Detail::is_finite_value(value[2]);
    }

    /**
     *  @brief 由一组单位正交基（列向量）构造等价四元数
     *  @param x_axis 局部 +X 在 parent 空间中的方向
     *  @param y_axis 局部 +Y 在 parent 空间中的方向
     *  @param z_axis 局部 +Z 在 parent 空间中的方向
     *  @return 代表该旋转的单位四元数
     *
     *  直接组装成 3x3 旋转矩阵后复用 `Quaternion<T>::from_matrix3` 的 Shepperd 分支与
     *  单位化，不在这里重复一份算法。
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Quaternion<T> quaternion_from_axes(const Vector<T, 3>& x_axis,
                                                                const Vector<T, 3>& y_axis,
                                                                const Vector<T, 3>& z_axis) noexcept
    {
        // 行优先：(row, col) = 第 col 个基向量的第 row 个分量
        Matrix<T, 3, 3> rotation(kUninitialized);
        rotation(0, 0) = x_axis[0];
        rotation(0, 1) = y_axis[0];
        rotation(0, 2) = z_axis[0];
        rotation(1, 0) = x_axis[1];
        rotation(1, 1) = y_axis[1];
        rotation(1, 2) = z_axis[1];
        rotation(2, 0) = x_axis[2];
        rotation(2, 1) = y_axis[2];
        rotation(2, 2) = z_axis[2];
        return Quaternion<T>::from_matrix3(rotation);
    }
} // namespace ID::Math::Geometry3D::Detail

namespace ID::Math::Geometry3D
{
    // ---------------------------------------------------------------- 运行期构造
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE BasicCoordinate<T> BasicCoordinate<T>::from_axis_angle(const BasicPosition<T>& origin,
                                                                          const Vector<T, 3>& axis,
                                                                          T radians) noexcept
    {
        return BasicCoordinate<T>{ origin, Quaternion<T>::from_axis_angle(axis, radians) };
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE BasicCoordinate<T> BasicCoordinate<T>::from_euler_xyz(const BasicPosition<T>& origin,
                                                                         T rx,
                                                                         T ry,
                                                                         T rz) noexcept
    {
        return BasicCoordinate<T>{ origin, Quaternion<T>::from_euler_xyz(rx, ry, rz) };
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE bool BasicCoordinate<T>::try_from_axis_angle(const BasicPosition<T>& origin,
                                                                const Vector<T, 3>& axis,
                                                                T radians,
                                                                BasicCoordinate& out) noexcept
    {
        Quaternion<T> orientation;
        if (!Quaternion<T>::try_from_axis_angle(axis, radians, orientation))
        {
            return false;
        }

        out = BasicCoordinate{ DirectInitTag{}, origin, orientation };
        return true;
    }

    // ---------------------------------------------------------------- 由方向 / 基构造
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool BasicCoordinate<T>::try_from_axes(const BasicPosition<T>& origin,
                                                                    const Vector<T, 3>& x_axis,
                                                                    const Vector<T, 3>& y_axis,
                                                                    const Vector<T, 3>& z_axis,
                                                                    BasicCoordinate& out) noexcept
    {
        if (!Detail::is_finite_vector(x_axis)
            || !Detail::is_finite_vector(y_axis)
            || !Detail::is_finite_vector(z_axis))
        {
            return false; // 任一轴含 NaN / ±inf：方向未定义
        }

        Vector<T, 3> x_unit;
        if (!x_axis.try_normalized(x_unit))
        {
            return false; // 零轴（长度平方不大于零阈值）
        }

        // 对 x 做 Gram–Schmidt：减掉沿 x 的分量后归一化
        const Vector<T, 3> y_orthogonal = y_axis - x_unit * y_axis.dot(x_unit);
        Vector<T, 3> y_unit;
        if (!y_orthogonal.try_normalized(y_unit))
        {
            return false; // y 与 x 平行 / 反平行或退化
        }

        // z 轴只参与手性判定（`z_axis · (x × y) > 0`）：与“先把 z_axis 单位化再点积”同号，
        // 正则路径直接用原向量点积（省一次开方与 3 次乘法）；点积为 ±0 的极端情形再回落到
        // 单位化后的点积，保证与旧判据逐位同结论
        const T z_length_sq = z_axis.length_squared();
        if (!(z_length_sq > Vector<T, 3>::kZeroToleranceSquared) || !::ID::Math::Detail::is_finite_value(z_length_sq))
        {
            return false; // 零轴或非有限轴
        }

        const Vector<T, 3> z_unit = x_unit.cross(y_unit);
        const T z_dot = z_axis.dot(z_unit);
        bool right_handed = z_dot > T{ 0 };
        if (!right_handed && !(z_dot < T{ 0 }))
        {
            Vector<T, 3> z_reference;
            if (!z_axis.try_normalized(z_reference))
            {
                return false; // 长度平方有限且大于零阈值时不会走到这里
            }
            right_handed = z_reference.dot(z_unit) > T{ 0 };
        }
        if (!right_handed)
        {
            return false; // 与 x × y 反平行 / 垂直属左手基或退化
        }

        const Quaternion<T> orientation = Detail::quaternion_from_axes(x_unit, y_unit, z_unit);
        out = BasicCoordinate{ DirectInitTag{}, origin, orientation };
        return true;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool BasicCoordinate<T>::try_from_forward_up(const BasicPosition<T>& origin,
                                                                          const Vector<T, 3>& forward,
                                                                          const Vector<T, 3>& up,
                                                                          BasicCoordinate& out) noexcept
    {
        const T forward_len_sq = forward.length_squared();
        const T up_len_sq = up.length_squared();
        // 退化判据只看方向：两个输入只需长度平方为正且有限（排除零向量、NaN 与 ±inf），
        // 没有绝对模长阈值，因此 `1e-7` 与 `1e7` 的同方向输入得到同一结论。
        // 方向本身是否退化由下面的夹角判定。
        if (!(forward_len_sq > T{ 0 }) || !(up_len_sq > T{ 0 })
            || !::ID::Math::Detail::is_finite_value(forward_len_sq)
            || !::ID::Math::Detail::is_finite_value(up_len_sq))
        {
            return false;
        }

        const Vector<T, 3> z_axis = forward * (T{ 1 } / ::ID::Math::Detail::sqrt(forward_len_sq));

        // 局部 +X = up × forward 的方向。不先单位化 up：直接与单位 z 叉积，
        // 用 right.length_squared() / |up|² 得到单位化后的 sin²θ（省一次开方与归一化）。
        const Vector<T, 3> right = up.cross(z_axis);
        const T right_len_sq = right.length_squared();
        if (!(right_len_sq / up_len_sq > Vector<T, 3>::kZeroToleranceSquared))
        {
            return false; // 夹角过小（平行 / 反平行）或非有限
        }

        const Vector<T, 3> x_axis = right * (T{ 1 } / ::ID::Math::Detail::sqrt(right_len_sq));
        const Vector<T, 3> y_axis = z_axis.cross(x_axis); // z ⊥ x 且都单位，这一步已是单位正交的 +Y

        out = BasicCoordinate<T>{ DirectInitTag{}, origin, Detail::quaternion_from_axes(x_axis, y_axis, z_axis) };
        return true;
    }

    // ---------------------------------------------------------------- 齐次矩阵
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 4, 4> BasicCoordinate<T>::to_matrix4() const noexcept
    {
        const Matrix<T, 3, 3> rotation = m_orientation.to_matrix3();

        Matrix<T, 4, 4> result(kUninitialized);
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t col = 0; col < 3; ++col)
            {
                result(row, col) = rotation(row, col);
            }
            result(row, 3) = m_origin[row];
            result(3, row) = T{ 0 };
        }
        result(3, 3) = T{ 1 };
        return result;
    }

    // ---------------------------------------------------------------- 组合与插值
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicCoordinate<T> compose(const BasicCoordinate<T>& lhs, const BasicCoordinate<T>& rhs) noexcept
    {
        // 先把 rhs 的原点经 lhs 抬到上层，再取两个单位四元数的 Hamilton 积（先 rhs 后 lhs）
        return BasicCoordinate<T>{ typename BasicCoordinate<T>::DirectInitTag{},
                                   lhs.to_parent(rhs.origin()),
                                   lhs.orientation() * rhs.orientation() };
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicCoordinate<T> lerp(const BasicCoordinate<T>& from, const BasicCoordinate<T>& to, T t) noexcept
    {
        return BasicCoordinate<T>{ typename BasicCoordinate<T>::DirectInitTag{},
                                   Geometry3D::lerp(from.origin(), to.origin(), t),
                                   Quaternion<T>::nlerp(from.orientation(), to.orientation(), t) };
    }
} // namespace ID::Math::Geometry3D
