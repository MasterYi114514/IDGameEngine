#pragma once

#include "IDMathCore.hpp"
#include "Vector.hpp"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace ID::Math
{
    /**
     *  矩阵的对齐策略：与 Vector 相同——只有对象大小是 16 的整数倍时才对齐到 16。
     *  Mat4（64 字节）与 Mat2（16 字节）对齐；Mat3 是 36 字节，对齐只会把 sizeof
     *  撑到 48 且行首依然不同余，因此保持自然对齐。
     */
    template <typename T, std::size_t R, std::size_t C>
    inline constexpr std::size_t kMatrixAlignment =
        (((R * C) * sizeof(T)) % 16 == 0 && (R * C) >= 4) ? std::size_t{ 16 } : alignof(T);

    // R 行 C 列的矩阵，按行优先（row-major）顺序存储
    /**
     *  R 行 C 列、行优先（row-major）存储的矩阵。
     *
     *  实现放在哪里：本头只留声明与一行式访问器（`(r, c)` / `[r]` / `data` / 迭代器）；
     *  带逻辑的成员（乘法、转置、行列式、求逆、高斯消元）的定义在
     *  `IDMath/Detail/MatrixImpl.hpp`。
     */
    template <typename T, std::size_t R, std::size_t C>
    requires IsDecimal<T>
    class ID_MATH_API alignas(kMatrixAlignment<T, R, C>) Matrix
    {
    public:
        using ValueType = T;                        // 元素类型
        using RowType = Vector<ValueType, C>;       // 行向量类型
        using ColumnType = Vector<ValueType, R>;    // 列向量类型

        static constexpr std::size_t kRows = R;     // 行数
        static constexpr std::size_t kCols = C;     // 列数
        static constexpr std::size_t kSize = R * C; // 元素个数
        static constexpr std::size_t kAlignment = kMatrixAlignment<T, R, C>;
        static constexpr bool kIsSquare = (R == C); // 是否为方阵

        // 判定矩阵是否（数值上）奇异时的相对阈值。
        // 判别式是 |det| > eps × (各行元素最大绝对值之积)——即“归一化行列式”，
        // 对整体缩放的矩阵不敏感，见 invert() / determinant()。
        static constexpr ValueType kRelativeEpsilon =
            std::is_same_v<ValueType, float> ? ValueType{ 1e-6f } : ValueType{ 1e-12 };

        static_assert(R > 0 && C > 0, "Matrix 的行数和列数必须大于 0");

    public:
        // 构造函数与析构函数
        constexpr Matrix() noexcept : m_data{} { } // 零矩阵
        ~Matrix() = default;

        constexpr Matrix(const Matrix&) noexcept = default;
        constexpr Matrix& operator=(const Matrix&) noexcept = default;

        constexpr Matrix(Matrix&&) noexcept = default;
        constexpr Matrix& operator=(Matrix&&) noexcept = default;

        // 不初始化：只有库内部“先写满再读”的场景才会用到
        constexpr explicit Matrix(UninitializedTag) noexcept { }

        // 可变长参数模板构造函数，按行优先顺序填充，未传入的元素将被默认初始化为 0
        template <typename... Args> requires (sizeof...(Args) > 0 && sizeof...(Args) <= kSize && (std::is_convertible_v<Args, ValueType> && ...))
        explicit constexpr Matrix(Args&&... args) noexcept
            : m_data{ static_cast<ValueType>(std::forward<Args>(args))... } { }

        // 逐行构造，按自上而下的顺序传入 R 个行向量
        template <typename... Args> requires (sizeof...(Args) == R && (std::is_same_v<std::decay_t<Args>, typename Matrix<T, R, C>::RowType> && ...))
        explicit constexpr Matrix(Args&&... rows) noexcept;

    public:
        // 元素访问：matrix(row, col)
        ID_FORCEINLINE constexpr const ValueType& operator()(std::size_t row, std::size_t col) const noexcept { return m_data[row * C + col]; }
        ID_FORCEINLINE constexpr ValueType& operator()(std::size_t row, std::size_t col) noexcept { return m_data[row * C + col]; }

        // 行访问：matrix[row][col]，返回第 row 行的首地址
        ID_FORCEINLINE constexpr const ValueType* operator[](std::size_t row) const noexcept { return m_data + row * C; }
        ID_FORCEINLINE constexpr ValueType* operator[](std::size_t row) noexcept { return m_data + row * C; }

        // 取整行 / 整列 / 设置整行 / 设置整列
        ID_FORCEINLINE constexpr RowType    row(std::size_t index) const noexcept;
        ID_FORCEINLINE constexpr ColumnType column(std::size_t index) const noexcept;
        ID_FORCEINLINE constexpr void       set_row(std::size_t index, const RowType& value) noexcept;
        ID_FORCEINLINE constexpr void       set_column(std::size_t index, const ColumnType& value) noexcept;

        // 获取原始数据指针（行优先连续存储）
        ID_FORCEINLINE constexpr const ValueType* data() const noexcept { return m_data; }
        ID_FORCEINLINE constexpr ValueType* data() noexcept { return m_data; }

        // 迭代器的支持
        using iterator = ValueType*;
        using const_iterator = const ValueType*;

        ID_FORCEINLINE constexpr iterator begin() noexcept { return m_data; }
        ID_FORCEINLINE constexpr iterator end() noexcept { return m_data + kSize; }

        ID_FORCEINLINE constexpr const_iterator begin() const noexcept { return m_data; }
        ID_FORCEINLINE constexpr const_iterator end() const noexcept { return m_data + kSize; }

        // 维度信息
        static constexpr std::size_t rows() noexcept { return R; }
        static constexpr std::size_t cols() noexcept { return C; }

    public:
        /**
         *  @brief 逐元素精确相等（`==`）
         *  @return 全部元素逐位相等返回 `true`；任一元素是 NaN 时返回 `false`（NaN 不等于自身）
         */
        ID_FORCEINLINE constexpr bool operator==(const Matrix& other) const noexcept;

        ID_FORCEINLINE constexpr bool operator!=(const Matrix& other) const noexcept;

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
        ID_FORCEINLINE constexpr Matrix<ValueType, R, K> operator*(const Matrix<ValueType, C, K>& other) const noexcept;

        // 矩阵与向量相乘（通用情形）：C 维列向量 -> R 维列向量
        ID_FORCEINLINE constexpr ColumnType operator*(const Vector<ValueType, C>& vector) const noexcept;

        // 转置：(R x C) -> (C x R)
        constexpr Matrix<ValueType, C, R> transposed() const noexcept;

        // 方阵的行列式、逆矩阵与迹
        constexpr ValueType determinant() const noexcept requires (R == C);
        constexpr ValueType trace() const noexcept requires (R == C);

        // 求逆：成功时写入 out 并返回 true；奇异时**不修改** out 并返回 false。
        // 判定阈值是相对的（见 kRelativeEpsilon），因此“数值尺度很小但条件数正常”
        // 的矩阵不会被误判为奇异。
        // 4x4 且末行是 (0,0,0,1) 时走仿射快路径：只对左上 3x3 求逆，再把平移列换成 −A⁻¹·t
        //（t 是原矩阵的平移列；只有纯平移 A = I 时才等于“把平移列取反”）；
        // 签名、失败语义与“失败不修改 out”不变。判定入口是 Detail 层的
        // is_affine_matrix()（与公开的 ID::Math::is_affine 共用同一判据）。
        constexpr bool invert(Matrix& out) const noexcept requires (R == C);

        // 求逆的便捷形式：奇异时返回零矩阵（老行为），需要判断失败请用 invert()
        constexpr Matrix inverted() const noexcept requires (R == C);

        /**
         *  @brief 余子式：删去第 row 行与第 col 列后的子矩阵行列式乘以 `(-1)^(row+col)`
         *  @param row 被删的行下标，`0 <= row < R`
         *  @param col 被删的列下标，`0 <= col < C`
         *  @return 带符号的余子式；2 / 3 / 4 阶用显式公式，更大阶取子矩阵行列式
         *  @note 仅方阵且阶数 >= 2；1x1 没有余子式（子式是 0x0 行列式）
         */
        constexpr ValueType cofactor(std::size_t row, std::size_t col) const noexcept requires (R == C && R >= 2);

        /**
         *  @brief 伴随矩阵：余子式矩阵的转置
         *  @return 满足 `M * adjugate(M) == det(M) * I` 的矩阵；1x1 的伴随矩阵是 `[1]`
         *  @note 仅方阵；与 `inverted()` 的区别是失败语义、不除以行列式
         */
        constexpr Matrix adjugate() const noexcept requires (R == C);

        /**
         *  @brief 列 Gram–Schmidt 正交化后单位化（写入调用方提供的对象）
         *  @param out 成功时写入正交化结果；**失败时不修改**（调用方复用已有对象，热路径避免可选类型构造）
         *  @return 每一列在正交化后的长度平方都大于 `Vector::kZeroToleranceSquared` 时返回 `true`；
         *          任一列退化（零列或与前面的列线性相关）返回 `false`
         *  @note 仅方阵；列序保持不变，输出的列两两正交且单位长度；`out` 可以与 `*this` 是同一个对象
         */
        constexpr bool try_orthonormalize(Matrix& out) const noexcept requires (R == C);

        // 就地正交化：失败时不修改 `*this`
        constexpr bool try_orthonormalize() noexcept requires (R == C);

        /**
         *  @brief 正交性判定：列两两正交且单位长度
         *  @param tolerance 容差：每列长度与 1 之差、每对列的点积绝对值都不超过它
         *  @return 全部满足返回 `true`；任一元素为 NaN 时返回 `false`
         *  @note 仅方阵；容差按传入值，不另外乘以矩阵尺度
         */
        constexpr bool is_orthogonal(ValueType tolerance) const noexcept requires (R == C);

        // 单位矩阵与零矩阵
        static constexpr Matrix identity() noexcept requires (R == C);
        static constexpr Matrix zero() noexcept { return Matrix{}; }

    private:
        // 交换两行，用于高斯消元时选取主元
        constexpr void swap_rows(std::size_t lhs, std::size_t rhs) noexcept;

        // 矩阵中各行最大绝对值之积：det 除以它得到与尺度无关的“归一化行列式”
        constexpr ValueType row_scale_product() const noexcept;

        // 通用高斯-约当求逆（2x2 / 3x3 / 4x4 有硬编码快路径，只有更大的维度才会走到这里）
        constexpr bool invert_gauss(Matrix& out) const noexcept;

        // 通用高斯消元求行列式（同上，只有更大的维度才会走到这里）
        constexpr ValueType determinant_gauss() const noexcept;

    private:
        ValueType m_data[kSize];        // 行优先存储的数据数组（默认构造负责清零）
    };

    // 类型别名（按行数 x 列数命名）
    using Mat2 = Matrix<float, 2, 2>;
    using Mat3 = Matrix<float, 3, 3>;
    using Mat4 = Matrix<float, 4, 4>;

    using Mat2d = Matrix<double, 2, 2>;
    using Mat3d = Matrix<double, 3, 3>;
    using Mat4d = Matrix<double, 4, 4>;

    // 数乘的对称形式：scalar * matrix，等价于 matrix * scalar
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr Matrix<T, R, C> operator*(T scalar, const Matrix<T, R, C>& matrix) noexcept;

    /**
     *  @brief 逐元素近似相等：`|a(r,c) - b(r,c)| <= tolerance`
     *  @return 全部元素满足不等式返回 `true`；任一元素为 NaN 时返回 `false`
     *  @note 容差是绝对值，不乘矩阵尺度；需要相对容差时由调用方按尺度自行给出
     */
    template <typename T, std::size_t R, std::size_t C> requires IsDecimal<T>
    constexpr bool approx_equal(const Matrix<T, R, C>& a, const Matrix<T, R, C>& b, T tolerance) noexcept;
} // namespace ID::Math

// 成员函数的模板定义放在 Detail/MatrixImpl.hpp 中，在此包含以保证 Matrix.hpp 自包含。
// 该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/MatrixImpl.hpp"
