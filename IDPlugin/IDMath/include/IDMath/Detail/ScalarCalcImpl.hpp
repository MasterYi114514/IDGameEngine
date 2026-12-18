#pragma once

/**
 *  标量数学的实现（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  这里是薄转发：真正的 `sqrt` / `is_close` / 分类判定 / 取整在 `IDMath/Detail/ScalarMath.hpp`，
 *  本文件只是把内部名字暴露成 `ID::Math` 下的公开函数。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/ScalarCalc.hpp` 在**末尾**包含。
 */

#include "IDMath/Calculation/ScalarCalc.hpp"
#include "IDMath/Detail/ScalarMath.hpp"

namespace ID::Math
{
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T degrees_to_radians(T degrees) noexcept
    {
        return degrees * kDegreesToRadians<T>;
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T radians_to_degrees(T radians) noexcept
    {
        return radians * kRadiansToDegrees<T>;
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T wrap_angle(T radians) noexcept
    {
        if (!Detail::is_finite_value(radians))
        {
            return std::numeric_limits<T>::quiet_NaN();
        }

        // q = floor(x / 2π + 1/2)：x - 2πq 落在 [-π, π)
        T wrapped = radians - kTwoPi<T> * Detail::floor_value(radians / kTwoPi<T> + T{ 0.5 });

        // 极大有限输入下 2πq 可能溢出或残差远超 ±π（浮点格式在该量级已无小数位）：
        // 这类结果不可信，返回 NaN 而不是越界值
        if (!Detail::is_finite_value(wrapped))
        {
            return std::numeric_limits<T>::quiet_NaN();
        }

        // 浮点舍入可能让结果越过 ±π 一个 ulp，这里再夹一次，保证区间右端开放
        if (wrapped >= kPi<T>)
        {
            wrapped -= kTwoPi<T>;
        }
        else if (Detail::less(wrapped, -kPi<T>))
        {
            wrapped += kTwoPi<T>;
        }

        // 单次 ±2π 修正后仍越界（含修正后溢出为 inf）说明折回不可靠：返回 NaN，
        // 保证返回值要么落在 [-π, π) 要么是 NaN
        if (!Detail::is_finite_value(wrapped) || !Detail::less(wrapped, kPi<T>) || Detail::less(wrapped, -kPi<T>))
        {
            return std::numeric_limits<T>::quiet_NaN();
        }
        return wrapped;
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_close(T a, T b, T eps) noexcept
    {
        return Detail::is_close(a, b, eps);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_close(T a, T b, T abs_epsilon, T rel_epsilon) noexcept
    {
        if (a == b)
        {
            return true;
        }
        if (!Detail::is_finite_value(a) || !Detail::is_finite_value(b))
        {
            return false; // NaN 与只有一侧非有限的输入都不成立；`a == b` 的相同非有限值已在上方返回
        }

        const T diff = Detail::abs_value(a - b);
        const T scale = Detail::max_value(Detail::abs_value(a), Detail::abs_value(b));
        return Detail::less_equal(diff, abs_epsilon + rel_epsilon * scale);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_close_zero(T value, T epsilon) noexcept
    {
        return Detail::less_equal(Detail::abs_value(value), epsilon);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_nan(T value) noexcept
    {
        return Detail::is_nan_value(value);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_finite(T value) noexcept
    {
        return Detail::is_finite_value(value);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T sign(T value) noexcept
    {
        if (Detail::is_nan_value(value))
        {
            return T{ 0 };
        }
        if (value > T{ 0 })
        {
            return T{ 1 };
        }
        if (Detail::less(value, T{ 0 }))
        {
            return T{ -1 };
        }
        return T{ 0 };
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T inverse_lerp(T a, T b, T value) noexcept
    {
        if (a == b)
        {
            return T{ 0 };
        }
        return (value - a) / (b - a);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T smoothstep(T edge0, T edge1, T x) noexcept
    {
        const T t = clamp(inverse_lerp(edge0, edge1, x), T{ 0 }, T{ 1 });
        return t * t * (T{ 3 } - T{ 2 } * t);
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
