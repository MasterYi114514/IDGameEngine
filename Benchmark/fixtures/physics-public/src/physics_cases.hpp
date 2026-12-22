#pragma once

#include <cstddef>
#include <string>

/**
 *  物理公开头消费夹具的可复用用例层（声明 + 宿主通道）。
 *
 *  约束：
 *  - 只包含 `IDPhysics.hpp`（及其 `IDPhysics/World/WorldPoint.hpp`）与标准库：不包含任何 IDPhysics 私有头、
 *    不手写上游形态宏；链接由构建层显式提供 `IDPhysics` 与 `IDMath`（公开头使用 IDMath 类型而上游为 PRIVATE 链接）。
 *  - 用例算法不打印、不写报告、不依赖 Benchmark 公共设施：全部结果经 `CheckSink` 交回宿主。
 *    快速夹具 `main.cpp` 与正式物理域 `Benchmark/src/physics/physics_domain.hpp` 包含同一份实现头
 *    `physics_cases_impl.hpp` / `world_point_cases_impl.hpp`，不复制测试算法。
 *  - 用例只用 v2 公开契约的真源（公开头与消费者 README）与独立数值 oracle；
 *    未实现的 API（世界、碰撞、求解、CCD 等）不设占位、不造绿色断言。
 */

namespace PhysicsPublic
{
    /**
     *  @brief 一条原始基线样本（无参考值、不评级）
     *  @note 由用例层的 `measure_item` 产出：`median_ns` 是整轮计时样本的中位数，
     *        每单位耗时 = `median_ns / unit_count`；宿主要么打印（快速夹具），要么转成官方指标（正式域）。
     *        三个字符指针只在回调期间有效，宿主不得保存指针本身。
     */
    struct BaselineSample
    {
        const char* name        = nullptr;      // 指标名，例如 physics.free_integrator.step
        const char* workload    = nullptr;      // 固定输入与规模描述
        const char* unit        = nullptr;      // 每单位名称，例如 body-step
        int         rounds      = 0;            // 计时轮数（预热轮不计入）
        double      unit_count  = 0.0;          // 每轮的工作量单位数
        double      median_ns   = 0.0;          // 每轮整段耗时中位数（ns）
        double      minimum_ns  = 0.0;          // 每轮整段耗时最小值（ns）
        double      maximum_ns  = 0.0;          // 每轮整段耗时最大值（ns）
        double      checksum    = 0.0;          // 各轮返回值累加（防优化，可观察输出）
    };

    /**
     *  @brief 宿主提供的通道
     *  @note `baseline` 为空时退回 `note` 输出规范文本行（不静默丢样本）；
     *        `now_ns` 为空时用例层用 `std::chrono::steady_clock`，非空时用它取单调纳秒时间戳（正式域传入公共计时源）。
     */
    struct CheckSink
    {
        void*   user    = nullptr;
        void (*report)(void* user, bool ok, const char* name, const char* detail) = nullptr;
        void (*note)(void* user, const char* line)                                = nullptr;
        void (*baseline)(void* user, const BaselineSample& sample)               = nullptr;
        double (*now_ns)(void* user)                                             = nullptr;
    };

    void report_check(CheckSink& sink, bool ok, const char* name, const char* detail) noexcept;
    void report_note(CheckSink& sink, const char* line) noexcept;
    void report_baseline(CheckSink& sink, const BaselineSample& sample) noexcept;

    /// @brief 基线样本的规范文本行（`timing: ... | grading=none`）；快速夹具与退回路径共用同一格式
    std::string format_baseline_line(const BaselineSample& sample);

    /// @brief 正确性与语义回归：值类型与公开常量、身份与代理、视图与批写、solver_view 与休眠、
    ///        力/冲量/积分、运动学、长步数值判据（1e-5 / 1e-3）、非法输入保持状态、两管理器隔离、
    ///        固定种子百万次身份/跨池参考模型、P00 列交换与跨管理器补充回归
    void run_correctness(CheckSink& sink);

    /// @brief 旧（自由）积分器无接触基线的原始工作量与耗时：只给计数、工作量与耗时，不给预算等级
    void run_baseline(CheckSink& sink);
} // namespace PhysicsPublic
