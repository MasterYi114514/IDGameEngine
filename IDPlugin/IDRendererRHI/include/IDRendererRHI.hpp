#pragma once

#include "IDRendererRHICore.hpp"

/**
 *  IDRendererRHI 的聚合入口头。
 *
 *  公开接口尚未编写，由插件作者后续补齐：本头当前只建立插件命名空间 `ID::RendererRHI` 与
 *  包含链的入口位置，不声明任何类型、函数、常量或枚举。插件能力为空，消费者暂时没有可调用的接口。
 *
 *  本头不做全量伞包含：后续的公开子头由插件作者按概念拆分并各自自包含，需要时再逐个包含；
 *  包含本头不等于拿到全部能力。本头当前只包含导出宏与版本宏头 `IDRendererRHICore.hpp`，
 *  因此包含它不需要任何上游插件的 include 路径。
 *
 *  命名与命名空间：公开类型与函数统一放在顶层命名空间 `ID::RendererRHI`（插件短名去掉 `ID`
 *  前缀），细分命名空间仍位于该命名空间内部；类型名前缀与命名特例由插件方案与后续公开头声明。
 */

namespace ID::RendererRHI
{
} // namespace ID::RendererRHI
