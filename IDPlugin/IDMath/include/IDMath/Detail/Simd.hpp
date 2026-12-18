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
 *  本层只提供**内部**原语，覆盖：
 *  - 4x4 矩阵乘 / 矩阵×向量 / 转置 / 齐次点乘 / 仿射有限性扫描（存储型 Mat4 可直接按 16 字节装载）；
 *  - 4 通道向量的点积、逐分量加减乘、数乘、取负与逐位相等（Vec4 / Quat 的 4 个 float 连续存储）；
 *  - 3 通道向量的叉积原语（供 3x3 / 4x4 仿射求逆的伴随矩阵）与 3x3 矩阵×向量 / 行列式 / 求逆、
 *    4x4 仿射求逆（含仿射判定与求逆合并的状态版）与从 4x4 直接求法线矩阵（逆转置）
 *    （Vec3 / Mat3 是 12 字节/36 字节的紧凑布局，**只按 3 个 float 读**，不越界读第 4 通道）。
 *
 *  本层**不**打包 3x3 矩阵乘与 Vec3 叉积：这两处的运行期路径保持
 *  `Matrix::operator*(Matrix)` 与 `Vector::cross` 里的标量展开，3 通道装载、寄存器重排与
 *  逐通道写回的开销超过省下的乘加，实测慢于标量展开（编译器自动向量化），不要再接回本层。
 *
 *  4 通道加载都用 `loadu`：调用点无法保证对齐，而现代 x86 上对齐/非对齐访存的差别
 *  只在跨 cache line 时才显现；3 通道（Vec3 / Mat3 的行）有两个装载形态，都不越界读第 4 个
 *  float：`simd_load3_f32` 用 `_mm_set_ps` 逐字读入，供 3x3 矩阵族使用；`simd_load3_geometry_f32`
 *  用三条 `movss` + `unpcklps` + `movlhps` 在浮点通道内组装，供 AABB / OBB / ray 等几何热路径
 *  使用。写回 `simd_store3_f32` 只写 3 个 float（8 字节 `movq` + 第三通道 `movss`）。
 *
 *  舍入口径：逐分量的加/减/乘、3 通道叉积与“按列线性组合”的 3x3 矩阵×向量按与标量公式
 *  相同的运算顺序执行（不引入 FMA 的融合舍入），与对应标量实现逐位一致；4 通道点积 `vec4_dot_f32`
 *  使用水平求和（平衡归约），只服务纯数值点积（`Vector::dot`），与标量的左结合求和可能差
 *  最后 1~2 ulp，属于 `skills/id-math` 第 5 节的“在文档化容差内一致”。
 *  以点积结果做阈值 / 符号 / 分支判定的入口（`Vector::length_squared`、`Quaternion::dot`，以及
 *  由它们派生的 `try_normalize` / `try_normalized` / `is_zero` / `slerp` 小夹角阈值 / `nlerp`
 *  取向判定）不走本文件的归约，保持标量左结合求和，使失败通道与分支在各构建下逐位一致。
 *  NaN 与 ±Inf 按 IEEE 传播，不使用 `min_ps` / `max_ps` 替换带 NaN 约定的比较。
 */

#include "Core/Core.hpp"

