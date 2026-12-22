#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "benchmark_physics.hpp"
#include "benchmark_support.hpp"

// 共享用例层的定义头随夹具放置（`Benchmark/fixtures/physics-public/src/`），快速夹具的 `main.cpp`
// 与正式域的注册 TU 各自包含同一份头一次：不复制测试算法，也不把含 `main` 的夹具 TU 加进主 `src` GLOB。
#include "../../fixtures/physics-public/src/physics_cases_impl.hpp"
#include "../../fixtures/physics-public/src/world_point_cases_impl.hpp"

/**
 *  IDPhysics 测试域的声明与实现（定义头）。
 *
 *  形态与接入：
 *  - 声明在 `include/benchmark_physics.hpp`；本头提供 `PhysicsCorrectnessTest` /
 *    `PhysicsPerformanceTest` / `PhysicsPerformanceNotes` 的定义，做的是薄适配：
 *    `CheckSink` 的 check/note/baseline/now_ns 分别转发到公共 `Check` / `ReportLine` / `RecordMetric` / `NowNs`；
 *    全部用例算法来自共享定义头 `fixtures/physics-public/src/physics_cases_impl.hpp`（含 `run_world_point_cases`）。
 *  - 本头是**定义头**（含非 inline 外部定义），同一可执行文件只允许一个 TU 包含：
 *    由主入口 `src/main.cpp` 包含后加一行
 *    `ID::Bench::Run("IDPhysics", ID::Bench::PhysicsCorrectnessTest, ID::Bench::PhysicsPerformanceTest,
 *    ID::Bench::PhysicsPerformanceNotes);`。在 `Benchmark/src/physics/` 下不要新增同名定义 `.cpp`
 *    （`CMakeLists.txt` 的 `src` GLOB 是活的，会在 T260 正在构建的旧 Benchmark 上要求尚未链接的
 *    `IDPhysics` 头与符号）。接线前没有任何 TU 包含本头，因此本批预备改动不会编入旧 Benchmark。
 *  - 正式接线（T260/T261 交接后由主 Agent 串行调度）还需要：`Benchmark/CMakeLists.txt` 给 `Benchmark`
 *    增链 `IDPhysics`（并保留 `IDMath`）、`benchmark.hpp` 聚合 `benchmark_physics.hpp`（声明）、
 *    报告头 `src/support/benchmark_support.cpp` 的 `config`/`unverified` 行补物理域条目，
 *    `skills/benchmark/references/framework.md` 域登记表补一行。
 *  - 性能指标口径：11 项原始基线**无参考值**（`basis` 留空）→ 报告依据列 `n/a [-]`、`grade=ungraded`，
 *    退出码位 1（值 2）被置位。退出码 2 只说明存在 `ungraded` 指标，**不是**正确性失败：
 *    正确性结果读 `## IDPhysics — Correctness` 的 `result:` 行（0 failed）。
 */

namespace ID::Bench
{
    namespace DetailPhysics
    {
        // CheckSink 的四个通道：只转发到公共设施，不在用例层做判定或格式化输出
        inline void sink_report(void* user, bool ok, const char* name, const char* detail)
        {
            (void)user;
            ID::Bench::Check(ok, name != nullptr ? std::string_view{ name } : std::string_view{},
                             detail != nullptr ? std::string_view{ detail } : std::string_view{});
        }

        inline void sink_note(void* user, const char* line)
        {
            (void)user;
            std::string text = "  ";
            if (line != nullptr)
            {
                text += line;
            }
            ID::Bench::ReportLine(text);
        }

        // 原始基线样本 → 官方指标：每单位耗时 = median_ns / unit_count；无参考值 → ungraded
        inline void sink_baseline(void* user, const PhysicsPublic::BaselineSample& sample)
        {
            (void)user;
            const char* name = sample.name != nullptr ? sample.name : "";
            const char* workload = sample.workload != nullptr ? sample.workload : "";
            const char* unit = sample.unit != nullptr ? sample.unit : "";
            const double per_unit_ns = sample.unit_count > 0.0 ? sample.median_ns / sample.unit_count : 0.0;

            std::string note = "workload=" + std::string{ workload };
            note += "；每 " + std::string{ unit } + " 中位耗时=" + FormatDouble(per_unit_ns, 3) + " ns";
            note += "（= 每轮整段 median_ns " + FormatDouble(sample.median_ns, 0) + " / 单位数 "
                + FormatDouble(sample.unit_count, 0) + "）";
            note += "；rounds=" + std::to_string(sample.rounds);
            note += " min/max=" + FormatDouble(sample.minimum_ns, 0) + "/" + FormatDouble(sample.maximum_ns, 0) + " ns";
            note += "；checksum=" + FormatDouble(sample.checksum, 0);
            note += "；v2 独立自由积分器无接触基线（原始计时，无参考值 basis 留空 → ungraded），不代表世界步进、接入成本或游戏性能";

            ID::Bench::RecordMetric({
                .name         = std::string_view{ name },
                .actual_ns    = per_unit_ns,
                .reference_ns = 0.0,
                .basis        = std::string_view{},
                .note         = std::string_view{ note }});
        }

