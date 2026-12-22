#include "physics_cases.hpp"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>

#include "physics_cases_impl.hpp"
#include "world_point_cases_impl.hpp"

/**
 *  IDPhysics 公开头消费夹具入口（CTest 快速消费验证，不是另一个官方 Benchmark）。
 *
 *  本文件是快速夹具的唯一 TU，直接包含共享用例层的两份定义头（`physics_cases_impl.hpp` /
 *  `world_point_cases_impl.hpp`）：用例算法与正式物理域 `Benchmark/src/physics/physics_domain.hpp` 共用同一份，
 *  本文件只做宿主（CLI、打印、退出码），不复制任何算法。
 *
 *  用途：
 *  - 证明只用 IDPhysics / IDMath 公开头即可独立编译与链接（不借私有 include、不手写上游宏）；
 *  - `--correctness`：v2 自由积分器契约与数值判据（1e-5 / 1e-3）、固定种子百万次参考模型；
 *  - `--baseline`：旧积分器无接触基线的原始工作量与耗时，只报计数与时间，不给预算等级。
 *
 *  参数：
 *  - 无参数：先跑 correctness 再跑 baseline；
 *  - `--correctness`：只跑正确性套件；
 *  - `--baseline`：只跑基线计时套件。
 *
 *  退出码：0 = 全部检查通过；1 = 存在断言失败；2 = 参数用法错误。
 *  输出全部写标准输出（本夹具不写 Benchmark 官方报告）。
 */

namespace
{
    struct Harness
    {
        std::size_t passed = 0;
        std::size_t failed = 0;
    };

    void harness_report(void* user, bool ok, const char* name, const char* detail)
    {
        Harness* harness = static_cast<Harness*>(user);
        if (ok)
        {
            ++harness->passed;
        }
        else
        {
            ++harness->failed;
        }
        std::printf("  [%s] %-52s %s\n", ok ? "PASS" : "FAIL", name == nullptr ? "" : name,
                    detail == nullptr ? "" : detail);
    }

    void harness_note(void* user, const char* line)
    {
        (void)user;
        std::printf("  %s\n", line == nullptr ? "" : line);
    }

    // 结构化基线样本 → 夹具的规范 `timing:` 文本行（与既有归档输出同格式，不评级）
    void harness_baseline(void* user, const PhysicsPublic::BaselineSample& sample)
    {
        Harness* harness = static_cast<Harness*>(user);
        (void)harness;
        const std::string line = PhysicsPublic::format_baseline_line(sample);
        std::printf("  %s\n", line.c_str());
    }

    void print_usage()
    {
        std::printf("usage: physics-public [--correctness] [--baseline]\n");
        std::printf("  no argument runs both; exit 0 = all checks passed, 1 = check failed, 2 = usage error\n");
    }
} // namespace

int main(int argc, char** argv)
{
    bool run_correctness = false;
    bool run_baseline = false;
    bool saw_argument = false;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--correctness") == 0)
        {
            run_correctness = true;
            saw_argument = true;
        }
        else if (std::strcmp(argv[i], "--baseline") == 0)
        {
            run_baseline = true;
            saw_argument = true;
        }
        else
        {
            print_usage();
            return 2;
        }
    }
    if (!saw_argument)
    {
        run_correctness = true;
        run_baseline = true;
    }

    Harness harness{};
    PhysicsPublic::CheckSink sink{ &harness, &harness_report, &harness_note, &harness_baseline, nullptr };

    std::printf("physics-public fixture: public headers only (IDPhysics.hpp + IDMath), no private include\n");
    if (run_correctness)
    {
        std::printf("== correctness (v2 free integrator contract) ==\n");
        PhysicsPublic::run_correctness(sink);
    }
    if (run_baseline)
    {
        std::printf("== baseline (raw workload and timing, no grading) ==\n");
        PhysicsPublic::run_baseline(sink);
    }
    std::printf("summary: %llu passed / %llu failed\n",
                static_cast<unsigned long long>(harness.passed), static_cast<unsigned long long>(harness.failed));
    return harness.failed == 0 ? 0 : 1;
}
