#pragma once

/**
 *  IDPhysics 的聚合入口头。
 *
 *  当前只做两件事：包含本插件的 `IDPhysicsCore.hpp`，并声明公开命名空间 `ID::Physics`。
 *  **公开接口尚未编写**，由插件作者后续补齐；届时各概念层的公开头在此按依赖顺序列出，
 *  本头不做全量伞包含。
 *
 *  聚合入口头承担插件生命周期函数与必要的版本/错误查询（如后续需要）；包含本头不等于
 *  拿到全部模块，需要某个概念层时包含它自己的头。
 */

#include "IDPhysicsCore.hpp"

namespace ID::Physics
{
} // namespace ID::Physics
