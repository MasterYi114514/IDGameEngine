#pragma once

/**
 *  数学域性能用例的计时骨架与指标记录辅助（与 `src/idjson`、`src/idlog` 的既有口径一致）。
 *
 *  - 预热（≥ 30 ms，不计时）→ 标定 pass 反算迭代数使单轮 ≈ 120 ms（methodology §2 要求 ≥ 100 ms）
 *    → 固定 5 轮计时，报中位数；进程内极差 > 20% 标 unstable 且不给评级；
 *  - 防优化由各用例的 operation lambda 负责（把结果累加进 checksum，循环外 `KeepAlive`）；
 *  - 计时区间内不做 Check、不打印、不分配；
 *  - 参考值：
 *    - `basis = os-baseline`：对照实现与待测路径在**同一轮、相邻位置、同一进程内**测量
 *      （grading.md §2 C），目标倍数 1.0，理由写进 note；
 *    - 没有同轮对照的操作 `basis` 留空 → `ungraded`（grading.md §4），只记录数量级。
 *  本文件不含任何数值参考实现，也不含被测调用。
 */

#include <cstddef>
#include <string>
#include <string_view>

#include "benchmark_support.hpp"

namespace ID::Bench::MathPerf
{
    constexpr int         kRounds          = 5;
    constexpr double      kMinRoundMs      = 100.0;
    constexpr double      kTargetRoundMs   = 120.0;
    constexpr double      kWarmupTargetMs  = 30.0;
    constexpr double      kProbeIterations = 8.0;
    constexpr std::size_t kMaxIterations   = 64'000'000;
    // 同轮对照的目标倍数：目标是"不慢于同轮对照的朴素实现"，因此目标值 = 对照实测 × 1.0
    constexpr double      kBaselineTargetMultiple = 1.0;

    struct Measurement
    {
        double      median_ns   = 0.0;
        double      minimum_ns  = 0.0;
        double      maximum_ns  = 0.0;
        double      spread      = 0.0;
        bool        is_unstable = false;
        std::size_t iterations  = 0;
    };

    template <typename Operation>
    Measurement MeasurePerOp(Operation& operation)
    {
        {
            const double warmup_start = NowNs();
            while (NowNs() - warmup_start < kWarmupTargetMs * 1.0e6)
            {
                operation();
            }
        }

        const double probe_start = NowNs();
        for (int index = 0; index < static_cast<int>(kProbeIterations); ++index)
        {
            operation();
        }
        double per_op_ns = (NowNs() - probe_start) / kProbeIterations;
        if (!(per_op_ns > 0.0))
        {
            per_op_ns = 1.0;
        }

        std::size_t iterations = static_cast<std::size_t>((kTargetRoundMs * 1.0e6) / per_op_ns);
        if (iterations < 1)
        {
            iterations = 1;
        }
        if (iterations > kMaxIterations)
        {
            iterations = kMaxIterations;
        }

        double samples[kRounds] = {};
        for (int round = 0; round < kRounds; ++round)
        {
            double elapsed_ns = 0.0;
            for (;;)
            {
                const Timer timer;
                for (std::size_t index = 0; index < iterations; ++index)
                {
                    operation();
                }
                elapsed_ns = timer.ElapsedNs();
                if (elapsed_ns >= kMinRoundMs * 1.0e6 || iterations >= kMaxIterations)
                {
                    break;
                }
                iterations = (iterations > kMaxIterations / 2) ? kMaxIterations : iterations * 2;
            }
            samples[round] = elapsed_ns / static_cast<double>(iterations);
        }

        const SampleStats stats = Summarize(samples, kRounds);
        Measurement      result{};
        result.median_ns   = stats.median;
        result.minimum_ns  = stats.minimum;
        result.maximum_ns  = stats.maximum;
        result.spread      = stats.spread;
        result.is_unstable = stats.is_unstable;
        result.iterations  = iterations;
        return result;
    }

    inline std::string MeasurementNote(const Measurement& measurement, std::string_view tail)
    {
        const double round_ms = measurement.median_ns * static_cast<double>(measurement.iterations) / 1.0e6;
        std::string  note = "iters=" + std::to_string(measurement.iterations);
        note += " rounds=" + std::to_string(kRounds);
        note += " 单轮≈" + FormatDouble(round_ms, 1) + " ms";
        note += " min=" + FormatDouble(measurement.minimum_ns, 2);
        note += " max=" + FormatDouble(measurement.maximum_ns, 2);
        note += " spread=" + FormatDouble(measurement.spread * 100.0, 1) + "%";
        note += tail;
        return note;
    }

    /**
     *  @brief 记录一条带同轮对照（os-baseline）的指标
     *  @note note 里同时写入操作说明、对照侧实测与对照侧极差（min / max / spread），
     *        以及任一侧进程内极差超 20% 时不给比值评级的事实（basis 留空 → ungraded 并计入退出码）
     */
    inline void RecordWithBaseline(std::string_view name, const Measurement& measurement, const Measurement& baseline,
                                   std::string_view operation_note)
    {
        const double reference_ns = baseline.median_ns * kBaselineTargetMultiple;
        std::string  tail = "；操作：" + std::string(operation_note)
                     + "；同轮同进程朴素对照实测=" + FormatDouble(baseline.median_ns, 3)
                     + " ns（相邻测量，同一输入；对照 iters=" + std::to_string(baseline.iterations)
                     + " min=" + FormatDouble(baseline.minimum_ns, 2)
                     + " max=" + FormatDouble(baseline.maximum_ns, 2)
                     + " spread=" + FormatDouble(baseline.spread * 100.0, 1) + "%"
                     + (baseline.is_unstable ? " unstable" : "")
                     + "）；目标倍数=" + FormatDouble(kBaselineTargetMultiple, 2)
                     + "，理由：库内路径不应慢于等价的朴素直接实现，grade 只表示相对该对照的比值；"
                       "对照与被测采用同一标量精度模式（float 或 double，与该指标的被测操作一致）、同数据、同进程、相邻位置";
        bool graded = true;
        if (measurement.is_unstable || baseline.is_unstable)
        {
            tail += "；本项不给比值评级：任一侧进程内 5 轮极差超出 grading.md §5 的 20% 噪声带 → basis 留空 → ungraded，"
                    "只做数量级比较";
            graded = false;
        }
        RecordMetric({
            .name         = name,
            .actual_ns    = measurement.median_ns,
            .reference_ns = reference_ns,
            .basis        = graded ? std::string_view("os-baseline") : std::string_view{},
            .note         = MeasurementNote(measurement, tail),
        });
    }

    /// @brief 记录一条没有同轮对照的指标：basis 留空 → ungraded（grading.md §4）
    inline void RecordUngraded(std::string_view name, const Measurement& measurement, std::string_view operation_note)
    {
        RecordMetric({
            .name         = name,
            .actual_ns    = measurement.median_ns,
            .reference_ns = 0.0,
            .basis        = std::string_view{},
            .note         = MeasurementNote(measurement, std::string("；") + std::string(operation_note)
                                                              + "；无可核实的同轮对照实现 → basis 留空 → ungraded"),
        });
    }
} // namespace ID::Bench::MathPerf
