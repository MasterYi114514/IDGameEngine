#pragma once

#include "physics_cases.hpp"

/**
 *  WorldPoint（设计 §5.1 世界坐标值类型）公开头消费用例。
 *
 *  - 用例实现与定义同目录 `world_point_cases_impl.hpp`（定义头，随 `physics_cases_impl.hpp` 同 TU 包含）：
 *    直接包含公开概念头 `IDPhysics/World/WorldPoint.hpp`
 *    与必要标准库头 `<cmath>`、`<cstdint>`、`<cstdio>`、`<limits>`、`<string>`（不经过 `IDPhysics.hpp`
 *    的伞包含、不包含任何私有头）；本头只声明入口，携带 `CheckSink`。
 *  - 结果经 `CheckSink` 交回宿主，与其它用例共用 `run_correctness` 入口；不改变已归档的 v2 自由积分器基线断言。
 */

namespace PhysicsPublic
{
    // 世界点坐标运算（格长校验、规范化、受检差、逐对平移、精度边界与极值）
    void run_world_point_cases(CheckSink& sink);
} // namespace PhysicsPublic
