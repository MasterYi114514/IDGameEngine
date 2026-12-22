/**
 *  IDRendererRHI 的空占位翻译单元。
 *
 *  本插件当前没有实现，本 TU 只做两件事：
 *  1. 作为库目标的锚点翻译单元（插件构建要求每个目标至少有一个源文件）；
 *  2. 包含本插件的聚合入口头，使该头的自包含性在编译期暴露。
 *
 *  不写任何业务逻辑；日志器与实现文件由插件作者按 `skills/log-style/SKILL.md` 与
 *  `skills/id-plugin/SKILL.md` 后续补齐。
 */

#include "IDRendererRHI.hpp"

namespace ID::RendererRHI
{
} // namespace ID::RendererRHI
