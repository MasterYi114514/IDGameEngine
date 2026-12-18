#pragma once

/**
 *  `Geometry3D::BasicPosition<T>` 的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  这里放复合赋值、自由运算符与位置工具函数：它们都是单表达式转发，但数量多、成对出现，
 *  留在公开头里会让“位置是点不是位移”的约定淹没在运算符样板中。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Geometry/3D/Position.hpp` 在**末尾**包含。
 *
 *  定义都是 `constexpr`（隐式 inline），因此多个翻译单元同时包含不会重复定义。
 */

#include "IDMath/Geometry/3D/Position.hpp"

namespace ID::Math::Geometry3D
{
    // ---------------------------------------------------------------- 复合赋值
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T>& BasicPosition<T>::operator+=(const VectorType& displacement) noexcept
    {
        this->underlying() += displacement;
        return *this;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T>& BasicPosition<T>::operator-=(const VectorType& displacement) noexcept
    {
        this->underlying() -= displacement;
        return *this;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T>& BasicPosition<T>::operator*=(T scalar) noexcept
    {
        this->underlying() *= scalar;
        return *this;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T>& BasicPosition<T>::operator/=(T scalar) noexcept
    {
        this->underlying() /= scalar;
        return *this;
    }

    // ---------------------------------------------------------------- 自由运算符
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator+(const BasicPosition<T>& position, const Vector<T, 3>& displacement) noexcept
    {
        return BasicPosition<T>{ position.underlying() + displacement };
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator+(const Vector<T, 3>& displacement, const BasicPosition<T>& position) noexcept
    {
        return position + displacement;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator-(const BasicPosition<T>& position, const Vector<T, 3>& displacement) noexcept
    {
        return BasicPosition<T>{ position.underlying() - displacement };
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 3> operator-(const BasicPosition<T>& left, const BasicPosition<T>& right) noexcept
    {
        return left.underlying() - right.underlying();
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator*(const BasicPosition<T>& position, std::type_identity_t<T> scalar) noexcept
    {
        return BasicPosition<T>{ position.underlying() * scalar };
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator*(std::type_identity_t<T> scalar, const BasicPosition<T>& position) noexcept
    {
        return position * scalar;
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator/(const BasicPosition<T>& position, std::type_identity_t<T> scalar) noexcept
    {
        return BasicPosition<T>{ position.underlying() / scalar };
    }

    // ---------------------------------------------------------------- 位置工具
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T distance_squared(const BasicPosition<T>& left, const BasicPosition<T>& right) noexcept
    {
        return (left - right).length_squared();
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T distance(const BasicPosition<T>& left, const BasicPosition<T>& right) noexcept
    {
        return (left - right).length();
    }

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> lerp(const BasicPosition<T>& from, const BasicPosition<T>& to, std::type_identity_t<T> t) noexcept
    {
        return BasicPosition<T>{ from.underlying() + (to.underlying() - from.underlying()) * t };
    }
} // namespace ID::Math::Geometry3D
