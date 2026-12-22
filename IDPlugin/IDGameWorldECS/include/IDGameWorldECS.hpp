#pragma once

/**
 *  IDGameWorldECS 的聚合入口头。
 *
 *  公开接口尚未编写，由插件作者后续补齐：本头当前只包含 `IDGameWorldECSCore.hpp` 并声明空的
 *  `ID::GameWorldECS` 命名空间，不提供任何类型、函数、常量或版本查询函数。
 *
 *  这里不做全量伞包含：聚合入口只承担插件生命周期函数与必要的版本/错误查询的位置，
 *  后续新增的业务公开头由需要它们的消费者自行包含，不因"入口头"把全部模块拉进来。
 */

#include "IDGameWorldECSCore.hpp"

namespace ID::GameWorldECS
{
} // namespace ID::GameWorldECS
