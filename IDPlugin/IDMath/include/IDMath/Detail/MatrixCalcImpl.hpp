#pragma once

/**
 *  `Calculation/MatrixCalc.hpp` 的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  `constexpr` 入口必须让定义在调用点可见，因此定义在这里而不在 `src/`；三个
 *  `rotation_*_radians` 依赖 `std::sin` / `std::cos`，进不了常量表达式，但同样只需要一份
 *  `inline` 实现，不需要单独翻译单元。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/MatrixCalc.hpp` 在**末尾**包含。
 */

#include "IDMath/Calculation/Container/MatrixCalc.hpp"
#include "IDMath/Detail/ScalarMath.hpp"

#include <cmath>
#include <cstddef>

namespace ID::Math
{
    // ---------------------------------------------------------------- 构造
    ID_FORCEINLINE constexpr Mat4 translation(const Vec3& offset) noexcept
    {
        Mat4 result = Mat4::identity();
        result(0, 3) = offset[0];
        result(1, 3) = offset[1];
        result(2, 3) = offset[2];
        return result;
    }

    ID_FORCEINLINE constexpr Mat4 scaling(const Vec3& scale) noexcept
    {
        Mat4 result{};
        result(0, 0) = scale[0];
        result(1, 1) = scale[1];
        result(2, 2) = scale[2];
        result(3, 3) = 1.0f;
        return result;
    }

    // 三个基础旋转：右手正方向，与 Quat::from_axis_angle 的矩阵形式逐项一致。
    // 非 constexpr（依赖 sin/cos），用 inline 保证多个翻译单元只有一份定义
    inline Mat4 rotation_x_radians(float radians) noexcept
    {
        const float cosine = std::cos(radians);
        const float sine   = std::sin(radians);

        Mat4 result{};
        result(0, 0) = 1.0f;
        result(1, 1) = cosine;
        result(1, 2) = -sine;
        result(2, 1) = sine;
        result(2, 2) = cosine;
        result(3, 3) = 1.0f;
        return result;
    }

    inline Mat4 rotation_y_radians(float radians) noexcept
    {
        const float cosine = std::cos(radians);
        const float sine   = std::sin(radians);

        Mat4 result{};
        result(0, 0) = cosine;
        result(0, 2) = sine;
        result(1, 1) = 1.0f;
        result(2, 0) = -sine;
        result(2, 2) = cosine;
        result(3, 3) = 1.0f;
        return result;
    }

    inline Mat4 rotation_z_radians(float radians) noexcept
    {
        const float cosine = std::cos(radians);
        const float sine   = std::sin(radians);

        Mat4 result{};
        result(0, 0) = cosine;
        result(0, 1) = -sine;
        result(1, 0) = sine;
        result(1, 1) = cosine;
        result(2, 2) = 1.0f;
        result(3, 3) = 1.0f;
        return result;
    }

    // ---------------------------------------------------------------- 判定
    ID_FORCEINLINE constexpr bool is_affine(const Mat4& matrix) noexcept
    {
        return Detail::is_affine_matrix(matrix);
    }

    // ---------------------------------------------------------------- 点 / 方向 / 法线
    ID_FORCEINLINE constexpr bool transform_point(const Mat4& matrix, const Geometry3D::Position& point, Geometry3D::Position& out) noexcept
    {
        const Vec4 homogeneous = matrix * Vec4{ point.x(), point.y(), point.z(), 1.0f };
        const float w = homogeneous[3];

        // 写成 !(x > tol) 而不是 x <= tol：NaN 也走失败通道，不会静默写出一组 NaN 点
        if (!(Detail::abs_value(w) > kHomogeneousWTolerance))
        {
            return false;
        }

        const float inverse_w = 1.0f / w;
        out = Geometry3D::Position{ homogeneous[0] * inverse_w, homogeneous[1] * inverse_w, homogeneous[2] * inverse_w };
        return true;
    }

    ID_FORCEINLINE constexpr Geometry3D::Position transform_point(const Mat4& matrix, const Geometry3D::Position& point) noexcept
    {
        const Vec4 homogeneous = matrix * Vec4{ point.x(), point.y(), point.z(), 1.0f };
        const float w = homogeneous[3];

        if (!(Detail::abs_value(w) > kHomogeneousWTolerance))
        {
            const float nan_value = std::numeric_limits<float>::quiet_NaN();
            return Geometry3D::Position{ nan_value, nan_value, nan_value };
        }

        const float inverse_w = 1.0f / w;
        return Geometry3D::Position{ homogeneous[0] * inverse_w, homogeneous[1] * inverse_w, homogeneous[2] * inverse_w };
    }

    ID_FORCEINLINE constexpr Vec3 transform_direction(const Mat4& matrix, const Vec3& direction) noexcept
    {
        // w = 0：只有线性部分参与，平移列被乘 0 掉，不需要走齐次向量
        return Vec3{
            matrix(0, 0) * direction[0] + matrix(0, 1) * direction[1] + matrix(0, 2) * direction[2],
            matrix(1, 0) * direction[0] + matrix(1, 1) * direction[1] + matrix(1, 2) * direction[2],
            matrix(2, 0) * direction[0] + matrix(2, 1) * direction[1] + matrix(2, 2) * direction[2]
        };
    }

    ID_FORCEINLINE constexpr bool transform_normal(const Mat4& matrix, const Vec3& normal, Vec3& out) noexcept
    {
        Mat3 linear(kUninitialized);
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t col = 0; col < 3; ++col)
            {
                linear(row, col) = matrix(row, col);
            }
        }

        // 阈值口径由 Mat3::invert 决定（尺度相关的归一化行列式），这里不另设容差
        Mat3 inverse;
        if (!linear.invert(inverse))
        {
            return false;
        }

        out = inverse.transposed() * normal;
        return true;
    }
} // namespace ID::Math
