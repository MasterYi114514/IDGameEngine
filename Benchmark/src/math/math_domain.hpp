#pragma once

#include <cstddef>

/**
 *  IDMath 测试域的声明与后端选择。
 *
 *  域划分（`skills/benchmark/SKILL.md` 第 9 节、`skills/id-math/SKILL.md` 第 7 节）：
 *  - `math.simd`：默认 Release 构建（未定义 `ID_MATH_NO_SIMD`）注册并运行，被测对象是
 *    `IDMath` 的编译期 SIMD 路径；
 *  - `math.scalar`：标量构建（全局定义 `ID_MATH_NO_SIMD`，T188 的两个标量预设）注册并运行，
 *    被测对象是标量路径。
 *  两者各自独立成域：各自的域声明入口、独立参考实现（`math_reference_simd.hpp` /
 *  `math_reference_scalar.hpp`）、独立冻结容差表（`math_tolerance_simd.hpp` /
 *  `math_tolerance_scalar.hpp`）与独立证据；不得用一个后端的结果代表另一个。
 *  同一个构建里只登记一个数学域，另一个后端在本构建未选中，域内以一条 `Skip` 记录该事实。
 *
 *  声明放在本目录（随实现），不放 `Benchmark/include/`：与本工作台既有 `window` 域一致，
 *  主入口直接包含本头并登记一行 `Run`。
 */

#if defined(ID_MATH_NO_SIMD)
    #define BENCHMARK_MATH_DOMAIN_NAME      "math.scalar"
    #define BENCHMARK_MATH_CASE_PREFIX      "math.scalar."
    #define BENCHMARK_MATH_BACKEND          "ID_MATH_NO_SIMD defined (scalar path)"
    #define BENCHMARK_MATH_OTHER_BACKEND    "math.simd"
#else
    #define BENCHMARK_MATH_DOMAIN_NAME      "math.simd"
    #define BENCHMARK_MATH_CASE_PREFIX      "math.simd."
    #define BENCHMARK_MATH_BACKEND          "ID_MATH_NO_SIMD undefined (compile-time SIMD path)"
    #define BENCHMARK_MATH_OTHER_BACKEND    "math.scalar"
#endif

namespace ID::Bench
{
    /// @brief 本构建选中的数学域正确性用例（域身份由 `ID_MATH_NO_SIMD` 决定）
    void MathCorrectnessTest() noexcept;

    /// @brief 本构建选中的数学域性能基线用例
    void MathPerformanceTest() noexcept;

    /// @brief 性能区的测量配置、参考依据、统计口径与覆盖局限说明
    void MathPerformanceNotes() noexcept;
} // namespace ID::Bench
