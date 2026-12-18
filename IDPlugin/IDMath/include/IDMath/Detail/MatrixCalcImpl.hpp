#pragma once

/**
 *  `Calculation/Container/MatrixCalc.hpp` 的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  `constexpr` 入口必须让定义在调用点可见，因此定义在这里而不在 `src/`；依赖 `std::sin` /
 *  `std::cos` 的旋转构造进不了常量表达式，但同样只需要一份 `inline` 实现，不需要单独翻译单元。
 *
 *  法线变换复用路径：`try_normal_matrix` 是逆转置的唯一计算点，`transform_normal` 的 4x4
 *  重载与 3x3 重载都走它算出的法线矩阵，逐法线循环由调用方提前算一次再批量乘。
 *
 *  内联口径：短小的单表达式入口标 `ID_FORCEINLINE`；函数体较大的 `try_decompose_trs`
 *  （3 次开方 + 正交基还原 + `from_matrix3`）、`try_normal_matrix`（3x3 求逆）与转发型 4x4
 *  `transform_normal` 只写 `constexpr`（隐式 inline），不强制内联，避免把大函数体撑进每个调用点。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Container/MatrixCalc.hpp` 在**末尾**包含。
 */

#include "IDMath/Calculation/Container/MatrixCalc.hpp"
#include "IDMath/Detail/ScalarMath.hpp"
#include "IDMath/Detail/Simd.hpp"

#include <cmath>
#include <cstddef>
#include <type_traits>

namespace ID::Math
{
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T homogeneous_w_tolerance() noexcept
    {
        return T{ 4 } * std::numeric_limits<T>::epsilon();
    }

