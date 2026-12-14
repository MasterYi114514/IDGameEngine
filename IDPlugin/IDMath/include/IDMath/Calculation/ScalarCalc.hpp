#pragma once

/**
 *  标量数学。
 *
 *  `sqrt` 的行为约定：
 *  - 运行期等价于 `std::sqrt`（一条 `sqrtss` / `sqrtsd`），不是软件近似；
 *  - 编译期走 Newton 迭代，因此 `constexpr` 上下文里也能求值；
 *  - 负数返回 NaN、+0 返回 +0、+inf 返回 +inf，NaN 传播为 NaN。
 *  这也让 `Vector::length()` / `distance()` 之类的接口可以出现在常量表达式里。
 *
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/ScalarCalcImpl.hpp`。
 *  `constexpr` 函数必须让定义在调用点可见，所以“藏”指的是移出公开头，而不是放进
 *  `src/`——那样一来这些函数就只能在运行期调用了。
 */

#include "Core/Core.hpp"
#include "IDMathCore.hpp"

#include <concepts>
#include <limits>

namespace ID::Math
{
    // 相对误差比较：|a-b| <= eps * max(1, |a|, |b|)
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_close(T a, T b, T eps = std::numeric_limits<T>::epsilon() * T{ 4 }) noexcept;

    // 常量求值可用的平方根；运行期即硬件指令
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T sqrt(T x) noexcept;

    // 绝对值 / 最大值 / 最小值 / 夹取，避免拉进 <cstdlib> 的整型重载集合
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T abs(T value) noexcept;

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T max(T a, T b) noexcept;

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T min(T a, T b) noexcept;

    template <std::floating_point T>
    ID_FORCEINLINE constexpr T clamp(T value, T low, T high) noexcept;

    // 夹取到 [0, 1]，用于颜色与插值权重
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T saturate(T value) noexcept;

    // 线性插值；t 超出 [0, 1] 时外插
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T lerp(T from, T to, T t) noexcept;
} // namespace ID::Math

// 定义放在 Detail/ScalarCalcImpl.hpp 中，在此包含以保证 ScalarCalc.hpp 自包含。
// 该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/ScalarCalcImpl.hpp"
