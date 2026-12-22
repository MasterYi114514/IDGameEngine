#pragma once

/**
 *  IDPhysics 测试域声明（只有该域的函数声明，不含实现）。
 *
 *  被测对象：`IDPlugin/IDPhysics` 的公开契约（插件 0.1.0、`ID_PHYSICS_API_VERSION = 2`；以普通库方式消费，
 *  公开头 + CMake 目标 `IDPhysics`，消费者按上游私有链接合同显式链接 `IDPhysics IDMath`，
 *  不经 `ID` 的生成接线，也不依赖运行期服务槽）。当前交付只有 v2 独立自由积分器与 `WorldPoint` 世界坐标值类型；
 *  `PhysicsWorld` / `PhysicsContext` / 碰撞 / 求解 / CCD / 扩展 SDK 尚未实现，本域不为未实现 API 设占位用例。
 *
 *  覆盖（用例实现复用 `Benchmark/fixtures/physics-public/src/` 的共享定义头，不复制算法）：
 *  - 正确性：公开常量与值类型、64 位句柄身份与按值代理、三池视图列与活跃前缀、`solver_view`、休眠与唤醒、
 *    力/力矩/冲量/运动学、600 与 10,000 步数值判据（`1e-5` / `1e-3`）、非法输入保持状态、两管理器隔离、
 *    固定种子 100 万次身份/跨池参考模型、`WorldPoint` 坐标（114 条）、P00 列交换与跨管理器补充回归；
 *  - 性能：v2 独立自由积分器**无接触**基线的 11 项原始计时（`physics.*`），全部无参考值 →
 *    `basis` 留空、报告显示 `n/a [-]`、`ungraded` 并计入退出码位 1；10 项 `baseline.*_setup` 断言是
 *    性能区的 `Check`，与 11 项计时分开计数。它们不代表世界步进、接入成本或游戏性能。
 *
 *  实现入口：`src/physics/physics_domain.hpp`（定义头，由注册方主入口包含；域内尚无 `.cpp`，
 *  在 T260/T261 交接前不触碰共享 `src/main.cpp`、`Benchmark/CMakeLists.txt`、`report.txt`）。
 */

namespace ID::Bench
{
    /// @brief IDPhysics 域正确性入口：既有 331 条 v2 公开回归 + P00 补充回归，全部经 `Check` 记录
    void PhysicsCorrectnessTest() noexcept;

    /// @brief IDPhysics 域性能入口：旧自由积分器无接触基线的 10 项 setup 断言与 11 项原始计时指标（不评级）
    void PhysicsPerformanceTest() noexcept;

    /// @brief 性能区的统计口径、计时源、无参考值的理由与覆盖局限说明（在指标表之后输出，不混入指标行）
    void PhysicsPerformanceNotes() noexcept;
} // namespace ID::Bench
