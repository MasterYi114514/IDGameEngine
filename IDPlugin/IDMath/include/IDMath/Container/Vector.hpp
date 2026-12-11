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

    template <typename T, std::size_t N>
    class ID_MATH_API Vector
    {
    public:
        using ValueType = T;
        static constexpr std::size_t kDimension = N;

    public:
        // 构造函数与析构函数
        constexpr Vector() noexcept = default;
        ~Vector() = default;

        constexpr Vector(const Vector&) noexcept = default;
        constexpr Vector& operator=(const Vector&) noexcept = default;

        constexpr Vector(Vector&&) noexcept = default;
        constexpr Vector& operator=(Vector&&) noexcept = default;

        // 可变长参数模板构造函数，允许传入的参数个数小于 N，未传入的参数将被默认初始化为 0
        template <typename... Args> requires (sizeof...(Args) <= N && (std::is_convertible_v<Args, ValueType> && ...))
        explicit constexpr Vector(Args&&... args) : m_data{ static_cast<ValueType>(std::forward<Args>(args))... } { }

    public:
        // `[]` 的重载
        constexpr const ValueType& operator[](std::size_t index) const noexcept { return m_data[index]; }
        constexpr ValueType& operator[](std::size_t index) noexcept { return m_data[index]; }

        // 获取原始数据指针
        constexpr const ValueType* data() const noexcept { return m_data; }
        constexpr ValueType* data() noexcept { return m_data; }

        // 迭代器的支持
        using iterator = ValueType*;
        using const_iterator = const ValueType*;

        constexpr iterator begin() noexcept { return m_data; }
        constexpr iterator end() noexcept { return m_data + N; }

        constexpr const_iterator begin() const noexcept { return m_data; }
        constexpr const_iterator end() const noexcept { return m_data + N; }

    public:
        // 与长度有关的向量计算（仅对 ValueType 为 float 或 double 进行实现）
        constexpr ValueType length() const noexcept requires IsDecimal<ValueType>;         // 计算向量长度
        constexpr ValueType length_squared() const noexcept requires IsDecimal<ValueType>; // 计算向量长度的平方
        constexpr Vector&   normalize() noexcept requires IsDecimal<ValueType>;            // 单位化向量，直接返回单位化后的 *this
        constexpr bool      is_zero() const noexcept requires IsDecimal<ValueType>;        // 判断向量是否为零向量

        constexpr ValueType dot(const Vector& other) const noexcept requires IsArithmetic<ValueType>;                // 计算点积
        constexpr Vector    cross(const Vector& other) const noexcept requires (IsArithmetic<ValueType> && N == 3);  // 计算叉积，仅对三维向量支持

        // 加减运算
        constexpr Vector  operator+(const Vector& other) const noexcept requires IsArithmetic<ValueType>;
        constexpr Vector& operator+=(const Vector& other) noexcept requires IsArithmetic<ValueType>;
        constexpr Vector  operator-(const Vector& other) const noexcept requires IsArithmetic<ValueType>;
        constexpr Vector& operator-=(const Vector& other) noexcept requires IsArithmetic<ValueType>;

        // 逐项乘运算
        constexpr Vector  operator*(const Vector& other) const noexcept requires IsArithmetic<ValueType>;
        constexpr Vector& operator*=(const Vector& other) noexcept requires IsArithmetic<ValueType>;

        // 数乘运算
        constexpr Vector  operator*(ValueType scalar) const noexcept requires IsArithmetic<ValueType>;
        constexpr Vector& operator*=(ValueType scalar) noexcept requires IsArithmetic<ValueType>;

        // 数除运算
        constexpr Vector  operator/(ValueType scalar) const noexcept requires IsArithmetic<ValueType>;
        constexpr Vector& operator/=(ValueType scalar) noexcept requires IsArithmetic<ValueType>;

        // 负号
        constexpr Vector  operator-() const noexcept requires IsArithmetic<ValueType>;

    private:
        ValueType m_data[N]{};          // 数据数组
    };

    // 类型别名
    using Vec2 = Vector<float, 2>;
    using Vec3 = Vector<float, 3>;
    using Vec4 = Vector<float, 4>;
} // namespace CPURenderer::Math

// 成员函数的模板定义放在 VectorImpl.hpp 中，在此包含以保证 Vector.hpp 自包含
#include "VectorImpl.hpp"