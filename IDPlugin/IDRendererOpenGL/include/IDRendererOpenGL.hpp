#pragma once

#include "IDRendererOpenGLCore.hpp"

/**
 *  IDRendererOpenGL 的聚合入口头。
 *
 *  **公开接口尚未编写**：本插件当前只有可被工具发现、可被构建系统接入的最小空骨架，
 *  下面这个命名空间里没有任何类型、常量或函数声明；OpenGL 渲染的业务接口由插件作者后续补齐。
 *
 *  设计约束：
 *  - 本头只包含本插件的 Core 头（版本宏与导出宏），**不做全量伞包含**；后续业务头按概念拆分，
 *    一个头承载一个职责面，需要哪些就单独包含哪些，包含本头不等于拿到全部能力；
 *  - 窗口创建与 OpenGL 上下文由 `IDWindow` 负责，本插件消费 `IDWindow`，不另接 GLFW；
 *  - 上游 `IDLog` / `IDMath` / `IDWindow` 一律 PRIVATE 链接；后续公开头若使用 `IDMath` 的类型，
 *    消费者须自行依赖并包含 `IDMath`。
 */

namespace ID::RendererOpenGL
{
} // namespace ID::RendererOpenGL
