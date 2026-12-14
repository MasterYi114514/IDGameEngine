#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>
#include <concepts>

#include "IDMathCore.hpp"

namespace ID::Math
{
    template <typename T>
    concept IsDecimal = std::is_same_v<T, float> || std::is_same_v<T, double>;

    template <typename T>
    concept IsArithmetic = std::is_arithmetic_v<T>;

    /**
     *  跳过零初始化的构造标签。
     *
     *  默认构造的 Vector/Matrix 是零值，这在语义上是必须的；但运算结果对象随后会被
     *  每个分量逐一写入，先清零就是纯死存储。本标签只给库内部的运算实现使用：
     *  拿到的对象在任何读写之前必须先写满，否则读到的是不确定值。
     */
    struct UninitializedTag
    {
        explicit constexpr UninitializedTag() noexcept = default;
    };
    inline constexpr UninitializedTag kUninitialized{};

    /**
     *  向量的对齐策略。
     *
     *  只有当“整个对象的大小是 16 的整数倍”时，16 字节对齐才真正有价值：
     *  数组元素彼此同余对齐、可以走 aligned 访存，且不产生尾部填充。
     *  因此：
     *  - Vec4 / Vec4d（16 字节）→ alignas(16)，sizeof 不变；
     *  - Vec2（8 字节）、Vec3（12 字节）→ 保持自然对齐，布局紧凑，
     *    维持“Vec3 就是 12 字节、可以直接上传顶点缓冲”的约定。
     *
     *  注意：对齐不等于按值传参零成本。Windows x64 ABI 对 12/16 字节聚合一律按
     *  引用传递，Vec3/Vec4 按值传参仍会经过内存——热路径请用 const& 或直接吃
     *  Matrix 的成员函数，库内部已把数据搬进寄存器后再算。
     */
    template <typename T, std::size_t N>
    inline constexpr std::size_t kVectorAlignment =
        (((N * sizeof(T)) % 16 == 0) && N >= 4) ? std::size_t{ 16 } : alignof(T);

    /**
     *  定长向量值类型：`N` 个 `T` 分量，下标 / 指针语义与数组一致。
     *
     *  实现放在哪里：本头只留声明与一行式访问器（`[]` / `data` / 迭代器）；
     *  带逻辑的成员与 `scalar * vector` 的定义在 `IDMath/Detail/VectorImpl.hpp`。
     */
    template <typename T, std::size_t N>
    class ID_MATH_API alignas(kVectorAlignment<T, N>) Vector
    {
    public:
        using ValueType = T;
        using Self      = Vector<T, N>;

        static constexpr std::size_t kDimension = N;
        static constexpr std::size_t kAlignment = kVectorAlignment<T, N>;

        static_assert(N > 0, "Vector 的维度必须大于 0");

        // 零向量判定阈值，比较长度平方以省掉一次开方；float 与 double 各自取值
        static constexpr ValueType kZeroToleranceSquared =
            std::is_same_v<ValueType, float> ? ValueType{ 1e-12f } : ValueType{ 1e-24 };

    public:
        // 构造函数与析构函数
        constexpr Vector() noexcept : m_data{} { } // 零向量
        ~Vector() = default;

        constexpr Vector(const Vector&) noexcept = default;
        constexpr Vector& operator=(const Vector&) noexcept = default;

        constexpr Vector(Vector&&) noexcept = default;
        constexpr Vector& operator=(Vector&&) noexcept = default;

        // 不初始化：只有库内部“先写满再读”的场景才会用到
        constexpr explicit Vector(UninitializedTag) noexcept { }

        // 可变长参数模板构造函数，允许传入的参数个数小于 N，未传入的参数将被默认初始化为 0
        template <typename... Args> requires (sizeof...(Args) <= N && (std::is_convertible_v<Args, ValueType> && ...))
        explicit constexpr Vector(Args&&... args) noexcept : m_data{ static_cast<ValueType>(std::forward<Args>(args))... } { }

    public:
        // `[]` 的重载
        ID_FORCEINLINE constexpr const ValueType& operator[](std::size_t index) const noexcept { return m_data[index]; }
        ID_FORCEINLINE constexpr ValueType& operator[](std::size_t index) noexcept { return m_data[index]; }

        // 获取原始数据指针
        ID_FORCEINLINE constexpr const ValueType* data() const noexcept { return m_data; }
        ID_FORCEINLINE constexpr ValueType* data() noexcept { return m_data; }