    // ---------------------------------------------------------------- 3D 构造
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 4, 4> translation(const Vector<T, 3>& offset) noexcept
    {
        Matrix<T, 4, 4> result = Matrix<T, 4, 4>::identity();
        result(0, 3) = offset[0];
        result(1, 3) = offset[1];
        result(2, 3) = offset[2];
        return result;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 4, 4> scaling(const Vector<T, 3>& scale) noexcept
    {
        Matrix<T, 4, 4> result{};
        result(0, 0) = scale[0];
        result(1, 1) = scale[1];
        result(2, 2) = scale[2];
        result(3, 3) = T{ 1 };
        return result;
    }

    // 三个基础旋转：右手正方向，与 Quaternion<T>::from_axis_angle 的矩阵形式逐项一致。
    // 非 constexpr（依赖 sin/cos），用 inline 保证多个翻译单元只有一份定义
    template <typename T> requires IsDecimal<T>
    inline Matrix<T, 4, 4> rotation_x_radians(T radians) noexcept
    {
        const T cosine = std::cos(radians);
        const T sine   = std::sin(radians);

        Matrix<T, 4, 4> result{};
        result(0, 0) = T{ 1 };
        result(1, 1) = cosine;
        result(1, 2) = -sine;
        result(2, 1) = sine;
        result(2, 2) = cosine;
        result(3, 3) = T{ 1 };
        return result;
    }

    template <typename T> requires IsDecimal<T>
    inline Matrix<T, 4, 4> rotation_y_radians(T radians) noexcept
    {
        const T cosine = std::cos(radians);
        const T sine   = std::sin(radians);

        Matrix<T, 4, 4> result{};
        result(0, 0) = cosine;
        result(0, 2) = sine;
        result(1, 1) = T{ 1 };
        result(2, 0) = -sine;
        result(2, 2) = cosine;
        result(3, 3) = T{ 1 };
        return result;
    }

    template <typename T> requires IsDecimal<T>
    inline Matrix<T, 4, 4> rotation_z_radians(T radians) noexcept
    {
        const T cosine = std::cos(radians);
        const T sine   = std::sin(radians);

        Matrix<T, 4, 4> result{};
        result(0, 0) = cosine;
        result(0, 1) = -sine;
        result(1, 0) = sine;
        result(1, 1) = cosine;
        result(2, 2) = T{ 1 };
        result(3, 3) = T{ 1 };
        return result;
    }

    template <typename T> requires IsDecimal<T>
    inline Matrix<T, 4, 4> rotation_axis_angle(const Vector<T, 3>& axis, T radians) noexcept
    {
        // 轴单位化：零轴得到 inf 倒数，0 * inf 产生 NaN 分量（文档化的前置条件违背行为）
        const T inv_length = T{ 1 } / Detail::sqrt(axis.length_squared());
        const T x = axis[0] * inv_length;
        const T y = axis[1] * inv_length;
        const T z = axis[2] * inv_length;

        const T cosine = std::cos(radians);
        const T sine   = std::sin(radians);
        const T one_minus_cosine = T{ 1 } - cosine;

        // Rodrigues 公式：I + sinθ·K + (1 - cosθ)·K²（列向量、右手正方向）
        Matrix<T, 4, 4> result{};
        result(0, 0) = cosine + x * x * one_minus_cosine;
        result(0, 1) = x * y * one_minus_cosine - z * sine;
        result(0, 2) = x * z * one_minus_cosine + y * sine;
        result(1, 0) = y * x * one_minus_cosine + z * sine;
        result(1, 1) = cosine + y * y * one_minus_cosine;
        result(1, 2) = y * z * one_minus_cosine - x * sine;
        result(2, 0) = z * x * one_minus_cosine - y * sine;
        result(2, 1) = z * y * one_minus_cosine + x * sine;
        result(2, 2) = cosine + z * z * one_minus_cosine;
        result(3, 3) = T{ 1 };
        return result;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 4, 4> rotation_quaternion(const Quaternion<T>& orientation) noexcept
    {
        return orientation.to_matrix4();
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 4, 4> compose_trs(const Trs<T>& trs) noexcept
    {
        // T * R * S：R * S 的每一列是 R 的对应列乘以该轴缩放分量，T 只写平移列
        const Matrix<T, 3, 3> rotation = trs.rotation.to_matrix3();

        Matrix<T, 4, 4> result(kUninitialized);
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t col = 0; col < 3; ++col)
            {
                result(row, col) = rotation(row, col) * trs.scale[col];
            }
            result(row, 3) = trs.translation[row];
            result(3, row) = T{ 0 };
        }
        result(3, 3) = T{ 1 };
        return result;
    }

    template <typename T> requires IsDecimal<T>
    constexpr bool try_decompose_trs(const Matrix<T, 4, 4>& matrix, Trs<T>& out) noexcept
    {
        if (!is_affine(matrix))
        {
            return false; // 非仿射或含非有限元素
        }

        // 线性部分的三列：列向量语义下 M * p 的第 j 列就是 R * S 的第 j 列
        const Vector<T, 3> column0{ matrix(0, 0), matrix(1, 0), matrix(2, 0) };
        const Vector<T, 3> column1{ matrix(0, 1), matrix(1, 1), matrix(2, 1) };
        const Vector<T, 3> column2{ matrix(0, 2), matrix(1, 2), matrix(2, 2) };

        const T length_sq0 = column0.length_squared();
        const T length_sq1 = column1.length_squared();
        const T length_sq2 = column2.length_squared();
        if (!(length_sq0 > T{ 0 }) || !(length_sq1 > T{ 0 }) || !(length_sq2 > T{ 0 })
            || !Detail::is_finite_value(length_sq0)
            || !Detail::is_finite_value(length_sq1)
            || !Detail::is_finite_value(length_sq2))
        {
            return false; // 零列（零缩放退化）或长度平方非有限
        }

        const T length0 = Detail::sqrt(length_sq0);
        const T length1 = Detail::sqrt(length_sq1);
        const T length2 = Detail::sqrt(length_sq2);
        const Vector<T, 3> unit0 = column0 * (T{ 1 } / length0);
        const Vector<T, 3> unit1 = column1 * (T{ 1 } / length1);
        const Vector<T, 3> unit2 = column2 * (T{ 1 } / length2);

        // 无剪切判据：三列单位向量的两两点积必须为 0（容差复用矩阵求逆的相对阈值）
        const T tolerance = Matrix<T, 3, 3>::kRelativeEpsilon;
        if (!Detail::less_equal(Detail::abs_value(unit0.dot(unit1)), tolerance)
            || !Detail::less_equal(Detail::abs_value(unit0.dot(unit2)), tolerance)
            || !Detail::less_equal(Detail::abs_value(unit1.dot(unit2)), tolerance))
        {
            return false;
        }

        // 反射统一归到 scale.x 的符号：det < 0 时 scale.x 取负，旋转列同步取反保持 det(R)=+1
        const T handedness = unit0.dot(unit1.cross(unit2));
        const T x_sign = Detail::less(handedness, T{ 0 }) ? T{ -1 } : T{ 1 };

        Matrix<T, 3, 3> rotation(kUninitialized);
        const Vector<T, 3> rotation_x = unit0 * x_sign;
        rotation(0, 0) = rotation_x[0];
        rotation(1, 0) = rotation_x[1];
        rotation(2, 0) = rotation_x[2];
        rotation(0, 1) = unit1[0];
        rotation(1, 1) = unit1[1];
        rotation(2, 1) = unit1[2];
        rotation(0, 2) = unit2[0];
        rotation(1, 2) = unit2[1];
        rotation(2, 2) = unit2[2];

        Trs<T> result{};
        result.translation = Vector<T, 3>{ matrix(0, 3), matrix(1, 3), matrix(2, 3) };
        result.rotation = Quaternion<T>::from_matrix3(rotation);
        result.scale = Vector<T, 3>{ x_sign * length0, length1, length2 };

        out = result;
        return true;
    }

    // ---------------------------------------------------------------- 2D 仿射
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 3, 3> translation_2d(const Vector<T, 2>& offset) noexcept
    {
        Matrix<T, 3, 3> result = Matrix<T, 3, 3>::identity();
        result(0, 2) = offset[0];
        result(1, 2) = offset[1];
        return result;
    }

    template <typename T> requires IsDecimal<T>
    inline Matrix<T, 3, 3> rotation_2d_radians(T radians) noexcept
    {
        const T cosine = std::cos(radians);
        const T sine   = std::sin(radians);

        Matrix<T, 3, 3> result{};
        result(0, 0) = cosine;
        result(0, 1) = -sine;
        result(1, 0) = sine;
        result(1, 1) = cosine;
        result(2, 2) = T{ 1 };
        return result;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 3, 3> scaling_2d(const Vector<T, 2>& scale) noexcept
    {
        Matrix<T, 3, 3> result{};
        result(0, 0) = scale[0];
        result(1, 1) = scale[1];
        result(2, 2) = T{ 1 };
        return result;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool transform_point(const Matrix<T, 3, 3>& matrix,
                                                  const Geometry2D::BasicPosition<T>& point,
                                                  Geometry2D::BasicPosition<T>& out) noexcept
    {
        const T x = point.x();
        const T y = point.y();
        const T homogeneous_x = matrix(0, 0) * x + matrix(0, 1) * y + matrix(0, 2);
        const T homogeneous_y = matrix(1, 0) * x + matrix(1, 1) * y + matrix(1, 2);
        const T w = matrix(2, 0) * x + matrix(2, 1) * y + matrix(2, 2);

        // 写成 !(x > tol) 而不是 x <= tol：NaN 也走失败通道，不会静默写出一组 NaN 点
        if (!(Detail::abs_compare(w) > homogeneous_w_tolerance<T>()))
        {
            return false;
        }

        const T inverse_w = T{ 1 } / w;
        out = Geometry2D::BasicPosition<T>{ homogeneous_x * inverse_w, homogeneous_y * inverse_w };
        return true;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Geometry2D::BasicPosition<T> transform_point(const Matrix<T, 3, 3>& matrix,
                                                                          const Geometry2D::BasicPosition<T>& point) noexcept
    {
        const T x = point.x();
        const T y = point.y();
        const T homogeneous_x = matrix(0, 0) * x + matrix(0, 1) * y + matrix(0, 2);
        const T homogeneous_y = matrix(1, 0) * x + matrix(1, 1) * y + matrix(1, 2);
        const T w = matrix(2, 0) * x + matrix(2, 1) * y + matrix(2, 2);

        if (!(Detail::abs_compare(w) > homogeneous_w_tolerance<T>()))
        {
            const T nan_value = std::numeric_limits<T>::quiet_NaN();
            return Geometry2D::BasicPosition<T>{ nan_value, nan_value };
        }

        const T inverse_w = T{ 1 } / w;
        return Geometry2D::BasicPosition<T>{ homogeneous_x * inverse_w, homogeneous_y * inverse_w };
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 2> transform_direction(const Matrix<T, 3, 3>& matrix, const Vector<T, 2>& direction) noexcept
    {
        // w = 0：只有左上 2x2 线性部分参与，平移列被乘 0 掉
        return Vector<T, 2>{
            matrix(0, 0) * direction[0] + matrix(0, 1) * direction[1],
            matrix(1, 0) * direction[0] + matrix(1, 1) * direction[1]
        };
    }

    // ---------------------------------------------------------------- 3D 判定与变换
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool is_affine(const Matrix<T, 4, 4>& matrix) noexcept
    {
        return Detail::is_affine_matrix(matrix);
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool transform_point(const Matrix<T, 4, 4>& matrix,
                                                  const Geometry3D::BasicPosition<T>& point,
                                                  Geometry3D::BasicPosition<T>& out) noexcept
    {
        const T x = point.x();
        const T y = point.y();
        const T z = point.z();
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float>)
        {
            if (!std::is_constant_evaluated())
            {
                const __m128 result = Detail::mat4_mul_point3_ps(matrix.data(), x, y, z);
                // w 直接从寄存器取（不经过栈数组往返），判据仍是 !(abs(w) > tol)：NaN 走失败通道
                const float w = _mm_cvtss_f32(_mm_shuffle_ps(result, result, _MM_SHUFFLE(3, 3, 3, 3)));
                if (!(Detail::abs_compare(w) > homogeneous_w_tolerance<float>()))
                {
                    return false;
                }
                const float inverse_w = 1.0f / w;
                const __m128 scaled = _mm_mul_ps(result, _mm_set1_ps(inverse_w));
                out = Geometry3D::BasicPosition<float>{ _mm_cvtss_f32(scaled),
                                                        _mm_cvtss_f32(_mm_shuffle_ps(scaled, scaled, _MM_SHUFFLE(1, 1, 1, 1))),
                                                        _mm_cvtss_f32(_mm_shuffle_ps(scaled, scaled, _MM_SHUFFLE(2, 2, 2, 2))) };
                return true;
            }
        }
#endif
        // 标量路径：直接算四个齐次分量，不构造 Vector<4> 中间对象；
        // 保留旧 `vector_dot` 从左到右且带前导 `0 +` 的求和顺序，与优化前标量路径逐位一致
        // （前导 `0 +` 只在整条求和结果为负零时把它归成 +0，其余取值逐位不变）。
        // 四行按同一形状写成常量次数的展开循环：每行只依赖自己的四个矩阵元素与点坐标，
        // 编译器可把四行并行排布，不产生跨行依赖
        const T* data = matrix.data();
        T homogeneous[4];
        for (std::size_t row = 0; row < 4; ++row)
        {
            const T sum_x = T{ 0 } + data[row * 4 + 0] * x;
            const T sum_xy = sum_x + data[row * 4 + 1] * y;
            const T sum_xyz = sum_xy + data[row * 4 + 2] * z;
            homogeneous[row] = sum_xyz + data[row * 4 + 3];
        }

        // 写成 !(x > tol) 而不是 x <= tol：NaN 也走失败通道，不会静默写出一组 NaN 点
        const T w = homogeneous[3];
        if (!(Detail::abs_compare(w) > homogeneous_w_tolerance<T>()))
        {
            return false;
        }

        const T inverse_w = T{ 1 } / w;
        out = Geometry3D::BasicPosition<T>{ homogeneous[0] * inverse_w, homogeneous[1] * inverse_w,
                                            homogeneous[2] * inverse_w };
        return true;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Geometry3D::BasicPosition<T> transform_point(const Matrix<T, 4, 4>& matrix,
                                                                          const Geometry3D::BasicPosition<T>& point) noexcept
    {
        Geometry3D::BasicPosition<T> transformed{};
        if (transform_point(matrix, point, transformed))
        {
            return transformed;
        }
        const T nan_value = std::numeric_limits<T>::quiet_NaN();
        return Geometry3D::BasicPosition<T>{ nan_value, nan_value, nan_value };
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 3> transform_direction(const Matrix<T, 4, 4>& matrix, const Vector<T, 3>& direction) noexcept
    {
        // w = 0：只有线性部分参与，平移列被乘 0 掉，不需要走齐次向量
        return Vector<T, 3>{
            matrix(0, 0) * direction[0] + matrix(0, 1) * direction[1] + matrix(0, 2) * direction[2],
            matrix(1, 0) * direction[0] + matrix(1, 1) * direction[1] + matrix(1, 2) * direction[2],
            matrix(2, 0) * direction[0] + matrix(2, 1) * direction[1] + matrix(2, 2) * direction[2]
        };
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 4> transform_homogeneous(const Matrix<T, 4, 4>& matrix, const Vector<T, 4>& vector) noexcept
    {
        return matrix * vector;
    }

    template <typename T> requires IsDecimal<T>
    constexpr bool try_normal_matrix(const Matrix<T, 4, 4>& matrix, Matrix<T, 3, 3>& out) noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float>)
        {
            if (!std::is_constant_evaluated())
            {
                // 直接从 4x4 的前三行前 3 通道求逆并转置写出：不构造 3x3 中间对象、不再做一次转置拷贝；
                // 3x3 求逆公式、尺度阈值与 `Matrix<float,3,3>::invert` 逐式相同
                return Detail::mat3_normal_matrix_from_mat4_f32(matrix.data(), out.data(), Matrix<T, 3, 3>::kRelativeEpsilon);
            }
        }
#endif
        Matrix<T, 3, 3> linear(kUninitialized);
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t col = 0; col < 3; ++col)
            {
                linear(row, col) = matrix(row, col);
            }
        }

        // 阈值口径由 Matrix<T, 3, 3>::invert 决定（尺度相关的归一化行列式），这里不另设容差
        Matrix<T, 3, 3> inverse(kUninitialized);
        if (!linear.invert(inverse))
        {
            return false;
        }

        out = inverse.transposed();
        return true;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 3> transform_normal(const Matrix<T, 3, 3>& normal_matrix, const Vector<T, 3>& normal) noexcept
    {
        return normal_matrix * normal;
    }

    template <typename T> requires IsDecimal<T>
    constexpr bool transform_normal(const Matrix<T, 4, 4>& matrix, const Vector<T, 3>& normal, Vector<T, 3>& out) noexcept
    {
        Matrix<T, 3, 3> normal_matrix(kUninitialized);
        if (!try_normal_matrix(matrix, normal_matrix))
        {
            return false;
        }

        out = transform_normal(normal_matrix, normal);
        return true;
    }
} // namespace ID::Math
