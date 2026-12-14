#pragma once

/**
 *  `Matrix` 的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  与 `Detail/VectorImpl.hpp` 同理：`Matrix<T, R, C>` 是模板，成员函数的定义必须在头里；
 *  “藏”指的是移出公开头、放进 `Detail/`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Container/Matrix.hpp` 在**末尾**包含，
 *  它自己包含公开头是为了在被直接包含时也能完成声明到定义的顺序。
 */

#include "IDMath/Container/Matrix.hpp"
#include "IDMath/Detail/Simd.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace ID::Math::Detail
{
    inline constexpr std::size_t kMaxUnrolledMatrixElements = 16;

    /**
     *  @brief 有限性判定（C++20 的 `std::isfinite` 不是 `constexpr`）
     *  @param value 待判定值
     *  @return NaN 与 ±inf 返回 `false`，其余返回 `true`
     *
     *  `value - value` 对有限值恒为 0，对 NaN 与 ±inf 得到 NaN，据此区分。
     */
    template <typename T>
    ID_FORCEINLINE constexpr bool is_finite_value(T value) noexcept
    {
        return value - value == T{ 0 };
    }

    /**
     *  @brief 判定 4x4 矩阵是否是可用的仿射变换矩阵（末行 `(0,0,0,1)` 且全部元素有限）
     *  @param matrix 待判定矩阵
     *  @return 满足条件返回 `true`
     *
     *  平移在第 4 列（行优先存储 + 列向量 `M·v`），所以结构不变量在**末行**：
     *  它把 `w` 留在 1，不产生透视除法。末行逐位相等、不做容差：平移 / 旋转 / 缩放
     *  相乘得到的矩阵末行是精确的 `(0,0,0,1)`，而带透视的矩阵不满足它。
     *  `invert()` 的仿射快路径与公开的 `is_affine()` 共用这一个判据。
     */
    template <typename T>
    ID_FORCEINLINE constexpr bool is_affine_matrix(const Matrix<T, 4, 4>& matrix) noexcept
    {
        if (!(matrix(3, 0) == T{ 0 } && matrix(3, 1) == T{ 0 } && matrix(3, 2) == T{ 0 } && matrix(3, 3) == T{ 1 }))
        {
            return false;
        }

        for (std::size_t i = 0; i < 16; ++i)
        {
            if (!is_finite_value(matrix.data()[i]))
            {
                return false;
            }
        }
        return true;
    }

    template <typename M, std::size_t... I>
    ID_FORCEINLINE constexpr M matrix_add(const M& a, const M& b, std::index_sequence<I...>) noexcept
    {
        using T = typename M::ValueType;
        return M{ static_cast<T>(a.data()[I] + b.data()[I])... };
    }

    template <typename M, std::size_t... I>
    ID_FORCEINLINE constexpr M matrix_sub(const M& a, const M& b, std::index_sequence<I...>) noexcept
    {
        using T = typename M::ValueType;
        return M{ static_cast<T>(a.data()[I] - b.data()[I])... };
    }

    template <typename M, std::size_t... I>
    ID_FORCEINLINE constexpr M matrix_scale(const M& a, typename M::ValueType scalar, std::index_sequence<I...>) noexcept
    {
        using T = typename M::ValueType;
        return M{ static_cast<T>(a.data()[I] * scalar)... };
    }

    template <typename M, std::size_t... I>
    ID_FORCEINLINE constexpr M matrix_div(const M& a, typename M::ValueType scalar, std::index_sequence<I...>) noexcept
    {
        using T = typename M::ValueType;
        return M{ static_cast<T>(a.data()[I] / scalar)... };
    }

    template <typename M, std::size_t... I>
    ID_FORCEINLINE constexpr M matrix_negate(const M& a, std::index_sequence<I...>) noexcept
    {
        using T = typename M::ValueType;
        return M{ static_cast<T>(-a.data()[I])... };
    }

    template <typename M, std::size_t C, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<typename M::ValueType, C> matrix_row(const M& m, std::size_t r, std::index_sequence<I...>) noexcept
    {
        using T = typename M::ValueType;
        return Vector<T, C>{ static_cast<T>(m(r, I))... };
    }

    template <typename M, std::size_t R, std::size_t... I>
    ID_FORCEINLINE constexpr Vector<typename M::ValueType, R> matrix_column(const M& m, std::size_t c, std::index_sequence<I...>) noexcept
    {
        using T = typename M::ValueType;
        return Vector<T, R>{ static_cast<T>(m(I, c))... };
    }

    template <typename M, std::size_t C, std::size_t... I>
    ID_FORCEINLINE constexpr void matrix_set_row(M& m, std::size_t r, const Vector<typename M::ValueType, C>& v, std::index_sequence<I...>) noexcept
    {
        ((m(r, I) = v[I]), ...);
    }
} // namespace ID::Math::Detail

