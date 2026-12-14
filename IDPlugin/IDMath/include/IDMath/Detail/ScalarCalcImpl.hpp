#pragma once

/**
 *  标量数学的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  这里是薄转发：真正的 `sqrt` / `is_close` / `abs_value` 在 `IDMath/Detail/ScalarMath.hpp`，
 *  本文件只是把内部名字暴露成 `ID::Math` 下的公开函数。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/ScalarCalc.hpp` 在**末尾**包含。
 */

#include "IDMath/Calculation/ScalarCalc.hpp"
#include "IDMath/Detail/ScalarMath.hpp"

namespace ID::Math
{
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_close(T a, T b, T eps) noexcept
    {
        return Detail::is_close(a, b, eps);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T sqrt(T x) noexcept
    {
        return Detail::sqrt(x);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T abs(T value) noexcept
    {
        return Detail::abs_value(value);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T max(T a, T b) noexcept
    {
        return a > b ? a : b;
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T min(T a, T b) noexcept
    {
        return a < b ? a : b;
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T clamp(T value, T low, T high) noexcept
    {
        return value < low ? low : (value > high ? high : value);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T saturate(T value) noexcept
    {
        return clamp(value, T{ 0 }, T{ 1 });
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T lerp(T from, T to, T t) noexcept
    {
        return from + (to - from) * t;
    }
} // namespace ID::Math
