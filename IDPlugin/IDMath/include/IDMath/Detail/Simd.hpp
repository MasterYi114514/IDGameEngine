#pragma once

/**
 *  IDMath 的内部 SIMD 层（不属于公开契约，只在 `*.hpp` 的实现里使用）。
 *
 *  为什么需要它：`Vector` / `Matrix` 是“存储型”类型——布局必须紧凑、可 memcpy、
 *  可整体上传 GPU，因此 Vec3 是 12 字节、Mat3 是 36 字节，天然不是 SIMD 友好的形状。
 *  热点运算不能在这个布局上直接开向量化，必须先把数据搬进寄存器（这里是 `__m128`），
 *  算完再写回。这就是“存储型 / 计算型分离”的落点：
 *  - 存储型：`Vector` / `Matrix`，布局与 ABI 稳定；
 *  - 计算型：本文件里的 `__m128` 局部量，只在函数体内存活，不进入任何公开签名。
 *
 *  基线：x86-64 上 SSE2 是强制的，所以 float 四通道 SIMD 在 x64 上永远可用；
 *  32 位 x86 需要 `/arch:SSE2`（MSVC 默认）或 `-msse2`。
 *  FMA 在 `__FMA__`（GCC/Clang）或 MSVC 的 `/arch:AVX2` 下启用。
 *  `ID_MATH_NO_SIMD` 可在任意平台关掉本层，回落到标量路径（用于对比与调试）。
 *
 *  所有加载都用 `loadu`：调用点无法保证对齐，而现代 x86 上对齐/非对齐访存的差别
 *  只在跨 cache line 时才显现。
 */

#include "Core/Core.hpp"

#include <cstddef>

// ---------------------------------------------------------------- 平台探测
#if defined(ID_MATH_NO_SIMD)
    #define ID_MATH_SIMD_SSE2 0
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    #define ID_MATH_SIMD_SSE2 1
    #include <emmintrin.h>
#else
    #define ID_MATH_SIMD_SSE2 0
#endif

#if ID_MATH_SIMD_SSE2 && (defined(__FMA__) || (defined(_MSC_VER) && defined(__AVX2__)))
    #define ID_MATH_SIMD_FMA 1
    #include <immintrin.h>
#else
    #define ID_MATH_SIMD_FMA 0
#endif

#if ID_MATH_SIMD_SSE2
namespace ID::Math::Detail
{
    // acc = a * b + acc；有 FMA 时是单条指令
    ID_FORCEINLINE __m128 mul_add(__m128 a, __m128 b, __m128 acc) noexcept
    {
#if ID_MATH_SIMD_FMA
        return _mm_fmadd_ps(a, b, acc);
#else
        return _mm_add_ps(acc, _mm_mul_ps(a, b));
#endif
    }

    // m4x4 * v，行优先矩阵、列向量约定；v 直接以寄存器传入，不经过内存。
    // 注意：行优先存储下 (M·v)[i] = Σ_c M(i,c)*v(c)，累加形式需要的是 M 的**列**，
    // 所以这里先把四行转置成四列，再按列累加——这正是“一次转置换掉 4 次水平加”。
    ID_FORCEINLINE __m128 mat4_mul_vec4_ps(const float* m, __m128 v) noexcept
    {
        __m128 c0 = _mm_loadu_ps(m + 0);
        __m128 c1 = _mm_loadu_ps(m + 4);
        __m128 c2 = _mm_loadu_ps(m + 8);
        __m128 c3 = _mm_loadu_ps(m + 12);
        _MM_TRANSPOSE4_PS(c0, c1, c2, c3); // 转置后 c0..c3 分别是 M 的第 0..3 列

        __m128 acc = _mm_mul_ps(c0, _mm_shuffle_ps(v, v, _MM_SHUFFLE(0, 0, 0, 0)));
        acc = mul_add(c1, _mm_shuffle_ps(v, v, _MM_SHUFFLE(1, 1, 1, 1)), acc);
        acc = mul_add(c2, _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 2, 2, 2)), acc);
        acc = mul_add(c3, _mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 3, 3, 3)), acc);
        return acc;
    }

    ID_FORCEINLINE void mat4_mul_vec4_f32(const float* m, const float* v, float* out) noexcept
    {
        _mm_storeu_ps(out, mat4_mul_vec4_ps(m, _mm_loadu_ps(v)));
    }

    // out = a * b，两个 4x4 行优先矩阵。
    // 手写展开 4 行：每行是“用 a 的第 r 行做系数，线性组合 b 的四行”，
    // 不展开的话编译器不一定会把这一圈拆开（实测展开后 ~15%）。
    ID_FORCEINLINE void mat4_mul_f32(const float* a, const float* b, float* ID_RESTRICT out) noexcept
    {
        const __m128 b0 = _mm_loadu_ps(b + 0);
        const __m128 b1 = _mm_loadu_ps(b + 4);
        const __m128 b2 = _mm_loadu_ps(b + 8);
        const __m128 b3 = _mm_loadu_ps(b + 12);

#define ID_MATH_MAT4_ROW(dst, offset)                                                        \
        {                                                                                     \
            const __m128 row = _mm_loadu_ps(a + (offset));                                     \
            __m128 acc = _mm_mul_ps(_mm_shuffle_ps(row, row, _MM_SHUFFLE(0, 0, 0, 0)), b0);     \
            acc = mul_add(_mm_shuffle_ps(row, row, _MM_SHUFFLE(1, 1, 1, 1)), b1, acc);         \
            acc = mul_add(_mm_shuffle_ps(row, row, _MM_SHUFFLE(2, 2, 2, 2)), b2, acc);         \
            acc = mul_add(_mm_shuffle_ps(row, row, _MM_SHUFFLE(3, 3, 3, 3)), b3, acc);         \
            _mm_storeu_ps((dst), acc);                                                         \
        }

        ID_MATH_MAT4_ROW(out + 0, 0)
        ID_MATH_MAT4_ROW(out + 4, 4)
        ID_MATH_MAT4_ROW(out + 8, 8)
        ID_MATH_MAT4_ROW(out + 12, 12)

#undef ID_MATH_MAT4_ROW
    }

    // out = transpose(m)
    ID_FORCEINLINE void mat4_transpose_f32(const float* m, float* ID_RESTRICT out) noexcept
    {
        __m128 r0 = _mm_loadu_ps(m + 0);
        __m128 r1 = _mm_loadu_ps(m + 4);
        __m128 r2 = _mm_loadu_ps(m + 8);
        __m128 r3 = _mm_loadu_ps(m + 12);
        _MM_TRANSPOSE4_PS(r0, r1, r2, r3);
        _mm_storeu_ps(out + 0, r0);
        _mm_storeu_ps(out + 4, r1);
        _mm_storeu_ps(out + 8, r2);
        _mm_storeu_ps(out + 12, r3);
    }
} // namespace ID::Math::Detail
#endif // ID_MATH_SIMD_SSE2