namespace ID::Math
{
    // ---------------------------------------------------------------- 构造
    // 逐行构造：先按行取到行向量，再展平成行优先存储
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    template <typename... Args> requires (sizeof...(Args) == R && (std::is_same_v<std::decay_t<Args>, typename Matrix<T, R, C>::RowType> && ...))
    constexpr Matrix<T, R, C>::Matrix(Args&&... rows) noexcept : m_data{}
    {
        const RowType row_data[R] = { static_cast<RowType>(std::forward<Args>(rows))... };
        for (std::size_t r = 0; r < R; ++r)
        {
            for (std::size_t c = 0; c < C; ++c)
            {
                m_data[r * C + c] = row_data[r][c];
            }
        }
    }

    // ---------------------------------------------------------------- 构造与访问
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr typename Matrix<T, R, C>::RowType Matrix<T, R, C>::row(std::size_t index) const noexcept
    {
        return Detail::matrix_row<Matrix, C>(*this, index, std::make_index_sequence<C>{});
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr typename Matrix<T, R, C>::ColumnType Matrix<T, R, C>::column(std::size_t index) const noexcept
    {
        return Detail::matrix_column<Matrix, R>(*this, index, std::make_index_sequence<R>{});
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr void Matrix<T, R, C>::set_row(std::size_t index, const RowType& value) noexcept
    {
        Detail::matrix_set_row(*this, index, value, std::make_index_sequence<C>{});
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr T Matrix<T, R, C>::row_scale_product() const noexcept
    {
        T product = T{ 1 };
        for (std::size_t r = 0; r < R; ++r)
        {
            T row_max = T{ 0 };
            for (std::size_t c = 0; c < C; ++c)
            {
                row_max = Detail::max_value(row_max, Detail::abs_value(m_data[r * C + c]));
            }
            if (!(row_max > T{ 0 }))
            {
                return T{ 0 }; // 有一行全零
            }
            product *= row_max;
        }
        return product;
    }

    // ---------------------------------------------------------------- 逐元素运算
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::operator+(const Matrix& other) const noexcept
    {
        if constexpr (kSize <= Detail::kMaxUnrolledMatrixElements)
        {
            return Detail::matrix_add(*this, other, std::make_index_sequence<kSize>{});
        }
        else
        {
            Matrix result(kUninitialized);
            for (std::size_t i = 0; i < kSize; ++i)
            {
                result.m_data[i] = m_data[i] + other.m_data[i];
            }
            return result;
        }
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C>& Matrix<T, R, C>::operator+=(const Matrix& other) noexcept
    {
        for (std::size_t i = 0; i < kSize; ++i)
        {
            m_data[i] += other.m_data[i];
        }
        return *this;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::operator-(const Matrix& other) const noexcept
    {
        if constexpr (kSize <= Detail::kMaxUnrolledMatrixElements)
        {
            return Detail::matrix_sub(*this, other, std::make_index_sequence<kSize>{});
        }
        else
        {
            Matrix result(kUninitialized);
            for (std::size_t i = 0; i < kSize; ++i)
            {
                result.m_data[i] = m_data[i] - other.m_data[i];
            }
            return result;
        }
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C>& Matrix<T, R, C>::operator-=(const Matrix& other) noexcept
    {
        for (std::size_t i = 0; i < kSize; ++i)
        {
            m_data[i] -= other.m_data[i];
        }
        return *this;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::operator*(ValueType scalar) const noexcept
    {
        if constexpr (kSize <= Detail::kMaxUnrolledMatrixElements)
        {
            return Detail::matrix_scale(*this, scalar, std::make_index_sequence<kSize>{});
        }
        else
        {
            Matrix result(kUninitialized);
            for (std::size_t i = 0; i < kSize; ++i)
            {
                result.m_data[i] = m_data[i] * scalar;
            }
            return result;
        }
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C>& Matrix<T, R, C>::operator*=(ValueType scalar) noexcept
    {
        for (std::size_t i = 0; i < kSize; ++i)
        {
            m_data[i] *= scalar;
        }
        return *this;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::operator/(ValueType scalar) const noexcept
    {
        if constexpr (kSize <= Detail::kMaxUnrolledMatrixElements)
        {
            return Detail::matrix_div(*this, scalar, std::make_index_sequence<kSize>{});
        }
        else
        {
            Matrix result(kUninitialized);
            const ValueType inv_scalar = ValueType{ 1 } / scalar;
            for (std::size_t i = 0; i < kSize; ++i)
            {
                result.m_data[i] = m_data[i] * inv_scalar;
            }
            return result;
        }
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C>& Matrix<T, R, C>::operator/=(ValueType scalar) noexcept
    {
        const ValueType inv_scalar = ValueType{ 1 } / scalar;
        for (std::size_t i = 0; i < kSize; ++i)
        {
            m_data[i] *= inv_scalar;
        }
        return *this;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::operator-() const noexcept
    {
        if constexpr (kSize <= Detail::kMaxUnrolledMatrixElements)
        {
            return Detail::matrix_negate(*this, std::make_index_sequence<kSize>{});
        }
        else
        {
            Matrix result(kUninitialized);
            for (std::size_t i = 0; i < kSize; ++i)
            {
                result.m_data[i] = -m_data[i];
            }
            return result;
        }
    }

    // ---------------------------------------------------------------- 矩阵乘法
    // result(r, k) = sum_c (*this)(r, c) * other(c, k)
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    template <std::size_t K>
    constexpr Matrix<T, R, K> Matrix<T, R, C>::operator*(const Matrix<T, C, K>& other) const noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && R == 4 && C == 4 && K == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Matrix<T, R, K> result(kUninitialized);
                Detail::mat4_mul_f32(m_data, other.data(), result.data());
                return result;
            }
        }
#endif
        if constexpr (R == 3 && C == 3 && K == 3)
        {
            // 3x3 硬编码：27 次乘法，任何优化级别下都是直线代码
            const T a00 = m_data[0], a01 = m_data[1], a02 = m_data[2];
            const T a10 = m_data[3], a11 = m_data[4], a12 = m_data[5];
            const T a20 = m_data[6], a21 = m_data[7], a22 = m_data[8];

            const T b00 = other(0, 0), b01 = other(0, 1), b02 = other(0, 2);
            const T b10 = other(1, 0), b11 = other(1, 1), b12 = other(1, 2);
            const T b20 = other(2, 0), b21 = other(2, 1), b22 = other(2, 2);

            Matrix<T, R, K> result(kUninitialized);
            result(0, 0) = a00 * b00 + a01 * b10 + a02 * b20;
            result(0, 1) = a00 * b01 + a01 * b11 + a02 * b21;
            result(0, 2) = a00 * b02 + a01 * b12 + a02 * b22;
            result(1, 0) = a10 * b00 + a11 * b10 + a12 * b20;
            result(1, 1) = a10 * b01 + a11 * b11 + a12 * b21;
            result(1, 2) = a10 * b02 + a11 * b12 + a12 * b22;
            result(2, 0) = a20 * b00 + a21 * b10 + a22 * b20;
            result(2, 1) = a20 * b01 + a21 * b11 + a22 * b21;
            result(2, 2) = a20 * b02 + a21 * b12 + a22 * b22;
            return result;
        }
        else
        {
            Matrix<T, R, K> result(kUninitialized);
            for (std::size_t r = 0; r < R; ++r)
            {
                for (std::size_t k = 0; k < K; ++k)
                {
                    T sum = T{ 0 };
                    for (std::size_t c = 0; c < C; ++c)
                    {
                        sum += m_data[r * C + c] * other(c, k);
                    }
                    result(r, k) = sum;
                }
            }
            return result;
        }
    }

    // ---------------------------------------------------------------- 矩阵 × 向量
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr typename Matrix<T, R, C>::ColumnType Matrix<T, R, C>::operator*(const Vector<T, C>& vector) const noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && R == 4 && C == 4)
        {
            if (!std::is_constant_evaluated())
            {
                ColumnType result(kUninitialized);
                Detail::mat4_mul_vec4_f32(m_data, vector.data(), result.data());
                return result;
            }
        }
#endif
        ColumnType result(kUninitialized);
        for (std::size_t r = 0; r < R; ++r)
        {
            T sum = T{ 0 };
            for (std::size_t c = 0; c < C; ++c)
            {
                sum += m_data[r * C + c] * vector[c];
            }
            result[r] = sum;
        }
        return result;
    }

    // ---------------------------------------------------------------- 转置
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, C, R> Matrix<T, R, C>::transposed() const noexcept
    {
#if ID_MATH_SIMD_SSE2
        if constexpr (std::is_same_v<T, float> && R == 4 && C == 4)
        {
            if (!std::is_constant_evaluated())
            {
                Matrix<T, C, R> result(kUninitialized);
                Detail::mat4_transpose_f32(m_data, result.data());
                return result;
            }
        }
#endif
        Matrix<T, C, R> result(kUninitialized);
        for (std::size_t r = 0; r < R; ++r)
        {
            for (std::size_t c = 0; c < C; ++c)
            {
                result(c, r) = m_data[r * C + c];
            }
        }
        return result;
    }

    // ---------------------------------------------------------------- 行列式
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr T Matrix<T, R, C>::determinant() const noexcept requires (R == C)
    {
        if constexpr (R == 1)
        {
            return m_data[0];
        }
        else if constexpr (R == 2)
        {
            return m_data[0] * m_data[3] - m_data[1] * m_data[2];
        }
        else if constexpr (R == 3)
        {
            const T a00 = m_data[0], a01 = m_data[1], a02 = m_data[2];
            const T a10 = m_data[3], a11 = m_data[4], a12 = m_data[5];
            const T a20 = m_data[6], a21 = m_data[7], a22 = m_data[8];
            return a00 * (a11 * a22 - a12 * a21)
                 - a01 * (a10 * a22 - a12 * a20)
                 + a02 * (a10 * a21 - a11 * a20);
        }
        else if constexpr (R == 4)
        {
            const T a00 = m_data[0],  a01 = m_data[1],  a02 = m_data[2],  a03 = m_data[3];
            const T a10 = m_data[4],  a11 = m_data[5],  a12 = m_data[6],  a13 = m_data[7];
            const T a20 = m_data[8],  a21 = m_data[9],  a22 = m_data[10], a23 = m_data[11];
            const T a30 = m_data[12], a31 = m_data[13], a32 = m_data[14], a33 = m_data[15];

            // 按 2x2 子式展开（Laplace）：12 个 b 项 + 6 个乘积
            const T b00 = a00 * a11 - a01 * a10;
            const T b01 = a00 * a12 - a02 * a10;
            const T b02 = a00 * a13 - a03 * a10;
            const T b03 = a01 * a12 - a02 * a11;
            const T b04 = a01 * a13 - a03 * a11;
            const T b05 = a02 * a13 - a03 * a12;
            const T b06 = a20 * a31 - a21 * a30;
            const T b07 = a20 * a32 - a22 * a30;
            const T b08 = a20 * a33 - a23 * a30;
            const T b09 = a21 * a32 - a22 * a31;
            const T b10 = a21 * a33 - a23 * a31;
            const T b11 = a22 * a33 - a23 * a32;

            return b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06;
        }
        else
        {
            return determinant_gauss();
        }
    }

    // 通用高斯消元 + 按行尺度选主元，只给 N > 4 的维度使用
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr T Matrix<T, R, C>::determinant_gauss() const noexcept
    {
        Matrix work = *this;

        // 每一行的尺度：主元与它比较，避免“整行数值很小”被误判为奇异
        T row_scale[R] = {};
        for (std::size_t r = 0; r < R; ++r)
        {
            T scale = T{ 0 };
            for (std::size_t c = 0; c < R; ++c)
            {
                scale = Detail::max_value(scale, Detail::abs_value(work(r, c)));
            }
            if (!(scale > T{ 0 }))
            {
                return T{ 0 }; // 全零行
            }
            row_scale[r] = scale;
        }

        T det = T{ 1 };
        for (std::size_t i = 0; i < R; ++i)
        {
            std::size_t pivot = i;
            T best = Detail::abs_value(work(i, i)) / row_scale[i];
            for (std::size_t r = i + 1; r < R; ++r)
            {
                const T candidate = Detail::abs_value(work(r, i)) / row_scale[r];
                if (candidate > best)
                {
                    best = candidate;
                    pivot = r;
                }
            }

            // 主元相对本行尺度可忽略 → 数值奇异
            if (!(best > kRelativeEpsilon))
            {
                return T{ 0 };
            }

            if (pivot != i)
            {
                work.swap_rows(i, pivot);
                const T saved = row_scale[i];
                row_scale[i] = row_scale[pivot];
                row_scale[pivot] = saved;
                det = -det;
            }

            det *= work(i, i);
            for (std::size_t r = i + 1; r < R; ++r)
            {
                const T factor = work(r, i) / work(i, i);
                for (std::size_t c = i; c < R; ++c)
                {
                    work(r, c) -= factor * work(i, c);
                }
            }
        }
        return det;
    }

    // ---------------------------------------------------------------- 求逆
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr bool Matrix<T, R, C>::invert(Matrix& out) const noexcept requires (R == C)
    {
        if constexpr (R == 1)
        {
            const T scale = Detail::abs_value(m_data[0]);
            if (!(scale > T{ 0 }))
            {
                return false;
            }
            Matrix result(kUninitialized);
            result.m_data[0] = T{ 1 } / m_data[0];
            out = result;
            return true;
        }
        else if constexpr (R == 2)
        {
            const T a = m_data[0], b = m_data[1], c = m_data[2], d = m_data[3];
            const T det = a * d - b * c;
            // 尺度：两行最大元素之积，det 与它比较即为“归一化行列式”
            const T scale = Detail::max_value(Detail::abs_value(a), Detail::abs_value(b))
                          * Detail::max_value(Detail::abs_value(c), Detail::abs_value(d));
            if (!(Detail::abs_value(det) > kRelativeEpsilon * scale))
            {
                return false;
            }
            const T inv_det = T{ 1 } / det;
            Matrix result(kUninitialized);
            result.m_data[0] = d * inv_det;
            result.m_data[1] = -b * inv_det;
            result.m_data[2] = -c * inv_det;
            result.m_data[3] = a * inv_det;
            out = result;
            return true;
        }
        else if constexpr (R == 3)
        {
            const T a00 = m_data[0], a01 = m_data[1], a02 = m_data[2];
            const T a10 = m_data[3], a11 = m_data[4], a12 = m_data[5];
            const T a20 = m_data[6], a21 = m_data[7], a22 = m_data[8];

            const T c00 = a11 * a22 - a12 * a21;
            const T c01 = a12 * a20 - a10 * a22;
            const T c02 = a10 * a21 - a11 * a20;
            const T det = a00 * c00 + a01 * c01 + a02 * c02;

            const T scale = Detail::max_value(Detail::abs_value(a00), Detail::max_value(Detail::abs_value(a01), Detail::abs_value(a02)))
                          * Detail::max_value(Detail::abs_value(a10), Detail::max_value(Detail::abs_value(a11), Detail::abs_value(a12)))
                          * Detail::max_value(Detail::abs_value(a20), Detail::max_value(Detail::abs_value(a21), Detail::abs_value(a22)));
            if (!(Detail::abs_value(det) > kRelativeEpsilon * scale))
            {
                return false;
            }

            const T inv_det = T{ 1 } / det;
            Matrix result(kUninitialized);
            // 伴随矩阵（列主元式转置）
            result.m_data[0] = c00 * inv_det;
            result.m_data[1] = (a02 * a21 - a01 * a22) * inv_det;
            result.m_data[2] = (a01 * a12 - a02 * a11) * inv_det;
            result.m_data[3] = c01 * inv_det;
            result.m_data[4] = (a00 * a22 - a02 * a20) * inv_det;
            result.m_data[5] = (a02 * a10 - a00 * a12) * inv_det;
            result.m_data[6] = c02 * inv_det;
            result.m_data[7] = (a01 * a20 - a00 * a21) * inv_det;
            result.m_data[8] = (a00 * a11 - a01 * a10) * inv_det;
            out = result;
            return true;
        }
        else if constexpr (R == 4)
        {
            // 仿射快路径：末行是 (0,0,0,1) 时只需对左上 3x3 求逆，再把平移列换成 −A⁻¹·t。
            // 失败语义与非仿射路径一致：3x3 特异时不修改 out 并返回 false。
            if (Detail::is_affine_matrix(*this))
            {
                Matrix<T, 3, 3> linear(kUninitialized);
                for (std::size_t row = 0; row < 3; ++row)
                {
                    for (std::size_t col = 0; col < 3; ++col)
                    {
                        linear(row, col) = m_data[row * C + col];
                    }
                }

                Matrix<T, 3, 3> inverse;
                if (!linear.invert(inverse))
                {
                    return false;
                }

                Matrix result(kUninitialized);
                for (std::size_t row = 0; row < 3; ++row)
                {
                    for (std::size_t col = 0; col < 3; ++col)
                    {
                        result.m_data[row * C + col] = inverse(row, col);
                    }

                    // 第 4 列是平移量 t：逆矩阵的平移列是 −A⁻¹·t
                    result.m_data[row * C + 3] = -(inverse(row, 0) * m_data[3]
                                                 + inverse(row, 1) * m_data[7]
                                                 + inverse(row, 2) * m_data[11]);
                }
                result.m_data[12] = T{ 0 };
                result.m_data[13] = T{ 0 };
                result.m_data[14] = T{ 0 };
                result.m_data[15] = T{ 1 };

                out = result;
                return true;
            }

            const T a00 = m_data[0],  a01 = m_data[1],  a02 = m_data[2],  a03 = m_data[3];
            const T a10 = m_data[4],  a11 = m_data[5],  a12 = m_data[6],  a13 = m_data[7];
            const T a20 = m_data[8],  a21 = m_data[9],  a22 = m_data[10], a23 = m_data[11];
            const T a30 = m_data[12], a31 = m_data[13], a32 = m_data[14], a33 = m_data[15];

            const T b00 = a00 * a11 - a01 * a10;
            const T b01 = a00 * a12 - a02 * a10;
            const T b02 = a00 * a13 - a03 * a10;
            const T b03 = a01 * a12 - a02 * a11;
            const T b04 = a01 * a13 - a03 * a11;
            const T b05 = a02 * a13 - a03 * a12;
            const T b06 = a20 * a31 - a21 * a30;
            const T b07 = a20 * a32 - a22 * a30;
            const T b08 = a20 * a33 - a23 * a30;
            const T b09 = a21 * a32 - a22 * a31;
            const T b10 = a21 * a33 - a23 * a31;
            const T b11 = a22 * a33 - a23 * a32;

            const T det = b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06;

            // 阈值必须是“四行尺度之积”：det 与它比较等于比较归一化行列式
            const T scale = row_scale_product();

            if (!(Detail::abs_value(det) > kRelativeEpsilon * scale))
            {
                return false;
            }

            const T inv_det = T{ 1 } / det;
            Matrix result(kUninitialized);
            result.m_data[0]  = (a11 * b11 - a12 * b10 + a13 * b09) * inv_det;
            result.m_data[1]  = (a02 * b10 - a01 * b11 - a03 * b09) * inv_det;
            result.m_data[2]  = (a31 * b05 - a32 * b04 + a33 * b03) * inv_det;
            result.m_data[3]  = (a22 * b04 - a21 * b05 - a23 * b03) * inv_det;
            result.m_data[4]  = (a12 * b08 - a10 * b11 - a13 * b07) * inv_det;
            result.m_data[5]  = (a00 * b11 - a02 * b08 + a03 * b07) * inv_det;
            result.m_data[6]  = (a32 * b02 - a30 * b05 - a33 * b01) * inv_det;
            result.m_data[7]  = (a20 * b05 - a22 * b02 + a23 * b01) * inv_det;
            result.m_data[8]  = (a10 * b10 - a11 * b08 + a13 * b06) * inv_det;
            result.m_data[9]  = (a01 * b08 - a00 * b10 - a03 * b06) * inv_det;
            result.m_data[10] = (a30 * b04 - a31 * b02 + a33 * b00) * inv_det;
            result.m_data[11] = (a21 * b02 - a20 * b04 - a23 * b00) * inv_det;
            result.m_data[12] = (a11 * b07 - a10 * b09 - a12 * b06) * inv_det;
            result.m_data[13] = (a00 * b09 - a01 * b07 + a02 * b06) * inv_det;
            result.m_data[14] = (a31 * b01 - a30 * b03 - a32 * b00) * inv_det;
            result.m_data[15] = (a20 * b03 - a21 * b01 + a22 * b00) * inv_det;
            out = result;
            return true;
        }
        else
        {
            return invert_gauss(out);
        }
    }

    // 通用高斯-约当求逆 + 按行尺度选主元，只给 N > 4 的维度使用
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr bool Matrix<T, R, C>::invert_gauss(Matrix& out) const noexcept
    {
        Matrix left = *this;
        Matrix right = Matrix::identity();

        T row_scale[R] = {};
        for (std::size_t r = 0; r < R; ++r)
        {
            T scale = T{ 0 };
            for (std::size_t c = 0; c < R; ++c)
            {
                scale = Detail::max_value(scale, Detail::abs_value(left(r, c)));
            }
            if (!(scale > T{ 0 }))
            {
                return false;
            }
            row_scale[r] = scale;
        }

        for (std::size_t i = 0; i < R; ++i)
        {
            std::size_t pivot = i;
            T best = Detail::abs_value(left(i, i)) / row_scale[i];
            for (std::size_t r = i + 1; r < R; ++r)
            {
                const T candidate = Detail::abs_value(left(r, i)) / row_scale[r];
                if (candidate > best)
                {
                    best = candidate;
                    pivot = r;
                }
            }

            if (!(best > kRelativeEpsilon))
            {
                return false;
            }

            if (pivot != i)
            {
                left.swap_rows(i, pivot);
                right.swap_rows(i, pivot);
                const T saved = row_scale[i];
                row_scale[i] = row_scale[pivot];
                row_scale[pivot] = saved;
            }

            const T inv_pivot = T{ 1 } / left(i, i);
            for (std::size_t c = 0; c < R; ++c)
            {
                left(i, c) *= inv_pivot;
                right(i, c) *= inv_pivot;
            }

            for (std::size_t r = 0; r < R; ++r)
            {
                if (r == i)
                {
                    continue;
                }
                const T factor = left(r, i);
                if (factor == T{ 0 })
                {
                    continue;
                }
                for (std::size_t c = 0; c < R; ++c)
                {
                    left(r, c) -= factor * left(i, c);
                    right(r, c) -= factor * right(i, c);
                }
            }
        }

        out = right;
        return true;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::inverted() const noexcept requires (R == C)
    {
        Matrix result;
        if (!invert(result))
        {
            return Matrix{};
        }
        return result;
    }

    // ---------------------------------------------------------------- 其它
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr T Matrix<T, R, C>::trace() const noexcept requires (R == C)
    {
        T sum = T{ 0 };
        for (std::size_t i = 0; i < R; ++i)
        {
            sum += m_data[i * C + i];
        }
        return sum;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::identity() noexcept requires (R == C)
    {
        Matrix result;
        for (std::size_t i = 0; i < R; ++i)
        {
            result(i, i) = ValueType{ 1 };
        }
        return result;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr void Matrix<T, R, C>::swap_rows(std::size_t lhs, std::size_t rhs) noexcept
    {
        if (lhs == rhs)
        {
            return;
        }
        for (std::size_t c = 0; c < C; ++c)
        {
            const ValueType temp = m_data[lhs * C + c];
            m_data[lhs * C + c] = m_data[rhs * C + c];
            m_data[rhs * C + c] = temp;
        }
    }
} // namespace ID::Math
