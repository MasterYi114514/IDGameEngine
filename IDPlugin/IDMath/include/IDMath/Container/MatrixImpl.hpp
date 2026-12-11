#pragma once

#include "Matrix.hpp"

namespace ID::Math
{
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr typename Matrix<T, R, C>::RowType Matrix<T, R, C>::row(std::size_t index) const noexcept
    {
        RowType result;
        for (std::size_t c = 0; c < C; ++c)
        {
            result[c] = m_data[index * C + c];
        }
        return result;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr typename Matrix<T, R, C>::ColumnType Matrix<T, R, C>::column(std::size_t index) const noexcept
    {
        ColumnType result;
        for (std::size_t r = 0; r < R; ++r)
        {
            result[r] = m_data[r * C + index];
        }
        return result;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr void Matrix<T, R, C>::set_row(std::size_t index, const RowType& value) noexcept
    {
        for (std::size_t c = 0; c < C; ++c)
        {
            m_data[index * C + c] = value[c];
        }
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::operator+(const Matrix& other) const noexcept
    {
        Matrix result;
        for (std::size_t i = 0; i < kSize; ++i)
        {
            result.m_data[i] = m_data[i] + other.m_data[i];
        }
        return result;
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
        Matrix result;
        for (std::size_t i = 0; i < kSize; ++i)
        {
            result.m_data[i] = m_data[i] - other.m_data[i];
        }
        return result;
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
        Matrix result;
        for (std::size_t i = 0; i < kSize; ++i)
        {
            result.m_data[i] = m_data[i] * scalar;
        }
        return result;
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
        Matrix result;
        for (std::size_t i = 0; i < kSize; ++i)
        {
            result.m_data[i] = m_data[i] / scalar;
        }
        return result;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C>& Matrix<T, R, C>::operator/=(ValueType scalar) noexcept
    {
        for (std::size_t i = 0; i < kSize; ++i)
        {
            m_data[i] /= scalar;
        }
        return *this;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::operator-() const noexcept
    {
        Matrix result;
        for (std::size_t i = 0; i < kSize; ++i)
        {
            result.m_data[i] = -m_data[i];
        }
        return result;
    }

    // 矩阵乘法：result(r, k) = sum_c (*this)(r, c) * other(c, k)
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    template <std::size_t K>
    constexpr Matrix<T, R, K> Matrix<T, R, C>::operator*(const Matrix<T, C, K>& other) const noexcept
    {
        Matrix<T, R, K> result;
        for (std::size_t r = 0; r < R; ++r)
        {
            for (std::size_t k = 0; k < K; ++k)
            {
                ValueType sum = ValueType{0};
                for (std::size_t c = 0; c < C; ++c)
                {
                    sum += m_data[r * C + c] * other(c, k);
                }
                result(r, k) = sum;
            }
        }
        return result;
    }

    // 矩阵与向量相乘的通用情形：result(r) = sum_c (*this)(r, c) * vector(c)
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr typename Matrix<T, R, C>::ColumnType Matrix<T, R, C>::operator*(const Vector<T, C>& vector) const noexcept
    {
        ColumnType result;
        for (std::size_t r = 0; r < R; ++r)
        {
            ValueType sum = ValueType{0};
            for (std::size_t c = 0; c < C; ++c)
            {
                sum += m_data[r * C + c] * vector[c];
            }
            result[r] = sum;
        }
        return result;
    }

    // 矩阵与向量相乘的特殊情形：把 D 维向量当作齐次坐标点 (x, y, ..., 1)
    // 先用 (D+1) x (D+1) 方阵做变换，再除以齐次分量 w 得到 D 维结果
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    template <std::size_t D> requires (R == C && D > 0 && D + 1 == C)
    constexpr Vector<T, D> Matrix<T, R, C>::operator*(const Vector<T, D>& point) const noexcept
    {
        // 补齐末位 1 后做变换，得到 D+1 维齐次坐标
        ValueType homogeneous[D + 1] = {};
        for (std::size_t r = 0; r < D + 1; ++r)
        {
            ValueType sum = ValueType{0};
            for (std::size_t c = 0; c < D; ++c)
            {
                sum += m_data[r * C + c] * point[c];
            }
            sum += m_data[r * C + D];   // 末位为 1，等价于直接加上最后一列
            homogeneous[r] = sum;
        }

        // 透视除法：把齐次坐标重新映射回 D 维
        Vector<T, D> result;
        for (std::size_t i = 0; i < D; ++i)
        {
            result[i] = homogeneous[i] / homogeneous[D];
        }
        return result;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    template <std::size_t D> requires (R == C && D > 0 && D + 1 == C)
    constexpr Vector<T, D> Matrix<T, R, C>::transform_point(const Vector<T, D>& point) const noexcept
    {
        return (*this) * point;
    }

    // 方向向量末位补 0，故最后一列（平移）不会参与计算
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    template <std::size_t D> requires (R == C && D > 0 && D + 1 == C)
    constexpr Vector<T, D> Matrix<T, R, C>::transform_direction(const Vector<T, D>& direction) const noexcept
    {
        Vector<T, D> result;
        for (std::size_t r = 0; r < D; ++r)
        {
            ValueType sum = ValueType{0};
            for (std::size_t c = 0; c < D; ++c)
            {
                sum += m_data[r * C + c] * direction[c];
            }
            result[r] = sum;
        }
        return result;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, C, R> Matrix<T, R, C>::transposed() const noexcept
    {
        Matrix<T, C, R> result;
        for (std::size_t r = 0; r < R; ++r)
        {
            for (std::size_t c = 0; c < C; ++c)
            {
                result(c, r) = m_data[r * C + c];
            }
        }
        return result;
    }

    // 高斯消元 + 部分主元求行列式
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr T Matrix<T, R, C>::determinant() const noexcept requires (R == C)
    {
        Matrix work = *this;
        ValueType det = ValueType{1};

        for (std::size_t i = 0; i < R; ++i)
        {
            // 在第 i 列中选取绝对值最大的行作为主元，避免除以过小的数
            std::size_t pivot = i;
            for (std::size_t r = i + 1; r < R; ++r)
            {
                if (abs_value(work(r, i)) > abs_value(work(pivot, i)))
                {
                    pivot = r;
                }
            }

            // 该列全为 0，矩阵奇异，行列式为 0
            if (abs_value(work(pivot, i)) < kEpsilon)
            {
                return ValueType{0};
            }

            // 交换两行会改变行列式的符号
            if (pivot != i)
            {
                work.swap_rows(i, pivot);
                det = -det;
            }

            det *= work(i, i);

            // 用第 i 行消去下方各行的第 i 列
            for (std::size_t r = i + 1; r < R; ++r)
            {
                const ValueType factor = work(r, i) / work(i, i);
                for (std::size_t c = i; c < R; ++c)
                {
                    work(r, c) -= factor * work(i, c);
                }
            }
        }

        return det;
    }

    // 高斯-约当消元 + 部分主元求逆矩阵
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> Matrix<T, R, C>::inverted() const noexcept requires (R == C)
    {
        Matrix left = *this;                // 左半部分，消元后化为单位矩阵
        Matrix right = Matrix::identity();  // 右半部分，同步变换后即为逆矩阵

        for (std::size_t i = 0; i < R; ++i)
        {
            std::size_t pivot = i;
            for (std::size_t r = i + 1; r < R; ++r)
            {
                if (abs_value(left(r, i)) > abs_value(left(pivot, i)))
                {
                    pivot = r;
                }
            }

            // 奇异矩阵不可逆，返回零矩阵
            if (abs_value(left(pivot, i)) < kEpsilon)
            {
                return Matrix{};
            }

            if (pivot != i)
            {
                left.swap_rows(i, pivot);
                right.swap_rows(i, pivot);
            }

            // 把主元归一化为 1
            const ValueType inv_pivot = ValueType{1} / left(i, i);
            for (std::size_t c = 0; c < R; ++c)
            {
                left(i, c) *= inv_pivot;
                right(i, c) *= inv_pivot;
            }

            // 用第 i 行消去其余所有行的第 i 列
            for (std::size_t r = 0; r < R; ++r)
            {
                if (r == i)
                {
                    continue;
                }

                const ValueType factor = left(r, i);
                if (factor == ValueType{0})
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

        return right;
    }

    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr T Matrix<T, R, C>::trace() const noexcept requires (R == C)
    {
        ValueType sum = ValueType{0};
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
            result(i, i) = ValueType{1};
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
} // namespace CPURenderer::Math