#include <cstddef>
#include <limits>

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

    // 4x4 行优先矩阵 × 齐次点 (x, y, z, 1)，返回 (h_x, h_y, h_z, w) 四通道。
    // 点坐标直接以标量传入寄存器，不经内存组装 Vector<4>，省掉一次往返写回。
    ID_FORCEINLINE __m128 mat4_mul_point3_ps(const float* m, float x, float y, float z) noexcept
    {
        return mat4_mul_vec4_ps(m, _mm_set_ps(1.0f, z, y, x));
    }

    // 仿射 4x4 矩阵的前 12 个元素（左上 3x3 + 平移列）是否全部有限。
    // 3 次 16 字节加载正好覆盖前 48 字节（矩阵共 16 个 float，都在界内，不越界读）；
    // 判据与标量 `|value| <= max` 相同：NaN 与 ±Inf 的比较为 false。
    ID_FORCEINLINE bool mat4_affine_finite_f32(const float* m) noexcept
    {
        const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        const __m128 limit    = _mm_set1_ps(std::numeric_limits<float>::max());
        for (std::size_t row = 0; row < 3; ++row)
        {
            const __m128 magnitude = _mm_and_ps(_mm_loadu_ps(m + row * 4), abs_mask);
            if (_mm_movemask_ps(_mm_cmple_ps(magnitude, limit)) != 0xF)
            {
                return false;
            }
        }
        return true;
    }

    // ---------------------------------------------------------------- 3 通道装载与写回
    // 只读 3 个 float 并按 (x, y, z, 0) 组装；Vec3 与 Mat3 的行都是 12 字节，不能整块读 16 字节越界。
    // 两个装载形态不可互换：
    //  - `simd_load3_f32`（`_mm_set_ps` 逐字读入）供 3x3 矩阵族（`mat3_load_columns_f32` /
    //    `mat3_determinant_f32` / `mat3_mul_vec3_f32` / `mat3_normal_matrix_from_mat4_f32`）使用：
    //    GCC 把它折叠成逐分量的标量装载 + 广播，`transform_normal` 一类回路里循环不变的法线矩阵
    //    三列因此能被提升到回路外，回路内只做 3 次 `mulps`。
    //  - `simd_load3_geometry_f32`（三条 `movss` + `unpcklps` + `movlhps`，全程浮点通道）供
    //    AABB / OBB / ray 等几何热路径使用：不经过整数寄存器（跨循环提升时整数 64 位装载会被
    //    重新物化到栈上，反而引入栈往返）。
    // 对 `mat3_*` 换用后者会让矩阵列提升失效（回路每趟重新装载并重转置 3x3 矩阵）。
    ID_FORCEINLINE __m128 simd_load3_f32(const float* values) noexcept
    {
        return _mm_set_ps(0.0f, values[2], values[1], values[0]);
    }

    ID_FORCEINLINE __m128 simd_load3_geometry_f32(const float* values) noexcept
    {
        const __m128 lane0 = _mm_load_ss(values + 0);
        const __m128 lane1 = _mm_load_ss(values + 1);
        const __m128 lane2 = _mm_load_ss(values + 2);
        return _mm_movelh_ps(_mm_unpacklo_ps(lane0, lane1), lane2);
    }

    // 只写 3 个 float：低两通道一条 8 字节 `movq` 写出，第三通道 `movss`，不越界写第 4 个 float
    ID_FORCEINLINE void simd_store3_f32(float* out, __m128 value) noexcept
    {
        _mm_storel_epi64(reinterpret_cast<__m128i*>(out), _mm_castps_si128(value));
        _mm_store_ss(out + 2, _mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 2, 2, 2)));
    }

    // 单精度平方根：一条 `sqrtss`（与 `std::sqrt(float)` 同为 IEEE 正确舍入，逐位一致）。
    // 单独成函数是因为 MSVC x86 目标上 `std::sqrt(float)` 会落到 `__libm_sse2_sqrt_precise` 的库调用，
    // 开方落在阈值 / 容差依赖链上时多一层调用开销。
    ID_FORCEINLINE float simd_sqrt_f32(float value) noexcept
    {
        return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(value)));
    }

    // 标量绝对值 / 最大值（与 Detail::abs_value / Detail::max_value 相同的 NaN 比较口径）
    ID_FORCEINLINE float simd_abs_f32(float value) noexcept
    {
        return value < 0.0f ? -value : value;
    }

    ID_FORCEINLINE float simd_max_f32(float a, float b) noexcept
    {
        return a > b ? a : b;
    }

    // 寄存器内 3 通道叉积：a × b 的三个通道分别等于标量公式 a[1]*b[2]-a[2]*b[1] 等，
    // 乘法/减法顺序与标量一致（不合并成 FMA），第 4 通道无意义
    ID_FORCEINLINE __m128 simd_cross_ps(__m128 a, __m128 b) noexcept
    {
        const __m128 a_yzx = _mm_shuffle_ps(a, a, _MM_SHUFFLE(3, 0, 2, 1));
        const __m128 b_zxy = _mm_shuffle_ps(b, b, _MM_SHUFFLE(3, 1, 0, 2));
        const __m128 a_zxy = _mm_shuffle_ps(a, a, _MM_SHUFFLE(3, 1, 0, 2));
        const __m128 b_yzx = _mm_shuffle_ps(b, b, _MM_SHUFFLE(3, 0, 2, 1));
        return _mm_sub_ps(_mm_mul_ps(a_yzx, b_zxy), _mm_mul_ps(a_zxy, b_yzx));
    }

    // (a0*b0 + a1*b1) + a2*b2：左结合求和，与标量点积/平移列的行内求和顺序一致；只用前 3 个通道
    ID_FORCEINLINE float simd_dot3_ss(__m128 a, __m128 b) noexcept
    {
        const __m128 product = _mm_mul_ps(a, b);
        __m128 sum = _mm_add_ss(product, _mm_shuffle_ps(product, product, _MM_SHUFFLE(1, 1, 1, 1)));
        sum = _mm_add_ss(sum, _mm_shuffle_ps(product, product, _MM_SHUFFLE(2, 2, 2, 2)));
        return _mm_cvtss_f32(sum);
    }

    // ---------------------------------------------------------------- 4 通道向量原语
    // 点积用平衡归约（(p0+p2) + (p1+p3)），与标量左结合 `0 + p0 + p1 + p2 + p3` 可能差最后 1~2 ulp；
    // 只服务纯数值点积（`Vector::dot`）：任何以点积结果做阈值 / 符号 / 分支判定的路径改用
    // `vector_dot_left` 与 `Quaternion::dot` 的标量左结合求和，不得改回本函数。
    // NaN 与 ±Inf 走 IEEE 传播，不改变数值类别
    ID_FORCEINLINE float vec4_dot_f32(const float* a, const float* b) noexcept
    {
        const __m128 product = _mm_mul_ps(_mm_loadu_ps(a), _mm_loadu_ps(b));
        const __m128 lower = _mm_add_ps(product, _mm_movehl_ps(product, product));
        return _mm_cvtss_f32(_mm_add_ss(lower, _mm_shuffle_ps(lower, lower, _MM_SHUFFLE(1, 1, 1, 1))));
    }

    ID_FORCEINLINE void vec4_add_f32(const float* a, const float* b, float* out) noexcept
    {
        _mm_storeu_ps(out, _mm_add_ps(_mm_loadu_ps(a), _mm_loadu_ps(b)));
    }

    ID_FORCEINLINE void vec4_sub_f32(const float* a, const float* b, float* out) noexcept
    {
        _mm_storeu_ps(out, _mm_sub_ps(_mm_loadu_ps(a), _mm_loadu_ps(b)));
    }

    ID_FORCEINLINE void vec4_mul_f32(const float* a, const float* b, float* out) noexcept
    {
        _mm_storeu_ps(out, _mm_mul_ps(_mm_loadu_ps(a), _mm_loadu_ps(b)));
    }

    ID_FORCEINLINE void vec4_scale_f32(const float* a, float scalar, float* out) noexcept
    {
        _mm_storeu_ps(out, _mm_mul_ps(_mm_loadu_ps(a), _mm_set1_ps(scalar)));
    }

    // 取负只翻转符号位：与标量一元负号逐位一致（保留 -0 与 NaN 的符号位翻转）
    ID_FORCEINLINE void vec4_negate_f32(const float* a, float* out) noexcept
    {
        const __m128 sign_mask = _mm_castsi128_ps(_mm_set1_epi32(std::numeric_limits<int>::min()));
        _mm_storeu_ps(out, _mm_xor_ps(_mm_loadu_ps(a), sign_mask));
    }

    // 逐分量精确相等：NaN 分量比较为 false、±0 相等，与标量 `a[i] == b[i]` 相同
    ID_FORCEINLINE bool vec4_equal_f32(const float* a, const float* b) noexcept
    {
        return _mm_movemask_ps(_mm_cmpeq_ps(_mm_loadu_ps(a), _mm_loadu_ps(b))) == 0xF;
    }

    // ---------------------------------------------------------------- 3x3 矩阵原语
    // 按行装载后转置出三列（列向量语义）；第 4 行补 0 只用于 4x4 转置宏，不参与运算
    ID_FORCEINLINE void mat3_load_columns_f32(const float* m, __m128& column0, __m128& column1, __m128& column2) noexcept
    {
        __m128 row0 = simd_load3_f32(m + 0);
        __m128 row1 = simd_load3_f32(m + 3);
        __m128 row2 = simd_load3_f32(m + 6);
        __m128 row3 = _mm_setzero_ps();
        _MM_TRANSPOSE4_PS(row0, row1, row2, row3);
        column0 = row0;
        column1 = row1;
        column2 = row2;
    }

    // out = m * v（3x3 行优先矩阵、列向量）：标量入口从 `sum = 0` 开始逐列累加，
    // 这里从 +0 向量起步按同一顺序累加，保留 ±0 语义
    ID_FORCEINLINE void mat3_mul_vec3_f32(const float* m, const float* v, float* out) noexcept
    {
        __m128 col0 = _mm_setzero_ps();
        __m128 col1 = _mm_setzero_ps();
        __m128 col2 = _mm_setzero_ps();
        mat3_load_columns_f32(m, col0, col1, col2);
        const __m128 vector = simd_load3_f32(v);
        const __m128 vx = _mm_shuffle_ps(vector, vector, _MM_SHUFFLE(0, 0, 0, 0));
        const __m128 vy = _mm_shuffle_ps(vector, vector, _MM_SHUFFLE(1, 1, 1, 1));
        const __m128 vz = _mm_shuffle_ps(vector, vector, _MM_SHUFFLE(2, 2, 2, 2));
        __m128 acc = _mm_add_ps(_mm_setzero_ps(), _mm_mul_ps(col0, vx));
        acc = _mm_add_ps(acc, _mm_mul_ps(col1, vy));
        acc = _mm_add_ps(acc, _mm_mul_ps(col2, vz));
        simd_store3_f32(out, acc);
    }

    // 3x3 行列式：三个 2x2 子式在 3 个通道并行算（乘法/减法顺序与 scalar 逐式相同），
    // 再按标量公式 `(a00*c00 - a01*d1) + a02*d2` 的左结合顺序合并
    ID_FORCEINLINE float mat3_determinant_f32(const float* m) noexcept
    {
        const __m128 r1 = simd_load3_f32(m + 3); // (a10, a11, a12, 0)
        const __m128 r2 = simd_load3_f32(m + 6); // (a20, a21, a22, 0)
        const __m128 p = _mm_mul_ps(_mm_shuffle_ps(r1, r1, _MM_SHUFFLE(3, 0, 0, 1)),  // (a11, a10, a10)
                                    _mm_shuffle_ps(r2, r2, _MM_SHUFFLE(3, 1, 2, 2))); // (a22, a22, a21)
        const __m128 q = _mm_mul_ps(_mm_shuffle_ps(r1, r1, _MM_SHUFFLE(3, 1, 2, 2)),  // (a12, a12, a11)
                                    _mm_shuffle_ps(r2, r2, _MM_SHUFFLE(3, 0, 0, 1))); // (a21, a20, a20)
        const __m128 minors = _mm_sub_ps(p, q); // (a11*a22 - a12*a21, a10*a22 - a12*a20, a10*a21 - a11*a20)
        const __m128 products = _mm_mul_ps(minors, simd_load3_f32(m + 0)); // (a00*c00, a01*d1, a02*d2)
        __m128 sum = _mm_sub_ss(products, _mm_shuffle_ps(products, products, _MM_SHUFFLE(1, 1, 1, 1)));
        sum = _mm_add_ss(sum, _mm_shuffle_ps(products, products, _MM_SHUFFLE(2, 2, 2, 2)));
        return _mm_cvtss_f32(sum);
    }

    // 3x3 求逆：伴随矩阵三行 = 另两列的叉积（与标量伴随逐式同序），行列式与阈值判定按标量公式；
    // 失败时（归一化行列式不大于 relative_epsilon）不写 out，成功时才写满 9 个元素
    ID_FORCEINLINE bool mat3_invert_f32(const float* m, float* out, float relative_epsilon) noexcept
    {
        __m128 column0 = _mm_setzero_ps();
        __m128 column1 = _mm_setzero_ps();
        __m128 column2 = _mm_setzero_ps();
        mat3_load_columns_f32(m, column0, column1, column2);
        const __m128 inverse_row0 = simd_cross_ps(column1, column2);
        const __m128 inverse_row1 = simd_cross_ps(column2, column0);
        const __m128 inverse_row2 = simd_cross_ps(column0, column1);

        const float c00 = _mm_cvtss_f32(inverse_row0);
        const float c01 = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row1, inverse_row1, _MM_SHUFFLE(0, 0, 0, 0)));
        const float c02 = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row2, inverse_row2, _MM_SHUFFLE(0, 0, 0, 0)));
        const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;

        const float scale = simd_max_f32(simd_abs_f32(m[0]), simd_max_f32(simd_abs_f32(m[1]), simd_abs_f32(m[2])))
                          * simd_max_f32(simd_abs_f32(m[3]), simd_max_f32(simd_abs_f32(m[4]), simd_abs_f32(m[5])))
                          * simd_max_f32(simd_abs_f32(m[6]), simd_max_f32(simd_abs_f32(m[7]), simd_abs_f32(m[8])));
        if (!(simd_abs_f32(det) > relative_epsilon * scale))
        {
            return false;
        }

        const __m128 inv_det = _mm_set1_ps(1.0f / det);
        simd_store3_f32(out + 0, _mm_mul_ps(inverse_row0, inv_det));
        simd_store3_f32(out + 3, _mm_mul_ps(inverse_row1, inv_det));
        simd_store3_f32(out + 6, _mm_mul_ps(inverse_row2, inv_det));
        return true;
    }

    // 寄存器内前三个通道（(x, y, z)）的最大值；第 4 通道不参与（4x4 仿射求逆的行尺度只看 3x3 部分）
    // 有限输入下最大值与比较次序无关，因此与标量 `max(|a0|, max(|a1|, |a2|))` 逐位同值
    ID_FORCEINLINE float simd_max3_lanes_ps(__m128 value) noexcept
    {
        __m128 reduced = _mm_max_ps(value, _mm_shuffle_ps(value, value, _MM_SHUFFLE(1, 1, 1, 1)));
        reduced = _mm_max_ps(reduced, _mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 2, 2, 2)));
        return _mm_cvtss_f32(reduced);
    }

    // 4x4 仿射求逆（左上 3x3 + 平移列）：仿射判定（末行逐位 (0,0,0,1) + 前 12 个元素有限）、
    // 行列式阈值与求逆合并成一次装载。返回值：
    //   0 = 非仿射（末行不满足或前 12 个元素含非有限值）→ 调用方回落通用 4x4 求逆；
    //   1 = 仿射但奇异（3x3 归一化行列式不超过 relative_epsilon）→ 不写 out；
    //   2 = 仿射且可逆 → 写满 16 个元素。
    // 3x3 部分与 mat3_invert_f32 同一公式与阈值（列叉积、行列式、三行尺度之积），平移列按
    // `-(i00*t0 + i01*t1 + i02*t2)` 的左结合顺序取负；失败时不写 out（先判阈值再写）。
    // 平移列在转置时随第 4 列一起进寄存器，任何写入前就已读出（out 与 m 重叠的 m.invert(m) 成立）。
    ID_FORCEINLINE int mat4_affine_invert_f32_state(const float* m, float* out, float relative_epsilon) noexcept
    {
        const __m128 abs_mask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        const __m128 limit = _mm_set1_ps(std::numeric_limits<float>::max());
        __m128 row0 = _mm_loadu_ps(m + 0);
        __m128 row1 = _mm_loadu_ps(m + 4);
        __m128 row2 = _mm_loadu_ps(m + 8);
        const __m128 row3 = _mm_loadu_ps(m + 12);

        // 前 12 个元素的有限性（cmple：NaN 为 false，与标量 |v| <= max 一致）与末行逐位相等
        // （cmpeq：NaN 为 false、±0 相等，与标量 == 一致）
        const __m128 abs_row0 = _mm_and_ps(row0, abs_mask);
        const __m128 abs_row1 = _mm_and_ps(row1, abs_mask);
        const __m128 abs_row2 = _mm_and_ps(row2, abs_mask);
        const __m128 finite = _mm_and_ps(_mm_cmple_ps(abs_row0, limit),
                             _mm_and_ps(_mm_cmple_ps(abs_row1, limit), _mm_cmple_ps(abs_row2, limit)));
        const __m128 last_row = _mm_cmpeq_ps(row3, _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f));
        if (_mm_movemask_ps(_mm_and_ps(finite, last_row)) != 0xF)
        {
            return 0;
        }

        __m128 column0 = row0;
        __m128 column1 = row1;
        __m128 column2 = row2;
        __m128 translation = _mm_setzero_ps();
        _MM_TRANSPOSE4_PS(column0, column1, column2, translation); // 前三列 + 平移列 (m3, m7, m11, 0)

        const __m128 inverse_row0 = simd_cross_ps(column1, column2);
        const __m128 inverse_row1 = simd_cross_ps(column2, column0);
        const __m128 inverse_row2 = simd_cross_ps(column0, column1);

        const float c00 = _mm_cvtss_f32(inverse_row0);
        const float c01 = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row1, inverse_row1, _MM_SHUFFLE(0, 0, 0, 0)));
        const float c02 = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row2, inverse_row2, _MM_SHUFFLE(0, 0, 0, 0)));
        const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;

        // 行尺度 = 每行前 3 个元素绝对值的最大者（复用已算好的 abs 向量，不再逐元素取绝对值）
        const float scale = simd_max3_lanes_ps(abs_row0)
                          * simd_max3_lanes_ps(abs_row1)
                          * simd_max3_lanes_ps(abs_row2);
        if (!(simd_abs_f32(det) > relative_epsilon * scale))
        {
            return 1;
        }

        const __m128 inv_det = _mm_set1_ps(1.0f / det);
        const __m128 inverse_row0_scaled = _mm_mul_ps(inverse_row0, inv_det);
        const __m128 inverse_row1_scaled = _mm_mul_ps(inverse_row1, inv_det);
        const __m128 inverse_row2_scaled = _mm_mul_ps(inverse_row2, inv_det);
        const float translation_x = -simd_dot3_ss(inverse_row0_scaled, translation);
        const float translation_y = -simd_dot3_ss(inverse_row1_scaled, translation);
        const float translation_z = -simd_dot3_ss(inverse_row2_scaled, translation);

        simd_store3_f32(out + 0, inverse_row0_scaled);
        simd_store3_f32(out + 4, inverse_row1_scaled);
        simd_store3_f32(out + 8, inverse_row2_scaled);
        out[3] = translation_x;
        out[7] = translation_y;
        out[11] = translation_z;
        out[12] = 0.0f;
        out[13] = 0.0f;
        out[14] = 0.0f;
        out[15] = 1.0f;
        return 2;
    }

    // 法线矩阵（逆转置）直接从 4x4 矩阵的左上 3x3 算出并写成 transpose(inverse)：
    // 与 `Matrix<float,3,3>::invert`（mat3_invert_f32）+ `transposed()` 逐位一致，省掉 3x3
    // 中间对象的往返拷贝；3 行按 `simd_load3_f32` 只读 3 个 float，不越界读平移列。
    // 失败（奇异）时不写 out，语义与 mat3_invert_f32 相同。
    ID_FORCEINLINE bool mat3_normal_matrix_from_mat4_f32(const float* m, float* out, float relative_epsilon) noexcept
    {
        __m128 row0 = simd_load3_f32(m + 0);
        __m128 row1 = simd_load3_f32(m + 4);
        __m128 row2 = simd_load3_f32(m + 8);
        __m128 row3 = _mm_setzero_ps();
        _MM_TRANSPOSE4_PS(row0, row1, row2, row3);

        const __m128 inverse_row0 = simd_cross_ps(row1, row2);
        const __m128 inverse_row1 = simd_cross_ps(row2, row0);
        const __m128 inverse_row2 = simd_cross_ps(row0, row1);

        const float c00 = _mm_cvtss_f32(inverse_row0);
        const float c01 = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row1, inverse_row1, _MM_SHUFFLE(0, 0, 0, 0)));
        const float c02 = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row2, inverse_row2, _MM_SHUFFLE(0, 0, 0, 0)));
        const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;

        const float scale = simd_max_f32(simd_abs_f32(m[0]), simd_max_f32(simd_abs_f32(m[1]), simd_abs_f32(m[2])))
                          * simd_max_f32(simd_abs_f32(m[4]), simd_max_f32(simd_abs_f32(m[5]), simd_abs_f32(m[6])))
                          * simd_max_f32(simd_abs_f32(m[8]), simd_max_f32(simd_abs_f32(m[9]), simd_abs_f32(m[10])));
        if (!(simd_abs_f32(det) > relative_epsilon * scale))
        {
            return false;
        }

        const __m128 inv_det = _mm_set1_ps(1.0f / det);
        const __m128 inverse_row0_scaled = _mm_mul_ps(inverse_row0, inv_det);
        const __m128 inverse_row1_scaled = _mm_mul_ps(inverse_row1, inv_det);
        const __m128 inverse_row2_scaled = _mm_mul_ps(inverse_row2, inv_det);

        // transpose(inverse)：第 r 行取三行逆矩阵的第 r 个分量
        out[0] = _mm_cvtss_f32(inverse_row0_scaled);
        out[1] = _mm_cvtss_f32(inverse_row1_scaled);
        out[2] = _mm_cvtss_f32(inverse_row2_scaled);
        out[3] = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row0_scaled, inverse_row0_scaled, _MM_SHUFFLE(1, 1, 1, 1)));
        out[4] = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row1_scaled, inverse_row1_scaled, _MM_SHUFFLE(1, 1, 1, 1)));
        out[5] = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row2_scaled, inverse_row2_scaled, _MM_SHUFFLE(1, 1, 1, 1)));
        out[6] = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row0_scaled, inverse_row0_scaled, _MM_SHUFFLE(2, 2, 2, 2)));
        out[7] = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row1_scaled, inverse_row1_scaled, _MM_SHUFFLE(2, 2, 2, 2)));
        out[8] = _mm_cvtss_f32(_mm_shuffle_ps(inverse_row2_scaled, inverse_row2_scaled, _MM_SHUFFLE(2, 2, 2, 2)));
        return true;
    }
} // namespace ID::Math::Detail
#endif // ID_MATH_SIMD_SSE2
