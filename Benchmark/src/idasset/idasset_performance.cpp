#include "benchmark_idasset.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "IDAsset.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Types/Blob.hpp"
#include "benchmark_support.hpp"
#include "idasset/idasset_test_support.hpp"

/**
 *  IDAsset 性能用例（P0）。
 *
 *  测量项（独立、同配置、固定种子）：
 *  1. 随机查询 `contains`：两个工作集（256 / 65536 个存活槽），与同轮相邻、同尺寸的直接数组索引对照
 *     比较（os-baseline，目标倍数 1.0；仅数量级参照，不是硬件下界）；
 *  2. 内存加载 `load_memory<Blob>`：4 KiB / 1 MiB 两支载荷（固定种子填充）；
 *  3. 文件加载 `load<Blob>`：4 KiB / 1 MiB 两支夹具文件（固定种子填充；未隔离 OS 文件缓存状态）。
 *
 *  口径：
 *  - 每项先预热（不计时），再固定 5 轮报告每操作中位耗时（min/max/spread 写进 note）；另做一次独立采样 pass
 *    报告 P95/P99 尾部分位（样本为批平均或单次加载，不是 5 轮中位；与主指标分开记录）；
 *  - 迭代数按 120 ms/轮标定（探针估计），逐项在 note 披露；
 *  - 固定种子：随机访问顺序来自固定种子索引序列（len=65536），载荷字节由固定种子生成；不依赖系统随机源；
 *  - 计时区间内不做 Check、不打印、不分配缓冲区（采样缓冲预分配），结果经跨 TU sink 保活（KeepAlive）；
 *  - 参考值：只有随机查询有同轮数组对照（os-baseline）；加载与尾部分位没有同口径对照，basis 留空 →
 *    ungraded 并计入退出码位 1（grading.md §4：没有依据不编造参考值）；
 *  - 进程内 5 轮极差超过 20% 噪声带的项不评级（basis 留空、note 标注 unstable）；
 *  - 加载循环口径为「load + 视图长度读取 + 租约 reset + unload」的稳态完整循环，避免容量与驻留预算累积。
 */

namespace
{
    namespace IdAssetTest = ID::Bench::IdAssetTest;

    using ID::Asset::AssetHandle;
    using ID::Asset::AssetLease;
    using ID::Asset::AssetManager;
    using ID::Asset::Blob;
    using ID::Bench::Check;
    using ID::Bench::FormatDouble;
    using ID::Bench::KeepAlive;
    using ID::Bench::NowNs;
    using ID::Bench::PercentileOfSorted;
    using ID::Bench::RecordMetric;
    using ID::Bench::SampleStats;
    using ID::Bench::Summarize;
    using ID::Bench::TempPath;
    using ID::Bench::Timer;
    using ID::Bench::Uncovered;

    constexpr int           kRounds             = 5;
    constexpr double        kTargetRoundNs      = 120.0e6;
    constexpr std::size_t   kMinIters           = 16;
    constexpr std::size_t   kMaxIters           = 64'000'000;
    constexpr std::size_t   kSeqCapacity        = 65536;
    constexpr std::size_t   kSeqMask            = kSeqCapacity - 1;
    constexpr std::uint64_t kIndexSeed          = 0x243F6A8885A308D3ull;
    constexpr std::uint64_t kPayloadSeedSmall   = 0x13198A2E03707344ull;
    constexpr std::uint64_t kPayloadSeedLarge   = 0xA4093822299F31D0ull;
    constexpr std::size_t   kWsSmall            = 256;
    constexpr std::size_t   kWsLarge            = 65536;
    constexpr std::size_t   kPayload4k          = 4096;
    constexpr std::size_t   kPayload1m          = 1024 * 1024;
    constexpr std::size_t   kTailBatchQuery     = 64;
    constexpr std::size_t   kTailSamplesQuery   = 4096;
    constexpr std::size_t   kTailSamplesLoad4k  = 512;
    constexpr std::size_t   kTailSamplesLoad1m  = 128;
    constexpr double        kMinRoundMs         = 100.0;

