#include "IDGameWorldECS.hpp"

/**
 *  IDGameWorldECS 的空占位翻译单元。
 *
 *  本插件当前是不含业务实现的骨架，本 TU 只做两件事：
 *  1. 作库目标的锚点翻译单元（插件构建要求每个目标至少有一个源文件）；
 *  2. 让聚合入口头的自包含性在编译期暴露（本文件只包含 `IDGameWorldECS.hpp`）。
 *
 *  渲染依赖组派生宏 `ID_GAMEWORLDECS_ENABLE_IDRENDERERRHI` 与
 *  `ID_GAMEWORLDECS_ENABLE_IDRENDEREROPENGL` 由构建清单以 PRIVATE 定义在本插件的翻译单元上，
 *  当前没有任何代码读取它们；按宏裁剪二进制的逻辑随业务实现一并补齐。
 */

namespace ID::GameWorldECS
{
} // namespace ID::GameWorldECS
