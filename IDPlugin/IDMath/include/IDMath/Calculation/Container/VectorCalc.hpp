#pragma once

/**
 *  与 `Vector` 配套的自由函数。
 *
 *  为什么成员函数之外还要有这些：成员函数只能从左侧对象出发，而几何代码里
 *  `dot(a, b)`、`clamp(v, lo, hi)` 这类写法更自然，也更容易在泛型代码里
 *  统一处理。两者都保留，语义完全一致。
 *
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/VectorCalcImpl.hpp`。
 */

#include "IDMathCore.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Calculation/ScalarCalc.hpp"

#include <cstddef>

namespace ID::Math
{
    template <typename T, std::size_t N> requires IsArithmetic<T>
    ID_FORCEINLINE constexpr T dot(const Vector<T, N>& a, const Vector<T, N>& b) noexcept;

    template <typename T> requires IsArithmetic<T>
    ID_FORCEINLINE constexpr Vector<T, 3> cross(const Vector<T, 3>& a, const Vector<T, 3>& b) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T length(const Vector<T, N>& v) noexcept;

    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T length_squared(const Vector<T, N>& v) noexcept;

    // 单位化副本；零向量返回 NaN（调用方保证非零），需要判定请用 try_normalize
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> normalize(const Vector<T, N>& v) noexcept;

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

    // 反射：n 必须是单位向量；r = v - 2*dot(v, n)*n
    template <typename T, std::size_t N> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, N> reflect(const Vector<T, N>& v, const Vector<T, N>& n) noexcept;

    // 折射：n 为单位向量、eta = n1 / n2；全反射时返回零向量
    template <typename T, std::size_t N> requires IsDecimal<T>
    constexpr Vector<T, N> refract(const Vector<T, N>& v, const Vector<T, N>& n, T eta) noexcept;
} // namespace ID::Math

// 定义放在 Detail/VectorCalcImpl.hpp 中，在此包含以保证 VectorCalc.hpp 自包含。
// 该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/VectorCalcImpl.hpp"
