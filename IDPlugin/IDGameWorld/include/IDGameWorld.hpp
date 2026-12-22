#pragma once

/**
 *  IDGameWorld 的聚合入口头。
 *
 *  本插件当前只交付可被发现的空骨架：**公开接口尚未编写**，由插件作者后续补齐（业务类型、函数与
 *  生命周期入口都将由作者按插件方案新增，并在那时决定是否由本头聚合）。
 *
 *  本文件当前只做两件事：
 *  - 包含本插件自己的 `IDGameWorldCore.hpp`（版本宏与导出宏）；
 *  - 声明空的 `namespace ID::GameWorld`，作为公开命名空间的占位。
 *
 *  这里**不做全量伞包含**：不列任何业务公开头，也不包含 Common 头或任何上游插件的头。
 *  包含本文件不等于拿到任何能力，消费者不要假设包含本文件就已经带来某个模块。
 */

#include "IDGameWorldCore.hpp"

namespace ID::GameWorld
{
} // namespace ID::GameWorld