        // 正式域用公共计时源（报告头 timer 行），不用夹具自带的 steady_clock
        inline double sink_now_ns(void* user)
        {
            (void)user;
            return ID::Bench::NowNs();
        }

        inline PhysicsPublic::CheckSink make_sink() noexcept
        {
            PhysicsPublic::CheckSink sink;
            sink.user = nullptr;
            sink.report = &sink_report;
            sink.note = &sink_note;
            sink.baseline = &sink_baseline;
            sink.now_ns = &sink_now_ns;
            return sink;
        }
    } // namespace DetailPhysics

    void PhysicsCorrectnessTest() noexcept
    {
        ReportLine("  config (IDPhysics): 被测对象 = IDPlugin/IDPhysics 公开头（插件 0.1.0，ID_PHYSICS_API_VERSION=2；"
                   "普通库消费，消费者显式链接 IDPhysics IDMath）；只有 v2 独立自由积分器与 WorldPoint，"
                   "PhysicsWorld/碰撞/求解/CCD/扩展 SDK 尚未实现，不设占位用例");
        ReportLine("  config (IDPhysics): 用例源 = 共享定义头 fixtures/physics-public/src/physics_cases_impl.hpp 与 "
                   "world_point_cases_impl.hpp（与快速夹具同一份，不复制算法）；CheckSink 转发到公共 Check，"
                   "覆盖 = 旧积分器/身份/代理/视图/休眠/力与冲量/运动学/长步数值/非法输入/两管理器隔离/百万次参考模型"
                   " + WorldPoint 坐标 + P00 列交换与跨管理器补充回归");
        PhysicsPublic::CheckSink sink = DetailPhysics::make_sink();
        PhysicsPublic::run_correctness(sink);
    }

    void PhysicsPerformanceTest() noexcept
    {
        ReportLine("  config (IDPhysics perf): 旧自由积分器无接触基线 11 项原始计时（bodies=10000、dt=1/60、"
                   "steps=200/轮等逐项见各指标 note 的 workload）+ 10 项 baseline.*_setup 断言；"
                   "setup 计数与计时分开，本区 setup 也是 Check");
        PhysicsPublic::CheckSink sink = DetailPhysics::make_sink();
        PhysicsPublic::run_baseline(sink);
    }

    void PhysicsPerformanceNotes() noexcept
    {
        ReportLine("    - 指标口径：11 项 `physics.*` 是 v2 独立自由积分器**无接触**基线的每单位中位耗时"
                   "（`median_ns / unit_count`，单位名见 note；`physics.identity.create/destroy/sleep.batch/"
                   "wake.batch/kinematic.*/body.get_pose/view.*` 以每秒或每 body/body-step 计）；"
                   "每项 1 轮预热（不计时）+ 固定 5 轮计时，报中位数，min/max 与 checksum 写进 note；"
                   "计时区间含工作负载与每轮一次结果读取（防优化 checksum），不含 reset 与预热。");
        ReportLine("    - 计时源：经 `ID::Bench::NowNs()`（报告头 timer 行的公共计时源）取样，与快速夹具自带的 "
                   "`std::chrono::steady_clock` 不同源；本域读数只与本域同配置、同轮读数可比。");
        ReportLine("    - 参考值依据：全部 11 项均无同轮、同口径对照实现，`basis` 留空 → 报告依据列 `n/a [-]`、"
                   "比值 `n/a`、等级 `ungraded` 并计入退出码位 1（值 2）；不编造参考值，也不把 `budget` 借给"
                   "没有场景假设的操作。退出码 2 不是正确性失败：正确性结果读 `## IDPhysics — Correctness` 的 "
                   "`result:` 行，评级读本区指标表与 SUMMARY。");
        ReportLine("    - 与设计 §16 的差别：这些读数只是旧积分器的事前基线，不是 OW60 / Action120 / Dense60 / "
                   "Idle-Streaming / Replay60 整帧负载，不含碰撞、求解、CCD、查询、事件、模块或接入成本；"
                   "世界尚未实现，整帧门禁未取证，不能据本域读数推出世界步进性能。");
        ReportLine("    - 稳定性与局限：一次运行的读数只代表本次运行；进程内 5 轮极差 >20% 的项同样是 ungraded；"
                   "跨进程 5 连跑资格未进入代码自动判定（framework.md §4）；未列出的编译器/架构/平台（Linux、x86 32 位）"
                   "未验证；独立夹具与正式域共用用例源但构建身份不同，读数不互换。");
    }
} // namespace ID::Bench