    constexpr const char* kRedirectUnavailable =
        "环境不适用：StdoutRedirect 无法建立（非 Windows 平台未实现），性能会话的 IDLog 终端日志无法与报告输出分离";

    std::uint64_t next_random(std::uint64_t& state) noexcept
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    }

    void fill_index_sequence(std::vector<std::uint32_t>& out, std::uint32_t bound, std::uint64_t seed)
    {
        out.resize(kSeqCapacity);
        std::uint64_t state = seed;
        for (std::size_t i = 0; i < kSeqCapacity; ++i)
        {
            out[i] = static_cast<std::uint32_t>(next_random(state) % bound);
        }
    }

    void fill_payload(std::vector<std::byte>& payload, std::uint64_t seed)
    {
        std::uint64_t state = seed;
        for (std::size_t i = 0; i < payload.size(); ++i)
        {
            payload[i] = static_cast<std::byte>(next_random(state) & 0xFFull);
        }
    }

    bool ensure_directory(const std::string& path) noexcept
    {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        error.clear();
        return std::filesystem::is_directory(path, error);
    }

    bool write_binary_file(const std::string& path, const std::vector<std::byte>& payload) noexcept
    {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream.is_open())
        {
            return false;
        }
        if (!payload.empty())
        {
            stream.write(reinterpret_cast<const char*>(payload.data()),
                         static_cast<std::streamsize>(payload.size()));
        }
        stream.close();
        return !stream.fail();
    }

    bool begin_perf_session(const char* session_name) noexcept
    {
        bool redirected = false;
        if (IdAssetTest::begin_session(redirected))
        {
            return true;
        }
        if (!redirected)
        {
            ID::Bench::Skip(session_name, kRedirectUnavailable);
        }
        else
        {
            Check(false, std::string(session_name) + ".init",
                  "前置：性能会话 init() 应返回 true，未建立可运行会话");
        }
        return false;
    }

    void end_perf_session(const char* session_name) noexcept
    {
        bool redirected = false;
        const bool ok = IdAssetTest::end_session(redirected);
        if (redirected)
        {
            Check(ok, session_name, "性能会话收尾：静默 shutdown() 完成关闭（无残留外部租约）");
        }
    }

    template <typename Body>
    double time_round(Body&& body, std::size_t iters) noexcept
    {
        std::uint64_t sink = 0;
        const Timer timer;
        for (std::size_t i = 0; i < iters; ++i)
        {
            sink += static_cast<std::uint64_t>(body(i));
        }
        const double ns_per_op = timer.ElapsedNs() / static_cast<double>(iters);
        KeepAlive(&sink);
        return ns_per_op;
    }

    template <typename Body>
    std::size_t calibrate_iters(Body&& body, std::size_t probe_ops) noexcept
    {
        std::uint64_t sink = 0;
        const Timer timer;
        for (std::size_t i = 0; i < probe_ops; ++i)
        {
            sink += static_cast<std::uint64_t>(body(i));
        }
        const double elapsed_ns = timer.ElapsedNs();
        KeepAlive(&sink);
        if (elapsed_ns <= 0.0)
        {
            return kMaxIters;
        }
        const double per_op = elapsed_ns / static_cast<double>(probe_ops);
        if (per_op <= 1.0e-6)
        {
            return kMaxIters;
        }
        const double target = kTargetRoundNs / per_op;
        if (target <= static_cast<double>(kMinIters))
        {
            return kMinIters;
        }
        if (target >= static_cast<double>(kMaxIters))
        {
            return kMaxIters;
        }
        return static_cast<std::size_t>(target);
    }

    struct RoundsStats
    {
        SampleStats stats{};
        std::size_t iters       = 0;
        double      round_ms    = 0.0;
    };

    template <typename Body>
    RoundsStats measure_rounds(Body&& body, std::size_t iters) noexcept
    {
        double samples[kRounds] = {};
        const std::size_t warmup = iters / 4 + 1;
        std::uint64_t warm_sink = 0;
        for (std::size_t i = 0; i < warmup; ++i)
        {
            warm_sink += static_cast<std::uint64_t>(body(i));
        }
        KeepAlive(&warm_sink);
        for (int round = 0; round < kRounds; ++round)
        {
            samples[round] = time_round(body, iters);
        }
        RoundsStats out{};
        out.stats = Summarize(samples, kRounds);
        out.iters = iters;
        out.round_ms = out.stats.median * static_cast<double>(iters) / 1.0e6;
        return out;
    }

    struct PairStats
    {
        RoundsStats target{};
        RoundsStats baseline{};
    };

    // 同轮相邻成对测量：每一轮内先测目标再立即测对照（不引用历史或其它轮数据）
    template <typename TargetBody, typename BaselineBody>
    PairStats measure_pair(TargetBody&& target, std::size_t target_iters,
                           BaselineBody&& baseline, std::size_t baseline_iters) noexcept
    {
        double target_samples[kRounds] = {};
        double baseline_samples[kRounds] = {};

        std::uint64_t target_sink = 0;
        const std::size_t target_warmup = target_iters / 4 + 1;
        for (std::size_t i = 0; i < target_warmup; ++i)
        {
            target_sink += static_cast<std::uint64_t>(target(i));
        }
        KeepAlive(&target_sink);

        std::uint64_t baseline_sink = 0;
        const std::size_t baseline_warmup = baseline_iters / 4 + 1;
        for (std::size_t i = 0; i < baseline_warmup; ++i)
        {
            baseline_sink += static_cast<std::uint64_t>(baseline(i));
        }
        KeepAlive(&baseline_sink);

        for (int round = 0; round < kRounds; ++round)
        {
            target_samples[round] = time_round(target, target_iters);
            baseline_samples[round] = time_round(baseline, baseline_iters);
        }

        PairStats out{};
        out.target.stats = Summarize(target_samples, kRounds);
        out.target.iters = target_iters;
        out.target.round_ms = out.target.stats.median * static_cast<double>(target_iters) / 1.0e6;
        out.baseline.stats = Summarize(baseline_samples, kRounds);
        out.baseline.iters = baseline_iters;
        out.baseline.round_ms = out.baseline.stats.median * static_cast<double>(baseline_iters) / 1.0e6;
        return out;
    }

    struct TailResult
    {
        double      median  = 0.0;
        double      p95     = 0.0;
        double      p99     = 0.0;
        std::size_t samples = 0;
        std::size_t batch   = 0;
    };

    template <typename Body>
    TailResult sample_tail(Body&& body, std::size_t sample_count, std::size_t batch) noexcept
    {
        std::vector<double> latencies(sample_count, 0.0);
        std::uint64_t sink = 0;
        std::size_t base = 0;
        for (std::size_t sample = 0; sample < sample_count; ++sample)
        {
            const double begin = NowNs();
            for (std::size_t k = 0; k < batch; ++k)
            {
                sink += static_cast<std::uint64_t>(body(base + k));
            }
            const double end = NowNs();
            latencies[sample] = (end - begin) / static_cast<double>(batch);
            base += batch;
        }
        KeepAlive(&sink);
        std::sort(latencies.begin(), latencies.end());
        TailResult out{};
        out.samples = sample_count;
        out.batch = batch;
        out.median = PercentileOfSorted(latencies.data(), sample_count, 0.50);
        out.p95 = PercentileOfSorted(latencies.data(), sample_count, 0.95);
        out.p99 = PercentileOfSorted(latencies.data(), sample_count, 0.99);
        return out;
    }

    struct BaselineSlot
    {
        std::uint32_t   generation  = 0;
        std::uint16_t   layout      = 0;
        std::uint8_t    state       = 0;
        std::uint8_t    flags       = 0;
        const void*     revision    = nullptr;
    };

    void fill_baseline(std::vector<BaselineSlot>& baseline, const std::vector<AssetHandle>& handles,
                       AssetManager& assets) noexcept
    {
        const void* const revision_marker = static_cast<const void*>(&assets);
        for (const AssetHandle handle : handles)
        {
            const std::uint32_t slot = ID::Asset::slot_of(handle);
            if (slot < baseline.size())
            {
                BaselineSlot& entry = baseline[slot];
                entry.generation = ID::Asset::generation_of(handle);
                entry.layout = 0;
                entry.state = 1;
                entry.flags = 0;
                entry.revision = revision_marker;
            }
        }
    }

    void record_query_case(std::string_view name, AssetManager& assets,
                           const std::vector<AssetHandle>& handles,
                           const std::vector<BaselineSlot>& baseline,
                           const std::vector<std::uint32_t>& seq,
                           std::size_t working_set) noexcept
    {
        std::size_t live = 0;
        for (const AssetHandle handle : handles)
        {
            if (assets.contains(handle))
            {
                ++live;
            }
        }
        Check(live == handles.size(), std::string(name) + ".setup_live",
              "前置：工作集内全部句柄 contains() 为 true（计时前已发布）");

        auto target = [&assets, &handles, &seq](std::size_t op) noexcept -> std::uint32_t
        {
            const AssetHandle handle = handles[seq[op & kSeqMask]];
            return assets.contains(handle) ? 1u : 0u;
        };
        auto baseline_body = [&handles, &baseline, &seq](std::size_t op) noexcept -> std::uint32_t
        {
            const AssetHandle handle = handles[seq[op & kSeqMask]];
            const std::uint32_t slot = ID::Asset::slot_of(handle);
            if (slot >= baseline.size())
            {
                return 0u;
            }
            const std::uint32_t generation = ID::Asset::generation_of(handle);
            const BaselineSlot& entry = baseline[slot];
            return (entry.generation == generation && entry.state == 1 && entry.revision != nullptr) ? 1u : 0u;
        };

        const std::size_t target_iters = calibrate_iters(target, 4096);
        const std::size_t baseline_iters = calibrate_iters(baseline_body, 16384);
        const PairStats pair = measure_pair(target, target_iters, baseline_body, baseline_iters);

        const bool stable = !pair.target.stats.is_unstable && !pair.baseline.stats.is_unstable;
        std::string note = "工作集=" + std::to_string(working_set)
            + " 个存活槽（Manager 分页槽表）对同尺寸直接数组；固定种子访问序列 len=" + std::to_string(kSeqCapacity)
            + "（seed=0x243F6A8885A308D3）；target 迭代=" + std::to_string(pair.target.iters)
            + "/轮、baseline 迭代=" + std::to_string(pair.baseline.iters)
            + "/轮，各 5 轮（单轮≈" + FormatDouble(pair.target.round_ms, 1) + "/"
            + FormatDouble(pair.baseline.round_ms, 1) + " ms）；target 中位/最小/最大="
            + FormatDouble(pair.target.stats.median, 2) + "/" + FormatDouble(pair.target.stats.minimum, 2) + "/"
            + FormatDouble(pair.target.stats.maximum, 2) + " ns（极差=" + FormatDouble(pair.target.stats.spread * 100.0, 1)
            + "%）；baseline 中位/最小/最大=" + FormatDouble(pair.baseline.stats.median, 2) + "/"
            + FormatDouble(pair.baseline.stats.minimum, 2) + "/" + FormatDouble(pair.baseline.stats.maximum, 2)
            + " ns（极差=" + FormatDouble(pair.baseline.stats.spread * 100.0, 1) + "%）";
#if BENCHMARK_IDASSET_SHARED
        note += "；SHARED 形态：contains 经一次跨 DLL 导出调用（接入额外成本未与插件逻辑分离）";
#endif
        if (stable)
        {
            note += "；reference=同轮相邻直接数组对照×1.0 [os-baseline]：同尺寸数组、同一 handle 序列与随机顺序、"
                    "同一轮内相邻测量；目标倍数 1.0 的理由：容器查询不应引入额外间接层；对照不含 Manager 分页/边界/"
                    "世代检查，仅是数量级参照，不是硬件下界";
        }
        else
        {
            note += "；本项进程内极差超出 20% 噪声带 → unstable、不评级（basis 留空 → ungraded 并计入退出码），"
                    "只做数量级比较";
        }

        RecordMetric({
            .name         = name,
            .actual_ns    = pair.target.stats.median,
            .reference_ns = stable ? pair.baseline.stats.median : 0.0,
            .basis        = stable ? std::string_view("os-baseline") : std::string_view(),
            .note         = note
        });

        if (pair.target.round_ms < kMinRoundMs || pair.baseline.round_ms < kMinRoundMs)
        {
            ID::Bench::Warn(std::string(name) + ".round_duration",
                            "单轮时长低于 methodology §2 的 100 ms 下限（target="
                                + FormatDouble(pair.target.round_ms, 1) + " ms、baseline="
                                + FormatDouble(pair.baseline.round_ms, 1) + " ms）：样本质量下降，需提高迭代数后重测");
        }

        const TailResult tail = sample_tail(target, kTailSamplesQuery, kTailBatchQuery);
        std::string tail_note = "单次采样 pass（非 5 轮中位数）：工作集=" + std::to_string(working_set)
            + " 个存活槽；批大小=" + std::to_string(tail.batch) + " op/样本，样本数=" + std::to_string(tail.samples)
            + "；固定种子访问序列同主指标；本 pass 中位/P95/P99=" + FormatDouble(tail.median, 2) + "/"
            + FormatDouble(tail.p95, 2) + "/" + FormatDouble(tail.p99, 2)
            + " ns（批平均后的尾部分位估计，不是单次 op 独立计时）；basis 留空 → ungraded：尾部分位受调度与缓存噪声"
              "支配，且跨进程 5 连跑资格未进入代码自动判定（framework.md §4），只做数量级比较";
        std::string p95_name = std::string(name) + ".p95";
        std::string p99_name = std::string(name) + ".p99";
        RecordMetric({
            .name         = p95_name,
            .actual_ns    = tail.p95,
            .reference_ns = 0.0,
            .basis        = std::string_view(),
            .note         = tail_note
        });
        RecordMetric({
            .name         = p99_name,
            .actual_ns    = tail.p99,
            .reference_ns = 0.0,
            .basis        = std::string_view(),
            .note         = tail_note
        });
    }

    template <typename Body>
    void record_load_case(const std::string& name, Body&& body, std::size_t probe_ops,
                          std::size_t tail_samples, const std::string& config_text) noexcept
    {
        bool cycle_ok = true;
        for (int index = 0; index < 4; ++index)
        {
            if (body(static_cast<std::size_t>(index)) == 0u)
            {
                cycle_ok = false;
            }
        }
        Check(cycle_ok, name + ".cycle_ok",
              "前置：完整循环（load + 视图长度读取 + 租约 reset + unload）每一步成功并返回期望字节数");

        const std::size_t iters = calibrate_iters(body, probe_ops);
        const RoundsStats rounds = measure_rounds(body, iters);

        std::string note = config_text
            + "；完整循环=load + 视图长度读取 + 租约 reset + unload；迭代=" + std::to_string(rounds.iters)
            + "/轮×5 轮（单轮≈" + FormatDouble(rounds.round_ms, 1) + " ms）；中位/最小/最大="
            + FormatDouble(rounds.stats.median, 2) + "/" + FormatDouble(rounds.stats.minimum, 2) + "/"
            + FormatDouble(rounds.stats.maximum, 2) + " ns；极差=" + FormatDouble(rounds.stats.spread * 100.0, 1)
            + "%";
        if (rounds.stats.is_unstable)
        {
            note += "；unstable（进程内极差超 20% 噪声带）";
        }
        note += "；basis 留空 → ungraded：本项没有同轮、同口径的等价对照实现（直接 memcpy/fread 不含内存分配、"
                "槽提交与预算记账，口径不同），按 grading.md §4 不编造参考值";

        RecordMetric({
            .name         = name,
            .actual_ns    = rounds.stats.median,
            .reference_ns = 0.0,
            .basis        = std::string_view(),
            .note         = note
        });

        if (rounds.round_ms < kMinRoundMs)
        {
            ID::Bench::Warn(name + ".round_duration",
                            "单轮 " + FormatDouble(rounds.round_ms, 1)
                                + " ms 低于 methodology §2 的 100 ms 下限：样本质量下降，需提高迭代数后重测");
        }

        const TailResult tail = sample_tail(body, tail_samples, 1);
        std::string tail_note = "单次采样 pass（非 5 轮中位数）：" + config_text
            + "；每样本 1 次完整循环，样本数=" + std::to_string(tail.samples)
            + "；本 pass 中位/P95/P99=" + FormatDouble(tail.median, 2) + "/" + FormatDouble(tail.p95, 2) + "/"
            + FormatDouble(tail.p99, 2)
            + " ns；basis 留空 → ungraded：加载耗时受分配器与 I/O 噪声支配，且没有同口径对照与跨进程资格"
              "（framework.md §4），只做数量级比较";
        std::string p95_name = name + ".p95";
        std::string p99_name = name + ".p99";
        RecordMetric({
            .name         = p95_name,
            .actual_ns    = tail.p95,
            .reference_ns = 0.0,
            .basis        = std::string_view(),
            .note         = tail_note
        });
        RecordMetric({
            .name         = p99_name,
            .actual_ns    = tail.p99,
            .reference_ns = 0.0,
            .basis        = std::string_view(),
            .note         = tail_note
        });
    }

    void run_query_working_set(AssetManager& assets, std::size_t working_set,
                               std::string_view metric_name) noexcept
    {
        const std::byte payload[] = { std::byte{ 0x01 } };
        const std::span<const std::byte> input(payload, 1);

        std::vector<AssetHandle> handles;
        handles.reserve(working_set);
        for (std::size_t i = 0; i < working_set; ++i)
        {
            auto loaded = assets.load_memory<Blob>(input);
            if (!loaded)
            {
                break;
            }
            AssetLease<Blob> lease = std::move(loaded).value();
            handles.push_back(lease.handle());
            lease.reset();
        }
        Check(handles.size() == working_set, std::string(metric_name) + ".setup_loaded",
              "前置：加载工作集内全部存活 Blob 槽位成功");

        if (handles.size() != working_set)
        {
            return;
        }

        std::vector<BaselineSlot> baseline(working_set);
        fill_baseline(baseline, handles, assets);
        std::vector<std::uint32_t> seq;
        fill_index_sequence(seq, static_cast<std::uint32_t>(working_set), kIndexSeed);
        record_query_case(metric_name, assets, handles, baseline, seq, working_set);
    }

    void run_memory_load(AssetManager& assets, const char* name, std::size_t payload_bytes,
                         std::uint64_t seed, std::size_t tail_samples) noexcept
    {
        std::vector<std::byte> payload(payload_bytes);
        fill_payload(payload, seed);
        const std::span<const std::byte> input(payload.data(), payload.size());

        auto body = [&assets, input, payload_bytes](std::size_t) noexcept -> std::uint32_t
        {
            auto loaded = assets.load_memory<Blob>(input);
            if (!loaded)
            {
                return 0u;
            }
            AssetLease<Blob> lease = std::move(loaded).value();
            const AssetHandle handle = lease.handle();
            const std::size_t size = lease.view().bytes.size();
            lease.reset();
            if (!assets.unload(handle))
            {
                return 0u;
            }
            return (size == payload_bytes) ? 1u : 0u;
        };

        const std::string config_text = "来源=内存 load_memory<Blob>；工作集=单条载荷 " + std::to_string(payload_bytes)
            + " B（固定种子填充，seed=0x13198A2E03707344 / 0xA4093822299F31D0）；每轮结束驻留归零";
        const std::size_t probe_ops = (payload_bytes > 100000) ? 8 : 64;
        record_load_case(name, body, probe_ops, tail_samples, config_text);
    }

    void run_file_load(AssetManager& assets, const char* name, const char* relative_path,
                       const std::vector<std::byte>& expected, std::size_t tail_samples) noexcept
    {
        bool content_ok = false;
        {
            auto loaded = assets.load<Blob>(relative_path);
            if (loaded)
            {
                AssetLease<Blob> lease = std::move(loaded).value();
                const std::span<const std::byte> view = lease.view().bytes;
                content_ok = (view.size() == expected.size())
                    && (view.empty() || std::memcmp(view.data(), expected.data(), view.size()) == 0);
                const AssetHandle handle = lease.handle();
                lease.reset();
                if (!assets.unload(handle))
                {
                    content_ok = false;
                }
            }
        }
        Check(content_ok, std::string(name) + ".content_ok",
              "前置：文件加载内容与固定种子夹具字节逐字节一致");

        const std::size_t payload_bytes = expected.size();
        auto body = [&assets, relative_path, payload_bytes](std::size_t) noexcept -> std::uint32_t
        {
            auto loaded = assets.load<Blob>(relative_path);
            if (!loaded)
            {
                return 0u;
            }
            AssetLease<Blob> lease = std::move(loaded).value();
            const AssetHandle handle = lease.handle();
            const std::size_t size = lease.view().bytes.size();
            lease.reset();
            if (!assets.unload(handle))
            {
                return 0u;
            }
            return (size == payload_bytes) ? 1u : 0u;
        };

        const std::string config_text = "来源=文件 load<Blob>；工作集=单份夹具文件 " + std::to_string(payload_bytes)
            + " B（固定种子填充；OS 文件缓存状态未隔离）";
        const std::size_t probe_ops = (payload_bytes > 100000) ? 4 : 32;
        record_load_case(name, body, probe_ops, tail_samples, config_text);
    }
} // namespace

