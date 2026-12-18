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
 *  - Newton 的初值不依赖魔数，也不使用 `std::bit_cast`（MSVC 的常量求值器在
 *    `bit_cast` 的操作数来自结构体引用时会把结果判成非良构），改为用浮点缩放把
 *    x 归一到 [1, 4) 并同步累计 2 的幂次，初值落在 √x 的 [0.5, 1] 倍内，
 *    float / double 通用；
 *  - 迭代次数取 `尾数位数/2 + 2`，float 5 次、double 6 次即可收敛到硬件精度，
 *    多留一次余量吸收舍入；
 *  - `less` / `less_equal` / `is_nan_value` / `is_finite_value` / `floor_value` 同样
 *    因为 C++20 的对应标准函数不是 `constexpr` 而放在这里，语义与运行期标准函数一致。
 */

#include "Core/Core.hpp"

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

        // 初值：把 x 归一到 [1, 4)，同时累计 2 的幂次，使 y ∈ (0.5·√x, √x]
        T scaled = x;
        T y = T{1};
        while (scaled >= T{4})
        {
            scaled *= T{0.25};
            y *= T{2};
        }
        while (scaled < T{1})
        {
            scaled *= T{4};
            y *= T{0.5};
        }

        // Newton 迭代：y <- (y + x / y) / 2，误差平方级收敛
        constexpr int kIterations = (sizeof(T) == sizeof(float)) ? 5 : 6;
        for (int i = 0; i < kIterations; ++i)
        {
            y = (y + x / y) * T{0.5};
        }
        return y;
    }

    // NaN 安全的 `<`：MSVC 19.52 的 C++20 常量求值器把含 NaN 的 `<` / `<=` 判成 `true`
    // （运行期指令是正确的 IEEE 754 结果），因此常量求值路径只用行为正确的 `>=`、`>`、`==`、`!=`
    // 组合，运行期路径直接走一条 IEEE 比较（NaN 比较为 false、±Inf 按值比较，与常量路径结果相同），
    // 保证常量求值与运行期结果一致、不依赖编译器缺陷。
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool less(T a, T b) noexcept
    {
        if (!std::is_constant_evaluated())
        {
            return a < b;
        }
        return !(a >= b) && (a == a) && (b == b);
    }

    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool less_equal(T a, T b) noexcept
    {
        if (!std::is_constant_evaluated())
        {
            return a <= b;
        }
        return !(a > b) && (a == a) && (b == b);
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
        return less_equal(diff, eps * scale);
    }

    // 绝对值（不用 std::abs，避免 <cstdlib> 的重载集合把整型也卷进来）
    template <typename T>
    ID_FORCEINLINE constexpr T abs_value(T value) noexcept
    {
        return value < T{0} ? -value : value;
    }

    // 门限比较专用的绝对值：运行期走 `std::fabs`（一条位清指令），常量求值走三目。
    // 与 `abs_value` 只在 -0 与负 NaN 的符号位上有别，而这两处只用于 `!(|value| > tolerance)` 这类比较，
    // 比较结果不可观察；不得把它用于返回给调用方的数值或作为运算结果分量（那里必须用 `abs_value`）。
    template <typename T>
    ID_FORCEINLINE constexpr T abs_compare(T value) noexcept
    {
        if constexpr (std::is_floating_point_v<T>)
        {
            if (!std::is_constant_evaluated())
            {
                return std::fabs(value);
            }
        }
        return value < T{0} ? -value : value;
    }

    template <typename T>
    ID_FORCEINLINE constexpr T max_value(T a, T b) noexcept
    {
        return a > b ? a : b;
    }

    // NaN 判定（C++20 的 std::isnan 不是 constexpr）；只用 `==`，不依赖编译器对 NaN 的 `<` / `<=` 行为
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_nan_value(T value) noexcept
    {
        return !(value == value);
    }

    // 有限性判定：运行期是一条 `|value| <= max`（NaN 与 ±inf 的比较为 false，±0 与次正规为 true）；
    // 常量求值路径用 `(value - value) == 0`：有限值的差为 0（±0 与次正规同样成立），NaN 与 ±inf
    // 的差是 NaN、比较为 false；两条路径对每个浮点取值结果相同
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_finite_value(T value) noexcept
    {
        if (!std::is_constant_evaluated())
        {
            return std::fabs(value) <= std::numeric_limits<T>::max();
        }
        return (value - value) == T{0};
    }

    // constexpr 向下取整（C++20 的 std::floor 不是 constexpr）。
    // |x| 达到 1/epsilon（float 2^23、double 2^52）时浮点格式已没有小数位，直接返回，
    // 因此转 int64 的那一步不会溢出。
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T floor_value(T value) noexcept
    {
        if (!is_finite_value(value))
        {
            return value;
        }
        const T integral_limit = T{1} / std::numeric_limits<T>::epsilon();
        if (!(abs_value(value) < integral_limit))
        {
            return value;
        }
        const T truncated = static_cast<T>(static_cast<std::int64_t>(value));
        return truncated > value ? (truncated - T{1}) : truncated;
    }
} // namespace ID::Math::Detail
