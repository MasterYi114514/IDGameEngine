#pragma once

#include "IDMathCore.hpp"
#include "Vector.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace ID::Math
{
    // R 行 C 列的矩阵，按行优先（row-major）顺序存储
    template <typename T, std::size_t R, std::size_t C>
    requires IsDecimal<T>
    class ID_MATH_API Matrix
    {
    public:
        using ValueType = T;                        // 元素类型
        using RowType = Vector<ValueType, C>;       // 行向量类型
        using ColumnType = Vector<ValueType, R>;    // 列向量类型

        static constexpr std::size_t kRows = R;     // 行数
        static constexpr std::size_t kCols = C;     // 列数
        static constexpr std::size_t kSize = R * C; // 元素个数
        static constexpr bool kIsSquare = (R == C); // 是否为方阵

        static_assert(R > 0 && C > 0, "Matrix 的行数和列数必须大于 0");

    public:
        // 构造函数与析构函数
        constexpr Matrix() noexcept = default;
        ~Matrix() = default;

        constexpr Matrix(const Matrix&) noexcept = default;
        constexpr Matrix& operator=(const Matrix&) noexcept = default;

        constexpr Matrix(Matrix&&) noexcept = default;
        constexpr Matrix& operator=(Matrix&&) noexcept = default;

        // 可变长参数模板构造函数，按行优先顺序填充，未传入的元素将被默认初始化为 0
        template <typename... Args> requires (sizeof...(Args) > 0 && sizeof...(Args) <= kSize && (std::is_convertible_v<Args, ValueType> && ...))
        explicit constexpr Matrix(Args&&... args) noexcept
            : m_data{ static_cast<ValueType>(std::forward<Args>(args))... } { }

        // 逐行构造，按自上而下的顺序传入 R 个行向量
        template <typename... Args> requires (sizeof...(Args) == R && (std::is_same_v<std::decay_t<Args>, RowType> && ...))
        explicit constexpr Matrix(Args&&... rows) noexcept : m_data{}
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

    public:
        // 元素访问：matrix(row, col)
        constexpr const ValueType& operator()(std::size_t row, std::size_t col) const noexcept { return m_data[row * C + col]; }
        constexpr ValueType& operator()(std::size_t row, std::size_t col) noexcept { return m_data[row * C + col]; }

        // 行访问：matrix[row][col]，返回第 row 行的首地址
        constexpr const ValueType* operator[](std::size_t row) const noexcept { return m_data + row * C; }
        constexpr ValueType* operator[](std::size_t row) noexcept { return m_data + row * C; }

        // 取整行 / 整列 / 设置整行
        constexpr RowType    row(std::size_t index) const noexcept;
        constexpr ColumnType column(std::size_t index) const noexcept;
        constexpr void       set_row(std::size_t index, const RowType& value) noexcept;

        // 获取原始数据指针（行优先连续存储）
        constexpr const ValueType* data() const noexcept { return m_data; }
        constexpr ValueType* data() noexcept { return m_data; }

        // 迭代器的支持
        using iterator = ValueType*;
        using const_iterator = const ValueType*;

        constexpr iterator begin() noexcept { return m_data; }
        constexpr iterator end() noexcept { return m_data + kSize; }

        constexpr const_iterator begin() const noexcept { return m_data; }
        constexpr const_iterator end() const noexcept { return m_data + kSize; }

        // 维度信息
        static constexpr std::size_t rows() noexcept { return R; }
        static constexpr std::size_t cols() noexcept { return C; }

    public:
        // 加减运算
        constexpr Matrix  operator+(const Matrix& other) const noexcept;
        constexpr Matrix& operator+=(const Matrix& other) noexcept;
        constexpr Matrix  operator-(const Matrix& other) const noexcept;
        constexpr Matrix& operator-=(const Matrix& other) noexcept;

        // 数乘运算
        constexpr Matrix  operator*(ValueType scalar) const noexcept;
        constexpr Matrix& operator*=(ValueType scalar) noexcept;

        // 数除运算
        constexpr Matrix  operator/(ValueType scalar) const noexcept;
        constexpr Matrix& operator/=(ValueType scalar) noexcept;

        // 负号
        constexpr Matrix operator-() const noexcept;

        // 矩阵乘法：(R x C) * (C x K) -> (R x K)
        template <std::size_t K>
        constexpr Matrix<ValueType, R, K> operator*(const Matrix<ValueType, C, K>& other) const noexcept;

        // 矩阵与向量相乘（通用情形）：C 维列向量 -> R 维列向量
        constexpr ColumnType operator*(const Vector<ValueType, C>& vector) const noexcept;

        // 矩阵与向量相乘（特殊情形）：把 C-1 维向量当作齐次坐标点（末位补 1），
        // 做透视除法后返回 C-1 维向量
        // 仅对 R == C 的方阵提供，例如 Mat3 * Vec2、Mat4 * Vec3
        template <std::size_t D = C - 1> requires (R == C && D > 0 && D + 1 == C)
        constexpr Vector<ValueType, D> operator*(const Vector<ValueType, D>& point) const noexcept;

        // 点的齐次变换：末位补 1，并做透视除法（与上面的特殊 operator* 等价）
        template <std::size_t D = C - 1> requires (R == C && D > 0 && D + 1 == C)
        constexpr Vector<ValueType, D> transform_point(const Vector<ValueType, D>& point) const noexcept;

        // 方向向量的变换：末位补 0，因此不受平移影响
        template <std::size_t D = C - 1> requires (R == C && D > 0 && D + 1 == C)
        constexpr Vector<ValueType, D> transform_direction(const Vector<ValueType, D>& direction) const noexcept;

        // 转置：(R x C) -> (C x R)
        constexpr Matrix<ValueType, C, R> transposed() const noexcept;

        // 方阵的行列式、逆矩阵与迹
        constexpr ValueType determinant() const noexcept requires (R == C);
        constexpr Matrix    inverted() const noexcept requires (R == C);
        constexpr ValueType trace() const noexcept requires (R == C);

        // 单位矩阵与零矩阵
        static constexpr Matrix identity() noexcept requires (R == C);
        static constexpr Matrix zero() noexcept { return Matrix{}; }

    private:
        // 交换两行，用于高斯消元时选取主元
        constexpr void swap_rows(std::size_t lhs, std::size_t rhs) noexcept;

        // 返回绝对值，用于选取主元
        static constexpr ValueType abs_value(ValueType value) noexcept { return value < ValueType{0} ? -value : value; }

        // 判定主元是否为零的阈值，float 与 double 使用不同的精度
        static constexpr ValueType kEpsilon = std::is_same_v<ValueType, float> ? ValueType{1e-6f} : ValueType{1e-12};

    private:
        ValueType m_data[kSize]{};      // 行优先存储的数据数组
    };

    // 类型别名（按行数 x 列数命名）
    using Mat2 = Matrix<float, 2, 2>;
    using Mat3 = Matrix<float, 3, 3>;
    using Mat4 = Matrix<float, 4, 4>;
} // namespace CPURenderer::Math

// 成员函数的模板定义放在 MatrixImpl.hpp 中，在此包含以保证 Matrix.hpp 自包含
#include "MatrixImpl.hpp"
