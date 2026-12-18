#pragma once

/**
 *  与 `Vector` 配套的自由函数。
 *
 *  为什么成员函数之外还要有这些：成员函数只能从左侧对象出发，而几何代码里
 *  `dot(a, b)`、`clamp(v, lo, hi)` 这类写法更自然，也更容易在泛型代码里
 *  统一处理。两者都保留，语义完全一致。
 *
 *  两族入口的分工：
 *  - 与成员语义完全一致的自由函数（`dot` / `cross` / `length` / `normalize` / `min` / `max` /
 *    `clamp` / `abs` / `saturate` / `reflect` / `refract`）与零安全自由入口
 *    （`normalized_or_zero` / `try_normalized`）；
 *  - 只有自由函数形式的向量工具：2D / 3D 角度与投影（`angle_between` / `signed_angle_2d` /
 *    `perpendicular_2d` / `project_onto` / `reject_from`）、正交基（`orthonormal_basis`）、
 *    逐分量近似与有限性（`approx_equal` / `is_finite`）。
 *
 *  角度约定沿用 `skills/id-math/SKILL.md`：弧度；2D 逆时针为正角，
 *  `ccw(v) = (-y, x)`（即 `perpendicular_2d`），与 2D 图元 `normal = ccw(direction)` 一致。
 *
 *  实现放在哪里：本头只留声明与数据载体，定义在 `IDMath/Detail/VectorCalcImpl.hpp`。
 */

#include "IDMathCore.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Calculation/ScalarCalc.hpp"

#include <cstddef>
#include <type_traits>

namespace ID::Math
{
    /**
     *  @brief 3D 正交基：两个与法向正交的单位切向量
     *
     *  纯数据载体（无成员函数、可平凡复制）；`orthonormal_basis` 是唯一的生产者。
     *  右手关系：`tangent × bitangent == normal`（`bitangent = normal × tangent`）。
     */
    template <typename T>
    requires IsDecimal<T>
    struct OrthonormalBasis
    {
        Vector<T, 3> tangent   = {};    // 与单位法向正交的单位切向量
        Vector<T, 3> bitangent = {};    // normal × tangent，与 tangent、normal 构成右手基
    };

    static_assert(std::is_trivially_copyable_v<OrthonormalBasis<float>> && std::is_trivially_copyable_v<OrthonormalBasis<double>>,
                  "OrthonormalBasis 必须可平凡复制，否则不能整块搬运");
    static_assert(std::is_standard_layout_v<OrthonormalBasis<float>> && std::is_standard_layout_v<OrthonormalBasis<double>>,
                  "OrthonormalBasis 必须标准布局");
    static_assert(sizeof(OrthonormalBasis<float>) == 2 * sizeof(Vector<float, 3>)
               && sizeof(OrthonormalBasis<double>) == 2 * sizeof(Vector<double, 3>),
                  "OrthonormalBasis 必须恰好是两个切向量、无填充");

    // ---------------------------------------------------------------- 与成员一致的入口
    template <typename T, std::size_t N> requires IsArithmetic<T>
    ID_FORCEINLINE constexpr T dot(const Vector<T, N>& a, const Vector<T, N>& b) noexcept;

    template <typename T> requires IsArithmetic<T>
    ID_FORCEINLINE constexpr Vector<T, 3> cross(const Vector<T, 3>& a, const Vector<T, 3>& b) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T length(const Vector<T, N>& v) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T length_squared(const Vector<T, N>& v) noexcept;

    // 单位化副本；零向量返回 NaN（调用方保证非零），需要判定请用 try_normalize。
    // 实现同 `Vector::normalized()`：乘长度倒数，常规量级与逐分量除法差 ≤1 ulp；
    // 极小 / 次正规长度下倒数可能溢出为 inf
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> normalize(const Vector<T, N>& v) noexcept;

    /**
     *  @brief 零安全的单位化（自由函数形式，与 `Vector::normalized_or_zero` 同语义）
     *  @return 单位向量；长度平方不大于 `Vector::kZeroToleranceSquared` 或非有限
     *          （极大分量使长度平方溢出为 inf）时返回零向量
     */
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> normalized_or_zero(const Vector<T, N>& v) noexcept;

    /**
     *  @brief 零安全的单位化（自由函数形式，与 `Vector::try_normalized` 同语义）
     *  @param v 待单位化的向量
     *  @param out 成功时写入单位向量；**失败时不修改**（调用方复用已有对象，热路径避免可选类型构造）
     *  @return 长度平方大于 `Vector::kZeroToleranceSquared` 且有限时返回 `true`；
     *          零向量、次正规下溢、长度平方非有限（极大分量溢出为 inf）与 NaN 返回 `false`
     *  @note 量级前提：最大分量需使 `length_squared()` 不溢出（不超过 `sqrt(max(T))` 量级），
     *        超出时按失败返回而不是写出零向量
     */
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool try_normalized(const Vector<T, N>& v, Vector<T, N>& out) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T distance(const Vector<T, N>& a, const Vector<T, N>& b) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T distance_squared(const Vector<T, N>& a, const Vector<T, N>& b) noexcept;

    // 逐分量线性插值
    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> lerp(const Vector<T, N>& from, const Vector<T, N>& to, T t) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> min(const Vector<T, N>& a, const Vector<T, N>& b) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> max(const Vector<T, N>& a, const Vector<T, N>& b) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> clamp(const Vector<T, N>& v, const Vector<T, N>& low, const Vector<T, N>& high) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> saturate(const Vector<T, N>& v) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> abs(const Vector<T, N>& v) noexcept;

