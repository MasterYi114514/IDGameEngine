#pragma once

/**
 *  `Geometry2D::Position` 的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  这里放复合赋值、自由运算符与位置工具函数：它们都是单表达式转发，但数量多、成对出现，
 *  留在公开头里会让“位置是点不是位移”的约定淹没在运算符样板中。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Geometry/2D/Position.hpp` 在**末尾**包含。
 *
 *  定义都是 `constexpr`（隐式 inline），因此多个翻译单元同时包含不会重复定义。
 */

#include "IDMath/Geometry/2D/Position.hpp"

namespace ID::Math::Geometry2D
{
    // ---------------------------------------------------------------- 复合赋值
    ID_FORCEINLINE constexpr Position& Position::operator+=(const VectorType& displacement) noexcept
    {
        underlying() += displacement;
        return *this;
    }

    ID_FORCEINLINE constexpr Position& Position::operator-=(const VectorType& displacement) noexcept
    {
        underlying() -= displacement;
        return *this;
    }

    ID_FORCEINLINE constexpr Position& Position::operator*=(float scalar) noexcept
    {
        underlying() *= scalar;
        return *this;
    }

    ID_FORCEINLINE constexpr Position& Position::operator/=(float scalar) noexcept
    {
        underlying() /= scalar;
        return *this;
    }

    // ---------------------------------------------------------------- 自由运算符
    ID_FORCEINLINE constexpr Position operator+(const Position& position, const Vec2& displacement) noexcept
    {
        return Position{ position.underlying() + displacement };
    }

    ID_FORCEINLINE constexpr Position operator+(const Vec2& displacement, const Position& position) noexcept
    {
        return position + displacement;
    }

    ID_FORCEINLINE constexpr Position operator-(const Position& position, const Vec2& displacement) noexcept
    {
        return Position{ position.underlying() - displacement };
    }

    ID_FORCEINLINE constexpr Vec2 operator-(const Position& left, const Position& right) noexcept
    {
        return left.underlying() - right.underlying();
    }

    ID_FORCEINLINE constexpr Position operator*(const Position& position, float scalar) noexcept
    {
        return Position{ position.underlying() * scalar };
    }

    ID_FORCEINLINE constexpr Position operator*(float scalar, const Position& position) noexcept
    {
        return position * scalar;
    }

    ID_FORCEINLINE constexpr Position operator/(const Position& position, float scalar) noexcept
    {
        return Position{ position.underlying() / scalar };
    }

    // ---------------------------------------------------------------- 位置工具
    ID_FORCEINLINE constexpr float distance_squared(const Position& left, const Position& right) noexcept
    {
        return (left - right).length_squared();
    }

    ID_FORCEINLINE constexpr float distance(const Position& left, const Position& right) noexcept
    {
        return (left - right).length();
    }

    ID_FORCEINLINE constexpr Position lerp(const Position& from, const Position& to, float t) noexcept
    {
        return Position{ from.underlying() + (to.underlying() - from.underlying()) * t };
    }
} // namespace ID::Math::Geometry2D