namespace ID::Bench
{
    void IdAssetPerformanceTest() noexcept
    {
        ReportLine("config (IDAsset perf): 随机查询工作集=256/65536 个存活槽（固定种子索引序列 len=65536, "
                   "seed=0x243F6A8885A308D3）；同轮相邻对照=同尺寸直接数组索引（同一 handle 序列与访问顺序）；"
                   "加载工作集=Blob 4 KiB(4096 B)/1 MiB(1,048,576 B)，内存与文件来源各一份，循环口径="
                   "load + 视图长度读取 + 租约 reset + unload");
        ReportLine("config (IDAsset perf): 统计口径=每项先预热（不计时）再固定 5 轮报中位耗时（min/max/spread 写进 "
                   "note）+ 独立采样 pass 报中位/P95/P99；迭代数按 120 ms/轮标定并逐项披露；线程=1（绑核见报告头）；"
                   "查询的 p95/p99 是批平均（64 op/样本）后的尾部分位估计，不是单次 op 独立计时");
        ReportLine("config (IDAsset perf): 参考值口径=随机查询用同轮数组对照 [os-baseline]（目标倍数 1.0，仅数量级"
                   "参照、不是硬件下界）；加载与尾部分位没有同口径对照 → basis 留空 [n/a] ungraded（不编造参考值）；"
                   "进程内极差超 20% 的项不评级；跨进程 5 连跑资格未进入代码自动判定（framework.md §4）");

        AssetManager& assets = AssetManager::instance();

        // ---- 1. 随机查询（同轮数组对照，两个工作集；每个工作集独立会话，槽号从 0 开始） ----
        if (begin_perf_session("idasset.perf.query_small_session"))
        {
            run_query_working_set(assets, kWsSmall, "idasset.query.random.ws256");
            end_perf_session("idasset.perf.query_small_session_end");
        }
        if (begin_perf_session("idasset.perf.query_large_session"))
        {
            run_query_working_set(assets, kWsLarge, "idasset.query.random.ws65536");
            end_perf_session("idasset.perf.query_large_session_end");
        }

        // ---- 2. 内存加载（4 KiB / 1 MiB） ----
        if (begin_perf_session("idasset.perf.memory_session"))
        {
            run_memory_load(assets, "idasset.load.memory.4k", kPayload4k, kPayloadSeedSmall, kTailSamplesLoad4k);
            run_memory_load(assets, "idasset.load.memory.1m", kPayload1m, kPayloadSeedLarge, kTailSamplesLoad1m);
            end_perf_session("idasset.perf.memory_session_end");
        }

        // ---- 3. 文件加载（4 KiB / 1 MiB） ----
        const std::string root = TempPath("idasset/perf/files");
        std::vector<std::byte> payload4k(kPayload4k);
        std::vector<std::byte> payload1m(kPayload1m);
        fill_payload(payload4k, kPayloadSeedSmall);
        fill_payload(payload1m, kPayloadSeedLarge);

        bool files_ok = ensure_directory(root);
        if (files_ok)
        {
            files_ok = write_binary_file(root + "/perf_4k.bin", payload4k)
                && write_binary_file(root + "/perf_1m.bin", payload1m);
        }
        Check(files_ok, "idasset.perf.file_fixtures_created",
              "前置：创建 4 KiB 与 1 MiB 文件夹具成功");

        if (files_ok && begin_perf_session("idasset.perf.file_session"))
        {
            const auto mount_result = assets.mount(root);
            Check(static_cast<bool>(mount_result), "idasset.perf.file_mount_ok",
                  "前置：挂载文件夹具根成功");
            if (mount_result)
            {
                run_file_load(assets, "idasset.load.file.4k", "perf_4k.bin", payload4k, kTailSamplesLoad4k);
                run_file_load(assets, "idasset.load.file.1m", "perf_1m.bin", payload1m, kTailSamplesLoad1m);
            }
            end_perf_session("idasset.perf.file_session_end");
        }

        // ---- 成本项未列入指标（未列入不等于 0） ----
        Uncovered("idasset.cost.init_shutdown_not_measured",
                  "成本项本轮未列入指标（未列入不等于 0）：init/shutdown/configure/mount 成本未计时；"
                  "正确性用例覆盖其语义");
        Uncovered("idasset.cost.acquire_clone_not_measured",
                  "成本项本轮未列入指标：acquire/clone/租约析构/clear 未单独计时（加载循环含租约 reset 与 unload，"
                  "但与加载路径混合，不能当作单独读数）");
        Uncovered("idasset.cost.text_validation_not_measured",
                  "成本项本轮未列入指标：性能区只用 Blob（原样字节）测量加载；Text 的严格 UTF-8 校验与去 BOM "
                  "成本未单独计时");
        Uncovered("idasset.cost.cross_module_call_not_isolated",
                  "未把接入额外成本与插件自身成本分开单列：SHARED 形态下查询/加载指标包含跨 DLL 导出调用成本，"
                  "本批没有同轮的纯跨模块调用对照，因此不在报告里拆分一个未经测量的接入成本数字");
        Uncovered("idasset.cost.file_cache_state_uncontrolled",
                  "文件加载测量未隔离 OS 文件缓存状态（重复读同一夹具文件，通常是缓存热路径）；"
                  "冷磁盘读取未测量，也不编造缓存命中率");
    }