    /**
     *  @brief 反射：`r = v - 2 * dot(v, n) * n`
     *  @param v 入射向量
     *  @param n 反射面法向；**前提：`n` 为单位向量**（不做归一化、不校验长度）
     *  @return 反射向量；`n` 非单位时结果按同一公式缩放，不再保持 `|r| == |v|`
     */
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> reflect(const Vector<T, N>& v, const Vector<T, N>& n) noexcept;

    /**
     *  @brief 折射：`v * eta + n * (eta * cos_i - cos_t)`，`cos_i = -dot(v, n)`
     *  @param v 入射向量（单位向量）
     *  @param n 界面法向；**前提：`n` 为单位向量**、`v` 指向入射侧（`dot(v, n) <= 0`）
     *  @param eta 折射率比 `n1 / n2`
     *  @return 折射向量；**全反射**（`eta² (1 - cos_i²) >= 1`）时返回零向量
     *  @note 不校验前提：`n` 非单位或 `v` 非单位时结果按同一公式给出，不保证单位长度
     */
    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> refract(const Vector<T, N>& v, const Vector<T, N>& n, T eta) noexcept;

    // ---------------------------------------------------------------- 角度与 2D 辅助
    /**
     *  @brief 两向量的夹角（2D / 3D）
     *  @param a 第一个向量
     *  @param b 第二个向量
     *  @return `[0, π]` 弧度；任一为零向量或含非有限分量时返回 `quiet_NaN()`
     *  @note 内部把余弦夹到 `[-1, 1]` 再取 `acos`，因此单位向量的舍入不会把结果变成 NaN；
     *        依赖 `acos`，C++20 下不在常量表达式内
     */
    template <typename T, std::size_t N> requires (IsDecimal<T> && (N == 2 || N == 3))
    T angle_between(const Vector<T, N>& a, const Vector<T, N>& b) noexcept;

    /**
     *  @brief 2D 带符号夹角：`atan2(cross(from, to), dot(from, to))`
     *  @param from 起始方向
     *  @param to 目标方向
     *  @return `(-π, π]` 弧度，**逆时针为正**（从 `from` 转到 `to`）；任一为零向量或含非有限分量时返回 NaN
     *  @note 依赖 `atan2`，C++20 下不在常量表达式内；不要求输入单位化
     */
    template <typename T> requires IsDecimal<T>
    T signed_angle_2d(const Vector<T, 2>& from, const Vector<T, 2>& to) noexcept;

    /**
     *  @brief 2D 逆时针 90° 旋转：`(-y, x)`
     *  @return 与 `v` 等长、逆时针转 90° 的向量；含非有限分量时两个分量都是 NaN
     *  @note 与 2D 图元的法向约定一致（`normal = ccw(direction)`、`direction = cw(normal)`）
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 2> perpendicular_2d(const Vector<T, 2>& v) noexcept;

    /**
     *  @brief 把 `v` 投影到 `onto` 上：`onto * (dot(v, onto) / dot(onto, onto))`
     *  @param v 被投影的向量
     *  @param onto 投影方向（不要求单位化）
     *  @return 投影向量；`v` 或 `onto` 含非有限分量时全部分量为 NaN；
     *          `onto` 长度平方为零时按浮点语义得到 NaN 分量（不发生除零陷阱）
     */
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> project_onto(const Vector<T, N>& v, const Vector<T, N>& onto) noexcept;

    /**
     *  @brief `v` 中与 `onto` 正交的分量：`v - project_onto(v, onto)`
     *  @note `v` 或 `onto` 含非有限分量时全部分量为 NaN；
     *        `onto` 长度平方为零时按浮点语义得到 NaN 分量（与 `project_onto` 一致）
     */
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> reject_from(const Vector<T, N>& v, const Vector<T, N>& onto) noexcept;

    /**
     *  @brief 由法向构造正交基（3D）
     *  @param normal 法向；不要求单位化，内部先单位化
     *  @return 两个正交单位切向量：`tangent × bitangent == normal`（右手关系）
     *  @note 零法向、长度平方不大于零阈值（`Vector::kZeroToleranceSquared`）或含非有限分量时，
     *        两个切向量的全部分量都是 `quiet_NaN()`
     *  @note 量级前提：法向的最大分量需使 `length_squared()` 不溢出（不超过 `sqrt(max(T))` 量级）；
     *        超出时 `try_normalized` 失败，同样返回全部分量为 `quiet_NaN()` 的切向量
     */
    template <typename T> requires IsDecimal<T>
    constexpr OrthonormalBasis<T> orthonormal_basis(const Vector<T, 3>& normal) noexcept;

    // ---------------------------------------------------------------- 逐分量近似与有限性
    /**
     *  @brief 逐分量近似相等：`|a[i] - b[i]| <= tolerance`
     *  @return 全部分量满足不等式返回 `true`；任一分量为 NaN 时返回 `false`
     */
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool approx_equal(const Vector<T, N>& a, const Vector<T, N>& b, T tolerance) noexcept;

    /**
     *  @brief 全部分量有限的判定（可在常量表达式里求值）
     *  @return 每个分量都不是 NaN 也不是 ±inf 时返回 `true`
     */
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool is_finite(const Vector<T, N>& v) noexcept;
} // namespace ID::Math

// 定义放在 Detail/VectorCalcImpl.hpp 中，在此包含以保证 VectorCalc.hpp 自包含。
// 该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/VectorCalcImpl.hpp"
