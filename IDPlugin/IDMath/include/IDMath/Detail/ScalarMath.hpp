#pragma once

/**
 *  IDMath 的内部标量数学（不属于公开契约）。
 *
 *  存在的唯一理由是 `constexpr`：C++20 的 `std::sqrt` 不是 constexpr，而引擎里的
 *  `length()` / `distance()` 又确实有编译期求值的需求（静态表、编译期几何常量）。
 *
 *  约定：
 *  - 运行期一律走 `std::sqrt`，它编译成一条 `sqrtss` / `sqrtsd`（约 13~15 cycle，
 *    且吞吐远高于任何软件实现）；编译期才走 Newton 迭代；
 *  - Newton 的初值不依赖魔数，直接用 IEEE754 指数位折半构造 2^(floor(e/2))，
 *    对 float / double 通用，误差上界是 √2；
 *  - 迭代次数取 `尾数位数/2 + 2`，float 5 次、double 6 次即可收敛到硬件精度，
 *    多留一次余量吸收舍入。
 */

#include "Core/Core.hpp"

#include <bit>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace ID::Math::Detail
{
    // constexpr 可用的平方根；运行期退化为硬件指令
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T sqrt(T x) noexcept
    {
        if (!std::is_constant_evaluated())
        {
            return std::sqrt(x); // 运行期：一条 sqrtss / sqrtsd
        }

        // 编译期路径：先处理非正数与无穷，避免迭代把 NaN 传下去
        if (!(x > T{0}))
        {
            return x == T{0} ? T{0} : std::numeric_limits<T>::quiet_NaN();
        }
        if (x > std::numeric_limits<T>::max())
        {
            return x; // +inf
        }

        // 初值：y = 2^(floor(e/2))，其中 e 是 x 的二进制指数
        T y;
        if constexpr (sizeof(T) == sizeof(std::uint32_t))
        {
            const std::uint32_t bits = std::bit_cast<std::uint32_t>(x);
            const std::int32_t exponent = std::int32_t((bits >> 23) & 0xFFu) - 127;
            const std::uint32_t guess = std::uint32_t((exponent / 2) + 127) << 23;
            y = std::bit_cast<T>(guess);
        }
        else
        {
            const std::uint64_t bits = std::bit_cast<std::uint64_t>(x);
            const std::int32_t exponent = std::int32_t((bits >> 52) & 0x7FFu) - 1023;
            const std::uint64_t guess = std::uint64_t((exponent / 2) + 1023) << 52;
            y = std::bit_cast<T>(guess);
        }

        // Newton 迭代：y <- (y + x / y) / 2，误差平方级收敛
        constexpr int kIterations = (sizeof(T) == sizeof(float)) ? 5 : 6;
        for (int i = 0; i < kIterations; ++i)
        {
            y = (y + x / y) * T{0.5};
        }
        return y;
    }

    // 相对误差比较：以两者绝对值较大者为尺度，且在 1 以下不放大容差
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_close(T a, T b, T eps = std::numeric_limits<T>::epsilon() * T{4}) noexcept
    {
        if (a == b)
        {
            return true;
        }
        const T diff = (a > b) ? (a - b) : (b - a);
        T scale = (a > b) ? a : b;
        if (scale < T{0}) scale = -scale;
        if (scale < T{1}) scale = T{1};
        return diff <= eps * scale;
    }

    // 绝对值（不用 std::abs，避免 <cstdlib> 的重载集合把整型也卷进来）
    template <typename T>
    ID_FORCEINLINE constexpr T abs_value(T value) noexcept
    {
        return value < T{0} ? -value : value;
    }

    template <typename T>
    ID_FORCEINLINE constexpr T max_value(T a, T b) noexcept
    {
        return a > b ? a : b;
    }
} // namespace ID::Math::Detail