    void IdAssetPerformanceNotes() noexcept
    {
        ReportLine("    - 指标口径：`idasset.query.random.ws256/ws65536` 是 5 轮中位每操作 ns；其 `.p95/.p99` 与 "
                   "`idasset.load.*` 的 `.p95/.p99` 是独立采样 pass 的分位数估计（不是 5 轮中位）；"
                   "`idasset.load.*` 主指标是 5 轮中位（完整 load + 视图读取 + 租约 reset + unload 循环）。");
        ReportLine("    - 工作集与固定输入：查询工作集=256/65536 个存活槽（Blob 1 字节）；加载工作集=4 KiB(4096 B)"
                   "/1 MiB(1,048,576 B) 固定种子填充载荷（seed=0x13198A2E03707344 / 0xA4093822299F31D0）；"
                   "随机访问顺序来自固定种子索引序列（len=65536，seed=0x243F6A8885A308D3），不依赖系统随机源。");
        ReportLine("    - 参考值依据：仅随机查询有同轮、相邻、同尺寸的直接数组索引对照（basis=os-baseline，目标倍数 "
                   "1.0，理由：容器查询不应引入额外间接层；对照不含 Manager 分页/边界/世代检查，仅为数量级参照，"
                   "不是硬件下界）；内存/文件加载与尾部分位没有同口径对照，basis 留空 → 报告显示 n/a [-]、"
                   "ungraded 并计入退出码位 1，不编造参考值。");
        ReportLine("    - 稳定性与局限：每项读数只代表本次运行；进程内 5 轮极差 >20% 自动不评级；跨进程 5 连跑资格"
                   "未进入代码自动判定（framework.md §4）。文件加载未隔离 OS 文件缓存；SHARED 形态下指标含跨 DLL "
                   "导出调用成本；插件自身成本与接入额外成本本批未分开单列（见各 [UNCOVERED] 项）。");
    }
} // namespace ID::Bench