        // 迭代器的支持
        using iterator = ValueType*;
        using const_iterator = const ValueType*;

        ID_FORCEINLINE constexpr iterator begin() noexcept { return m_data; }
        ID_FORCEINLINE constexpr iterator end() noexcept { return m_data + N; }

        ID_FORCEINLINE constexpr const_iterator begin() const noexcept { return m_data; }
        ID_FORCEINLINE constexpr const_iterator end() const noexcept { return m_data + N; }

    public:
        // 与长度有关的向量计算（仅对 ValueType 为 float 或 double 进行实现）
        ID_FORCEINLINE constexpr ValueType length() const noexcept requires IsDecimal<ValueType>;         // 计算向量长度
        ID_FORCEINLINE constexpr ValueType length_squared() const noexcept requires IsDecimal<ValueType>; // 计算向量长度的平方

        // 单位化：返回副本 / 就地修改；零向量时结果是 NaN，调用方须自行保证非零
        ID_FORCEINLINE constexpr Vector normalized() const noexcept requires IsDecimal<ValueType>;
        ID_FORCEINLINE constexpr Vector& normalize() noexcept requires IsDecimal<ValueType>;

        // 单位化的安全版本：长度（平方）不大于阈值时不改动 *this 并返回 false
        ID_FORCEINLINE constexpr bool try_normalize() noexcept requires IsDecimal<ValueType>;

        ID_FORCEINLINE constexpr bool is_zero() const noexcept requires IsDecimal<ValueType>; // 判断向量是否为零向量

        ID_FORCEINLINE constexpr ValueType dot(const Vector& other) const noexcept requires IsArithmetic<ValueType>;               // 计算点积
        ID_FORCEINLINE constexpr Vector    cross(const Vector& other) const noexcept requires (IsArithmetic<ValueType> && N == 3); // 计算叉积，仅对三维向量支持

        // 加减运算
        ID_FORCEINLINE constexpr Vector  operator+(const Vector& other) const noexcept requires IsArithmetic<ValueType>;
        ID_FORCEINLINE constexpr Vector& operator+=(const Vector& other) noexcept requires IsArithmetic<ValueType>;
        ID_FORCEINLINE constexpr Vector  operator-(const Vector& other) const noexcept requires IsArithmetic<ValueType>;
        ID_FORCEINLINE constexpr Vector& operator-=(const Vector& other) noexcept requires IsArithmetic<ValueType>;

        // 逐项乘运算
        ID_FORCEINLINE constexpr Vector  operator*(const Vector& other) const noexcept requires IsArithmetic<ValueType>;
        ID_FORCEINLINE constexpr Vector& operator*=(const Vector& other) noexcept requires IsArithmetic<ValueType>;

        // 数乘运算
        ID_FORCEINLINE constexpr Vector  operator*(ValueType scalar) const noexcept requires IsArithmetic<ValueType>;
        ID_FORCEINLINE constexpr Vector& operator*=(ValueType scalar) noexcept requires IsArithmetic<ValueType>;

        // 数除运算
        ID_FORCEINLINE constexpr Vector  operator/(ValueType scalar) const noexcept requires IsArithmetic<ValueType>;
        ID_FORCEINLINE constexpr Vector& operator/=(ValueType scalar) noexcept requires IsArithmetic<ValueType>;

        // 负号
        ID_FORCEINLINE constexpr Vector  operator-() const noexcept requires IsArithmetic<ValueType>;

    private:
        ValueType m_data[N];            // 数据数组（默认构造负责清零，见构造函数）
    };

    // 数乘的对称形式：scalar * vector
    template <typename T, std::size_t N> requires IsArithmetic<T>
    constexpr Vector<T, N> operator*(T scalar, const Vector<T, N>& vector) noexcept;

    // 类型别名
    using Vec2  = Vector<float, 2>;
    using Vec3  = Vector<float, 3>;
    using Vec4  = Vector<float, 4>;

    using Vec2d = Vector<double, 2>;
    using Vec3d = Vector<double, 3>;
    using Vec4d = Vector<double, 4>;
} // namespace ID::Math

// 成员函数与自由函数的模板定义放在 Detail/VectorImpl.hpp 中，在此包含以保证 Vector.hpp 自包含。
// 该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/VectorImpl.hpp"
