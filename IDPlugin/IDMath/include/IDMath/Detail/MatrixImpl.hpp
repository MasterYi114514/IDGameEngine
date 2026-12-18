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
#include "IDMath/Detail/ScalarMath.hpp"
#include "IDMath/Detail/Simd.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace ID::Math::Detail
{
    inline constexpr std::size_t kMaxUnrolledMatrixElements = 16;

    /**
     *  @brief 判定 4x4 矩阵是否是可用的仿射变换矩阵（末行 `(0,0,0,1)` 且全部元素有限）
     *  @param matrix 待判定矩阵
     *  @return 满足条件返回 `true`
     *
     *  平移在第 4 列（行优先存储 + 列向量 `M·v`），所以结构不变量在**末行**：
     *  它把 `w` 留在 1，不产生透视除法。末行逐位相等、不做容差：平移 / 旋转 / 缩放
     *  相乘得到的矩阵末行是精确的 `(0,0,0,1)`，而带透视的矩阵不满足它。
     *  `invert()` 的仿射快路径与公开的 `is_affine()` 共用这一个判据。
     *
     *  有限性只扫前 12 个元素（左上 3x3 与平移列）：末行已逐位等于 `(0,0,0,1)`，
     *  这四个值必定有限，再扫它们是死工作；仿射快路径也只读这 12 个值。
     *  float 4x4 的运行期路径用内部 SIMD 的三次加载 + 无符号比较完成这 12 个元素的判定
     *  （见 `Detail/Simd.hpp` 的 `mat4_affine_finite_f32`），常量求值与其它类型走下面的标量循环。
     */
    template <typename T>
    ID_FORCEINLINE constexpr bool is_affine_matrix(const Matrix<T, 4, 4>& matrix) noexcept
    {
        if (!(matrix(3, 0) == T{ 0 } && matrix(3, 1) == T{ 0 } && matrix(3, 2) == T{ 0 } && matrix(3, 3) == T{ 1 }))
        {
            return false;
        }

        if constexpr (std::is_same_v<T, float>)
        {
#if ID_MATH_SIMD_SSE2
            if (!std::is_constant_evaluated())
            {
                return Detail::mat4_affine_finite_f32(matrix.data());
            }
#endif
        }

        for (std::size_t i = 0; i < 12; ++i)
        {
            if (!is_finite_value(matrix.data()[i]))
            {
                return false;
            }
        }
        return true;
    }

    /**
     *  @brief 通用 4x4 求逆（非仿射 / 非有限输入走的冷路径）
     *  @param m 输入矩阵的 16 个元素（行优先）
     *  @param out 输出矩阵的 16 个元素；允许与 `m` 同一块存储（先把全部输入读进局部量再写）
     *  @param relative_epsilon 归一化行列式阈值
     *  @return 归一化行列式严格大于阈值时写满 16 个元素并返回 `true`，否则不写 `out` 返回 `false`
     *  @note 从 `Matrix::invert` 的 R==4 分支移出：`invert` 的可见函数体要小到能被调用点内联，
     *        而这套 4x4 余子式展开有一百多条指令，非仿射与 NaN 输入是冷路径。判据与阈值与移出前
     *        逐式相同（`row_scale_product` 的四行尺度之积：任一行全零时尺度取 0，比较必不成立）
     */
    template <typename T>
    ID_NOINLINE constexpr bool mat4_invert_generic(const T* m, T* out, T relative_epsilon) noexcept
    {
        const T a00 = m[0],  a01 = m[1],  a02 = m[2],  a03 = m[3];
        const T a10 = m[4],  a11 = m[5],  a12 = m[6],  a13 = m[7];
        const T a20 = m[8],  a21 = m[9],  a22 = m[10], a23 = m[11];
        const T a30 = m[12], a31 = m[13], a32 = m[14], a33 = m[15];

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
        T scale = T{ 1 };
        for (std::size_t row = 0; row < 4; ++row)
        {
            T row_max = T{ 0 };
            for (std::size_t col = 0; col < 4; ++col)
            {
                row_max = ::ID::Math::Detail::max_value(row_max, ::ID::Math::Detail::abs_value(m[row * 4 + col]));
            }
            if (!(row_max > T{ 0 }))
            {
                scale = T{ 0 }; // 有一行全零
                break;
            }
            scale *= row_max;
        }

        if (!(::ID::Math::Detail::abs_value(det) > relative_epsilon * scale))
        {
            return false;
        }

        const T inv_det = T{ 1 } / det;
        out[0]  = (a11 * b11 - a12 * b10 + a13 * b09) * inv_det;
        out[1]  = (a02 * b10 - a01 * b11 - a03 * b09) * inv_det;
        out[2]  = (a31 * b05 - a32 * b04 + a33 * b03) * inv_det;
        out[3]  = (a22 * b04 - a21 * b05 - a23 * b03) * inv_det;
        out[4]  = (a12 * b08 - a10 * b11 - a13 * b07) * inv_det;
        out[5]  = (a00 * b11 - a02 * b08 + a03 * b07) * inv_det;
        out[6]  = (a32 * b02 - a30 * b05 - a33 * b01) * inv_det;
        out[7]  = (a20 * b05 - a22 * b02 + a23 * b01) * inv_det;
        out[8]  = (a10 * b10 - a11 * b08 + a13 * b06) * inv_det;
        out[9]  = (a01 * b08 - a00 * b10 - a03 * b06) * inv_det;
        out[10] = (a30 * b04 - a31 * b02 + a33 * b00) * inv_det;
        out[11] = (a21 * b02 - a20 * b04 - a23 * b00) * inv_det;
        out[12] = (a11 * b07 - a10 * b09 - a12 * b06) * inv_det;
        out[13] = (a00 * b09 - a01 * b07 + a02 * b06) * inv_det;
        out[14] = (a31 * b01 - a30 * b03 - a32 * b00) * inv_det;
        out[15] = (a20 * b03 - a21 * b01 + a22 * b00) * inv_det;
        return true;
    }

    /**
     *  @brief 4x4 仿射求逆的标量实现
     *  @param m / out 输入与输出的 16 个元素（行优先）；允许同一块存储（先把用到的输入读进局部量）
     *  @param relative_epsilon 归一化行列式阈值
     *  @return 归一化行列式严格大于阈值时写满 16 个元素并返回 `true`，否则不写 `out` 返回 `false`
     *  @note 公式与 `Matrix<T,3,3>::invert` 逐式相同（列叉积、行列式、三行尺度之积），平移列取
     *        `-(i00*t0 + i01*t1 + i02*t2)`，运算顺序不变；`ID_MATH_NO_SIMD` 下它就是 4x4 求逆的热路径，
     *        故保持 `ID_FORCEINLINE`
     */
    template <typename T>
    ID_FORCEINLINE constexpr bool mat4_invert_affine_scalar(const T* m, T* out, T relative_epsilon) noexcept
    {
        const T a00 = m[0],  a01 = m[1],  a02 = m[2];
        const T a10 = m[4],  a11 = m[5],  a12 = m[6];
        const T a20 = m[8],  a21 = m[9],  a22 = m[10];
        const T t0  = m[3],  t1  = m[7],  t2  = m[11];

        const T c00 = a11 * a22 - a12 * a21;
        const T c01 = a12 * a20 - a10 * a22;
        const T c02 = a10 * a21 - a11 * a20;
        const T det = a00 * c00 + a01 * c01 + a02 * c02;
        const T scale = ::ID::Math::Detail::max_value(::ID::Math::Detail::abs_value(a00),
                            ::ID::Math::Detail::max_value(::ID::Math::Detail::abs_value(a01), ::ID::Math::Detail::abs_value(a02)))
                      * ::ID::Math::Detail::max_value(::ID::Math::Detail::abs_value(a10),
                            ::ID::Math::Detail::max_value(::ID::Math::Detail::abs_value(a11), ::ID::Math::Detail::abs_value(a12)))
                      * ::ID::Math::Detail::max_value(::ID::Math::Detail::abs_value(a20),
                            ::ID::Math::Detail::max_value(::ID::Math::Detail::abs_value(a21), ::ID::Math::Detail::abs_value(a22)));
        if (!(::ID::Math::Detail::abs_value(det) > relative_epsilon * scale))
        {
            return false;
        }

        const T inv_det = T{ 1 } / det;
        const T i00 = c00 * inv_det;
        const T i01 = (a02 * a21 - a01 * a22) * inv_det;
        const T i02 = (a01 * a12 - a02 * a11) * inv_det;
        const T i10 = c01 * inv_det;
        const T i11 = (a00 * a22 - a02 * a20) * inv_det;
        const T i12 = (a02 * a10 - a00 * a12) * inv_det;
        const T i20 = c02 * inv_det;
        const T i21 = (a01 * a20 - a00 * a21) * inv_det;
        const T i22 = (a00 * a11 - a01 * a10) * inv_det;

        out[0]  = i00;
        out[1]  = i01;
        out[2]  = i02;
        // 第 4 列是平移量 t：逆矩阵的平移列是 −A⁻¹·t
        out[3]  = -(i00 * t0 + i01 * t1 + i02 * t2);
        out[4]  = i10;
        out[5]  = i11;
        out[6]  = i12;
        out[7]  = -(i10 * t0 + i11 * t1 + i12 * t2);
        out[8]  = i20;
        out[9]  = i21;
        out[10] = i22;
        out[11] = -(i20 * t0 + i21 * t1 + i22 * t2);
        out[12] = T{ 0 };
        out[13] = T{ 0 };
        out[14] = T{ 0 };
        out[15] = T{ 1 };
        return true;
    }

    /**
     *  @brief 4x4 求逆的冷路径分派：仿射走标量仿射实现，否则走通用 4x4
     *  @note 只给 `Matrix::invert` 的 R==4 分支在 SIMD 仿射快路径判为非仿射 / 非有限之后调用；
     *        `ID_NOINLINE` 让 `invert` 的函数体保持小到能被调用点内联，热路径不再付调用与寄存器保存
     */
    template <typename T>
    ID_NOINLINE constexpr bool mat4_invert_nonaffine(const Matrix<T, 4, 4>& matrix, T* out, T relative_epsilon) noexcept
    {
        if (is_affine_matrix(matrix))
        {
            return mat4_invert_affine_scalar<T>(matrix.data(), out, relative_epsilon);
        }
        return mat4_invert_generic<T>(matrix.data(), out, relative_epsilon);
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

    template <typename M, std::size_t R, std::size_t... I>
    ID_FORCEINLINE constexpr void matrix_set_column(M& m, std::size_t c, const Vector<typename M::ValueType, R>& v, std::index_sequence<I...>) noexcept
    {
        ((m(I, c) = v[I]), ...);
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
    constexpr void Matrix<T, R, C>::set_column(std::size_t index, const ColumnType& value) noexcept
    {
        Detail::matrix_set_column(*this, index, value, std::make_index_sequence<R>{});
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr bool Matrix<T, R, C>::operator==(const Matrix& other) const noexcept
    {
        for (std::size_t i = 0; i < kSize; ++i)
        {
            if (!(m_data[i] == other.m_data[i]))
            {
                return false;
            }
        }
        return true;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr bool Matrix<T, R, C>::operator!=(const Matrix& other) const noexcept
    {
        return !(*this == other);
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
            // 3x3 硬编码：27 次乘法，任何优化级别下都是直线代码。
            // 不用 `Detail` 的 SSE 打包实现：Vec3 / Mat3 只有 3 个 float 宽，装载、转置与写回的
            // 打包开销超过省下的乘加，实测比这段标量展开（编译器自动向量化）慢，所以运行期路径
            // 与常量求值共用同一份标量代码。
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
        if constexpr (std::is_same_v<T, float> && R == 3 && C == 3)
        {
            if (!std::is_constant_evaluated())
            {
                ColumnType result(kUninitialized);
                Detail::mat3_mul_vec3_f32(m_data, vector.data(), result.data());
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
#if ID_MATH_SIMD_SSE2
            if constexpr (std::is_same_v<T, float>)
            {
                if (!std::is_constant_evaluated())
                {
                    return Detail::mat3_determinant_f32(m_data);
                }
            }
#endif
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
    // 失败判定全部在任何写入之前完成，因此成功分支可以直接写 out（省掉一份结果对象与一次拷贝），
    // 失败分支不会留下部分写入；同时 `out` 与 `*this` 是同一个对象（`m.invert(m)`）也成立：
    // 每个分支都先把还要用到的输入读进局部量，再写 out。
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
            out.m_data[0] = T{ 1 } / m_data[0];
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
            out.m_data[0] = d * inv_det;
            out.m_data[1] = -b * inv_det;
            out.m_data[2] = -c * inv_det;
            out.m_data[3] = a * inv_det;
            return true;
        }
        else if constexpr (R == 3)
        {
#if ID_MATH_SIMD_SSE2
            if constexpr (std::is_same_v<T, float>)
            {
                if (!std::is_constant_evaluated())
                {
                    return Detail::mat3_invert_f32(m_data, out.m_data, kRelativeEpsilon);
                }
            }
#endif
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
            // 伴随矩阵（列主元式转置）
            out.m_data[0] = c00 * inv_det;
            out.m_data[1] = (a02 * a21 - a01 * a22) * inv_det;
            out.m_data[2] = (a01 * a12 - a02 * a11) * inv_det;
            out.m_data[3] = c01 * inv_det;
            out.m_data[4] = (a00 * a22 - a02 * a20) * inv_det;
            out.m_data[5] = (a02 * a10 - a00 * a12) * inv_det;
            out.m_data[6] = c02 * inv_det;
            out.m_data[7] = (a01 * a20 - a00 * a21) * inv_det;
            out.m_data[8] = (a00 * a11 - a01 * a10) * inv_det;
            return true;
        }
        else if constexpr (R == 4)
        {
            // 仿射快路径：末行是 (0,0,0,1) 时只需对左上 3x3 求逆，再把平移列换成 −A⁻¹·t。
            // 失败语义与非仿射路径一致：3x3 特异时不修改 out 并返回 false。
            // float 运行期把仿射判定（末行 + 前 12 个元素有限性）与求逆合并成一次装载：
            // 状态 0 = 非仿射（回落）、1 = 仿射但奇异（返回 false，不写 out）、2 = 成功。
#if ID_MATH_SIMD_SSE2
            if constexpr (std::is_same_v<T, float>)
            {
                if (!std::is_constant_evaluated())
                {
                    const int affine_state = Detail::mat4_affine_invert_f32_state(m_data, out.m_data, kRelativeEpsilon);
                    if (affine_state != 0)
                    {
                        return affine_state == 2;
                    }
                }
                // 非仿射 / 前 12 个元素含非有限值（以及 float 的常量求值路径）：走同一份冷路径分派。
                // 把这两条冷路收成一次 noinline 调用，`invert` 对 float 的函数体只剩仿射快速路径，
                // 调用点内联时不再携带 4x4 余子式展开（是否内联仍由编译器按函数体大小决定）
                return Detail::mat4_invert_nonaffine<float>(*this, out.m_data, kRelativeEpsilon);
            }
            else
#endif
            {
                // 非 float（或 `ID_MATH_NO_SIMD` 的 float）：标量仿射快路径内联，通用 4x4 走冷路径
                if (Detail::is_affine_matrix(*this))
                {
                    return Detail::mat4_invert_affine_scalar<T>(m_data, out.m_data, kRelativeEpsilon);
                }
                return Detail::mat4_invert_generic<T>(m_data, out.m_data, kRelativeEpsilon);
            }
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
        // 直接写进不初始化的结果对象：invert 成功时写满全部元素，失败时结果被丢弃
        Matrix result(kUninitialized);
        if (!invert(result))
        {
            return Matrix{};
        }
        return result;
    }

    // ---------------------------------------------------------------- 余子式与伴随
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr typename Matrix<T, R, C>::ValueType Matrix<T, R, C>::cofactor(std::size_t row, std::size_t col) const noexcept requires (R == C && R >= 2)
    {
        if constexpr (R == 2)
        {
            // 1x1 子式就是剩下的那个元素
            const T minor = m_data[((row == 0) ? 1 : 0) * C + ((col == 0) ? 1 : 0)];
            return ((row + col) % 2 == 0) ? minor : -minor;
        }
        else if constexpr (R == 3)
        {
            std::size_t rows[2] = { 0, 0 };
            std::size_t cols[2] = { 0, 0 };
            std::size_t ri = 0;
            std::size_t ci = 0;
            for (std::size_t i = 0; i < 3; ++i)
            {
                if (i != row)
                {
                    rows[ri++] = i;
                }
                if (i != col)
                {
                    cols[ci++] = i;
                }
            }
            const T minor = m_data[rows[0] * C + cols[0]] * m_data[rows[1] * C + cols[1]]
                          - m_data[rows[0] * C + cols[1]] * m_data[rows[1] * C + cols[0]];
            return ((row + col) % 2 == 0) ? minor : -minor;
        }
        else if constexpr (R == 4)
        {
            std::size_t rows[3] = { 0, 0, 0 };
            std::size_t cols[3] = { 0, 0, 0 };
            std::size_t ri = 0;
            std::size_t ci = 0;
            for (std::size_t i = 0; i < 4; ++i)
            {
                if (i != row)
                {
                    rows[ri++] = i;
                }
                if (i != col)
                {
                    cols[ci++] = i;
                }
            }
            const T a00 = m_data[rows[0] * C + cols[0]];
            const T a01 = m_data[rows[0] * C + cols[1]];
            const T a02 = m_data[rows[0] * C + cols[2]];
            const T a10 = m_data[rows[1] * C + cols[0]];
            const T a11 = m_data[rows[1] * C + cols[1]];
            const T a12 = m_data[rows[1] * C + cols[2]];
            const T a20 = m_data[rows[2] * C + cols[0]];
            const T a21 = m_data[rows[2] * C + cols[1]];
            const T a22 = m_data[rows[2] * C + cols[2]];
            const T minor = a00 * (a11 * a22 - a12 * a21)
                          - a01 * (a10 * a22 - a12 * a20)
                          + a02 * (a10 * a21 - a11 * a20);
            return ((row + col) % 2 == 0) ? minor : -minor;
        }
        else
        {
            // 更大阶：取出子矩阵后走它自己的行列式（3 / 4 阶行内硬编码，再大走高斯消元）
            Matrix<T, R - 1, R - 1> minor(kUninitialized);
            std::size_t minor_row = 0;
            for (std::size_t r = 0; r < R; ++r)
            {
                if (r == row)
                {
                    continue;
                }
                std::size_t minor_col = 0;
                for (std::size_t c = 0; c < R; ++c)
                {
                    if (c == col)
                    {
                        continue;
                    }
                    minor(minor_row, minor_col) = m_data[r * C + c];
                    ++minor_col;
                }
                ++minor_row;
            }
            const T value = minor.determinant();
            return ((row + col) % 2 == 0) ? value : -value;
        }
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::adjugate() const noexcept requires (R == C)
    {
        Matrix result(kUninitialized);
        if constexpr (R == 1)
        {
            result.m_data[0] = T{ 1 };
        }
        else
        {
            for (std::size_t r = 0; r < R; ++r)
            {
                for (std::size_t c = 0; c < R; ++c)
                {
                    result.m_data[r * C + c] = cofactor(c, r); // 伴随矩阵 = 余子式矩阵的转置
                }
            }
        }
        return result;
    }

    // ---------------------------------------------------------------- 正交化
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr bool Matrix<T, R, C>::try_orthonormalize(Matrix& out) const noexcept requires (R == C)
    {
        // 列 Gram–Schmidt：结果逐列写入 result，已写完的列才参与下一列的投影，不读未写列
        Matrix result(kUninitialized);
        for (std::size_t col = 0; col < C; ++col)
        {
            ColumnType current(kUninitialized);
            for (std::size_t r = 0; r < R; ++r)
            {
                current[r] = m_data[r * C + col];
            }

            for (std::size_t prev = 0; prev < col; ++prev)
            {
                T projection = T{ 0 };
                for (std::size_t r = 0; r < R; ++r)
                {
                    projection += current[r] * result.m_data[r * C + prev];
                }
                for (std::size_t r = 0; r < R; ++r)
                {
                    current[r] -= projection * result.m_data[r * C + prev];
                }
            }

            // 退化判据沿用 Vector 的零阈值：正交化后长度平方不大于它视为列线性相关
            if (!current.try_normalize())
            {
                return false; // 失败不写 out
            }

            for (std::size_t r = 0; r < R; ++r)
            {
                result.m_data[r * C + col] = current[r];
            }
        }
        out = result;
        return true;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr bool Matrix<T, R, C>::try_orthonormalize() noexcept requires (R == C)
    {
        Matrix result(kUninitialized);
        if (!try_orthonormalize(result))
        {
            return false; // 失败不修改 *this
        }
        *this = result;
        return true;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr bool Matrix<T, R, C>::is_orthogonal(ValueType tolerance) const noexcept requires (R == C)
    {
        for (std::size_t col = 0; col < C; ++col)
        {
            const ColumnType current = column(col);
            if (!Detail::less_equal(Detail::abs_value(current.length() - T{ 1 }), tolerance))
            {
                return false; // 长度不是 1（含 NaN 分量）
            }
            for (std::size_t other = col + 1; other < C; ++other)
            {
                const ColumnType other_column = column(other);
                // 正交判据用标量左结合求和而不是 `Vector::dot`：4 维 float 的 `dot` 走 4 通道
                // SIMD 平衡归约，会让同一矩阵在 SIMD 构建与 `ID_MATH_NO_SIMD` 构建下、当点积落在
                // 容差 1~2 ulp 邻域时给出不同的 bool（见 `vector_dot_left` 的说明）
                ValueType column_dot = ValueType{ 0 };
                if constexpr (R <= Detail::kMaxUnrolledDimension)
                {
                    column_dot = Detail::vector_dot_left(current, other_column, std::make_index_sequence<R>{});
                }
                else
                {
                    for (std::size_t r = 0; r < R; ++r)
                    {
                        column_dot += current[r] * other_column[r];
                    }
                }
                if (!Detail::less_equal(Detail::abs_value(column_dot), tolerance))
                {
                    return false; // 两列不正交
                }
            }
        }
        return true;
    }

    // ---------------------------------------------------------------- 自由函数
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> operator*(T scalar, const Matrix<T, R, C>& matrix) noexcept
    {
        return matrix * scalar;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr bool approx_equal(const Matrix<T, R, C>& a, const Matrix<T, R, C>& b, T tolerance) noexcept
    {
        for (std::size_t i = 0; i < R * C; ++i)
        {
            if (!Detail::less_equal(Detail::abs_value(a.data()[i] - b.data()[i]), tolerance))
            {
                return false; // NaN 元素与超容差元素都走这里
            }
        }
        return true;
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
