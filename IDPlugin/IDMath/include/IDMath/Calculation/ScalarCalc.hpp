#pragma once

/**
 *  标量数学：常量族、角度换算、近似比较、分类与插值辅助。
 *
 *  角度单位统一为弧度（`skills/id-math/SKILL.md` 的约定）；只有名字里带 `degrees` 的入口
 *  以度数为输入或输出。
 *
 *  常量族是变量模板：`kPi[T]` 对 `float` 与 `double` 各自取该类型就近舍入的最精确可表示值，
 *  不存在“按 `double` 常量再降到 `float` 计算”的二次舍入。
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
    // ---------------------------------------------------------------- 常量族
    // π 及其派生常量：float 与 double 各自取最精确可表示值
    template <std::floating_point T>
    inline constexpr T kPi = static_cast<T>(3.141592653589793238462643383279502884L);

    template <std::floating_point T>
    inline constexpr T kTwoPi = static_cast<T>(6.283185307179586476925286766559005768L);

    template <std::floating_point T>
    inline constexpr T kHalfPi = static_cast<T>(1.570796326794896619231321691639751442L);

    template <std::floating_point T>
    inline constexpr T kQuarterPi = static_cast<T>(0.785398163397448309615660845819875721L);

    template <std::floating_point T>
    inline constexpr T kInvPi = static_cast<T>(0.318309886183790671537767526745028724L);

    // 角度单位换算系数：radians = degrees * kDegreesToRadians，degrees = radians * kRadiansToDegrees
    template <std::floating_point T>
    inline constexpr T kDegreesToRadians = static_cast<T>(0.017453292519943295769236907684886127L);

    template <std::floating_point T>
    inline constexpr T kRadiansToDegrees = static_cast<T>(57.295779513082320876798154814105170332L);

    // ---------------------------------------------------------------- 角度换算
    /**
     *  @brief 度 → 弧度
     *  @param degrees 角度值（度）
     *  @return `degrees * kDegreesToRadians[T]`
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T degrees_to_radians(T degrees) noexcept;

    /**
     *  @brief 弧度 → 度
     *  @param radians 角度值（弧度）
     *  @return `radians * kRadiansToDegrees[T]`
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T radians_to_degrees(T radians) noexcept;

    /**
     *  @brief 把弧度折回 `[-π, π)`
     *  @param radians 任意弧度值
     *  @return 折回后的弧度，保证落在 `[-π, π)`；NaN、±inf 输入，以及极大有限输入
     *          （折回残差非有限或单次 ±2π 修正后仍越界）返回 `quiet_NaN()`
     *  @note 用浮点取整（`floor(x / 2π + 1/2)`）折回，不做整数取模，因此不会因大角度溢出；
     *        折回本身无法恢复输入里已经丢失的低位精度：当 |radians| 达到浮点格式已无小数位的
     *        量级时折回不可靠，按失败返回 NaN。`π` 折回后落在 `-π`（区间右端开放）。
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T wrap_angle(T radians) noexcept;

    // ---------------------------------------------------------------- 近似比较
    /**
     *  @brief 相对误差比较：`|a-b| <= eps * max(1, |a|, |b|)`
     *  @param a 第一个值
     *  @param b 第二个值
     *  @param eps 相对容差，默认 `4 * epsilon(T)`
     *  @return 满足不等式或 `a == b` 时返回 `true`；NaN 输入返回 `false`
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_close(T a, T b, T eps = std::numeric_limits<T>::epsilon() * T{ 4 }) noexcept;

    /**
     *  @brief 绝对 + 相对容差比较：`|a-b| <= abs_epsilon + rel_epsilon * max(|a|, |b|)`
     *  @param a 第一个值
     *  @param b 第二个值
     *  @param abs_epsilon 绝对容差（用于接近 0 的取值）
     *  @param rel_epsilon 相对容差（按两个输入里较大的绝对值缩放）
     *  @return 满足不等式或 `a == b` 时返回 `true`；NaN 输入、以及只有一侧非有限的输入返回 `false`
     *  @note 与三参数 `is_close(a, b, eps)` 的区别是相对项不含 `max(1, …)` 下限：
     *        这里的口径是“绝对容差 + 相对容差”，接近 0 时不会把容差放大到 `eps`。
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_close(T a, T b, T abs_epsilon, T rel_epsilon) noexcept;

    /**
     *  @brief 与 0 的近似比较：`|value| <= epsilon`
     *  @param value 待比较值
     *  @param epsilon 绝对容差
     *  @return 满足不等式时返回 `true`；NaN 输入返回 `false`
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_close_zero(T value, T epsilon) noexcept;

    // ---------------------------------------------------------------- 分类
    /**
     *  @brief NaN 判定（可在常量表达式里求值）
     *  @param value 待判定值
     *  @return NaN 返回 `true`，其余（含 ±inf）返回 `false`
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_nan(T value) noexcept;

    /**
     *  @brief 有限性判定（可在常量表达式里求值）
     *  @param value 待判定值
     *  @return NaN 与 ±inf 返回 `false`，其余返回 `true`
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr bool is_finite(T value) noexcept;

    /**
     *  @brief 符号函数
     *  @param value 待判定值
     *  @return 正数（含 +inf）返回 `+1`，负数（含 -inf）返回 `-1`，±0 与 NaN 返回 `0`
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T sign(T value) noexcept;

    // ---------------------------------------------------------------- 插值辅助
    /**
     *  @brief 线性重映射的逆：`(value - a) / (b - a)`
     *  @param a 区间起点（对应 0）
     *  @param b 区间终点（对应 1）
     *  @param value 待映射的值
     *  @return 映射结果；`a == b`（区间退化为一点、分母为 0）时约定返回 `0`
     *  @note 结果不夹取到 `[0, 1]`：超出区间时按同一公式外插
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T inverse_lerp(T a, T b, T value) noexcept;

    /**
     *  @brief 平滑阶跃：`t = clamp((x - edge0) / (edge1 - edge0), 0, 1)`，返回 `t²(3 - 2t)`
     *  @param edge0 0 侧边界（常规前提 `edge0 < edge1`）
     *  @param edge1 1 侧边界
     *  @param x 待映射的值
     *  @return `x <= edge0` 返回 0、`x >= edge1` 返回 1；两端导数为 0
     *  @note `edge0 == edge1` 时区间退化，按 `inverse_lerp` 的同一约定取 `t = 0`，因此恒返回 0；
     *        `edge0 > edge1` 时 `t` 仍夹在 `[0, 1]`，映射方向随之反向（边界两端仍取 0 / 1）。
     */
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T smoothstep(T edge0, T edge1, T x) noexcept;

    // ---------------------------------------------------------------- 基础运算
    /**
     *  @brief 常量求值可用的平方根；运行期即硬件指令
     *  @param x 被开方数
     *  @return `sqrt(x)`；负数返回 NaN、+0 返回 +0、+inf 返回 +inf
     */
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

    // 夹取到 [0, 1]
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T saturate(T value) noexcept;

    // 线性插值；t 超出 [0, 1] 时外插
    template <std::floating_point T>
    ID_FORCEINLINE constexpr T lerp(T from, T to, T t) noexcept;
} // namespace ID::Math

// 定义放在 Detail/ScalarCalcImpl.hpp 中，在此包含以保证 ScalarCalc.hpp 自包含。
// 该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/ScalarCalcImpl.hpp"
