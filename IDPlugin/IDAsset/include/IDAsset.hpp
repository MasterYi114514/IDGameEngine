#pragma once

/**
 *  IDAsset 的聚合入口头。
 *
 *  当前只做一件事：包含本插件的 Core 头（版本宏与导出宏）并声明 `ID::Asset` 命名空间。
 *
 *  公开接口尚未编写，由插件作者后续补齐；补齐时按概念拆分成独立公开头，本文件只保留
 *  聚合入口职责（生命周期函数与必要的版本/错误查询），不做全量伞包含。
 */

#include "IDAssetCore.hpp"

namespace ID::Asset
{
} // namespace ID::Asset
