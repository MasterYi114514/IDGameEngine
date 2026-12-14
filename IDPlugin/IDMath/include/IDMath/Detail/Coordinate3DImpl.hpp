#pragma once

/**
 *  `Geometry3D::Coordinate` 的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  这里放 `constexpr` 成员与 `compose` / `lerp` 两个自由函数：
 *  定义必须对调用点可见，否则 `constexpr` 调用无法在编译期求值。
 *  `from_axis_angle` / `from_euler_xyz` 依赖 `sin`/`cos`，进不了常量表达式，
 *  它们在这里直接转发到 `Quat::from_axis_angle` / `Quat::from_euler_xyz`——那两份实现
 *  在 `src/Container/Quaternion.cpp`，因此调用方必须链接 `IDMath`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Geometry/3D/Coordinate.hpp` 在**末尾**包含。
 *
 *  定义都是 `constexpr`（隐式 inline），因此多个翻译单元同时包含不会重复定义。
 */

#include "IDMath/Geometry/3D/Coordinate.hpp"

#include <cstddef>

namespace ID::Math::Geometry3D::Detail
{
    /**
     *  @brief 由一组单位正交基（列向量）构造等价四元数
     *  @param x_axis 局部 +X 在 parent 空间中的方向
     *  @param y_axis 局部 +Y 在 parent 空间中的方向
     *  @param z_axis 局部 +Z 在 parent 空间中的方向
     *  @return 代表该旋转的四元数；返回前做一次单位化，吸收基向量正交化的舍入误差
     *
     *  用 Shepperd 分支：先比较 4 个候选量的对角和，取最大的分支再开方。四个分支的
     *  开方参数在选定后都远离 0，因此不会出现“迹接近 0 时精度崩塌”的经典问题。
     */
    ID_FORCEINLINE constexpr Quat quat_from_axes(const Vec3& x_axis, const Vec3& y_axis, const Vec3& z_axis) noexcept
    {
        // 行优先：(row, col) = 第 col 个基向量的第 row 个分量
        const float m00 = x_axis[0], m01 = y_axis[0], m02 = z_axis[0];
        const float m10 = x_axis[1], m11 = y_axis[1], m12 = z_axis[1];
        const float m20 = x_axis[2], m21 = y_axis[2], m22 = z_axis[2];

        const float trace = m00 + m11 + m22;
        Quat result(UninitializedTag{});

        if (trace > 0.0f)
        {
            const float s = ::ID::Math::Detail::sqrt(trace + 1.0f) * 2.0f;
            result.w() = 0.25f * s;
            result.x() = (m21 - m12) / s;
            result.y() = (m02 - m20) / s;
            result.z() = (m10 - m01) / s;
        }
        else if (m00 > m11 && m00 > m22)
        {
            const float s = ::ID::Math::Detail::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
            result.w() = (m21 - m12) / s;
            result.x() = 0.25f * s;
            result.y() = (m01 + m10) / s;
            result.z() = (m02 + m20) / s;
        }
        else if (m11 > m22)
        {
            const float s = ::ID::Math::Detail::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
            result.w() = (m02 - m20) / s;
            result.x() = (m01 + m10) / s;
            result.y() = 0.25f * s;
            result.z() = (m12 + m21) / s;
        }
        else
        {
            const float s = ::ID::Math::Detail::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
            result.w() = (m10 - m01) / s;
            result.x() = (m02 + m20) / s;
            result.y() = (m12 + m21) / s;
            result.z() = 0.25f * s;
        }

        return result.normalized();
    }
} // namespace ID::Math::Geometry3D::Detail

namespace ID::Math::Geometry3D
{
    // ---------------------------------------------------------------- 运行期构造
    ID_FORCEINLINE Coordinate Coordinate::from_axis_angle(const Position& origin, const Vec3& axis, float radians) noexcept
    {
        return Coordinate{ origin, Quat::from_axis_angle(axis, radians) };
    }

    ID_FORCEINLINE Coordinate Coordinate::from_euler_xyz(const Position& origin, float rx, float ry, float rz) noexcept
    {
        return Coordinate{ origin, Quat::from_euler_xyz(rx, ry, rz) };
    }

    // ---------------------------------------------------------------- 由方向构造
    ID_FORCEINLINE bool Coordinate::try_from_forward_up(const Position& origin, const Vec3& forward, const Vec3& up, Coordinate& out) noexcept
    {
        // 退化判据只看方向：两个输入只需长度平方为正（排除零向量与 NaN），没有绝对模长阈值，
        // 因此 `1e-7` 与 `1e7` 的同方向输入得到同一结论。方向本身是否退化由下面的夹角判定。
        if (!(forward.length_squared() > 0.0f) || !(up.length_squared() > 0.0f))
        {
            return false; // forward / up 为零向量或含 NaN（长度平方不为正）：方向未定义
        }

        const Vec3 z_axis  = forward.normalized();
        const Vec3 unit_up = up.normalized();

        // 局部 +X = up × forward：两个单位向量的叉积长度就是夹角的正弦。
        // 写成 !(x > tol) 而不是 x <= tol：NaN 与 ±inf 算出的 NaN 同样走失败通道，
        // 不会把非有限朝向写进标架（`m_orientation` 恒为单位四元数的不变量）
        const Vec3 right = unit_up.cross(z_axis);
        if (!(right.length_squared() > Vec3::kZeroToleranceSquared))
        {
            return false;
        }

        const Vec3 x_axis = right.normalized();
        const Vec3 y_axis = z_axis.cross(x_axis); // z ⊥ x 且都单位，这一步已是单位正交的 +Y

        out = Coordinate{ DirectInitTag{}, origin, Detail::quat_from_axes(x_axis, y_axis, z_axis) };
        return true;
    }

    // ---------------------------------------------------------------- 齐次矩阵
    ID_FORCEINLINE constexpr Mat4 Coordinate::to_matrix4() const noexcept
    {
        const Mat3 rotation = m_orientation.to_matrix3();

        Mat4 result(kUninitialized);
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t col = 0; col < 3; ++col)
            {
                result(row, col) = rotation(row, col);
            }
            result(row, 3) = m_origin[row];
            result(3, row) = 0.0f;
        }
        result(3, 3) = 1.0f;
        return result;
    }

    // ---------------------------------------------------------------- 组合与插值
    ID_FORCEINLINE constexpr Coordinate compose(const Coordinate& lhs, const Coordinate& rhs) noexcept
    {
        // 先把 rhs 的原点经 lhs 抬到上层，再取两个单位四元数的 Hamilton 积（先 rhs 后 lhs）
        return Coordinate{ Coordinate::DirectInitTag{}, lhs.to_parent(rhs.origin()), lhs.orientation() * rhs.orientation() };
    }

    ID_FORCEINLINE constexpr Coordinate lerp(const Coordinate& from, const Coordinate& to, float t) noexcept
    {
        return Coordinate{ Coordinate::DirectInitTag{},
                           Geometry3D::lerp(from.origin(), to.origin(), t),
                           Quat::nlerp(from.orientation(), to.orientation(), t) };
    }
} // namespace ID::Math::Geometry3D
