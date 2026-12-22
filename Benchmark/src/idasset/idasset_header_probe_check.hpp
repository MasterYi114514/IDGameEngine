#pragma once

/**
 *  IDAsset 公开头自包含探针的依赖守卫。
 *
 *  用法：`src/idasset/headers/probe_*.cpp` 每个 TU 只包含一个 IDAsset 公开头，随后立即包含本头。
 *  `#pragma once` 之外本头不含任何 include，因此编译通过同时证明：
 *
 *  1. 该公开头单独包含即可编译（自包含），不依赖其它公开头的先包含顺序；
 *  2. 公开头没有把 PRIVATE 上游（IDLog / IDJson）的头或宏带进消费者。
 *
 *  依据（契约）：`plugin_config.json` 中 IDLog / IDJson 是 PRIVATE 依赖，IDAsset 公开头只经
 *  `IDCommonHeaders` 使用 Common 头，不引用上游插件类型。判定用上游头的包含守卫或导出宏：
 *  - IDLog：`ID_LOG_API` 与 `IDLOG_VERSION_MAJOR`（IDLogCore.hpp 在所有分支都会定义它们）
 *  - IDJson：`ID_JSON_API` 与 `ID_JSON_ENABLE_LOG`（IDJsonCore.hpp 在所有分支都会定义它们）
 */

#if defined(ID_LOG_API) || defined(IDLOG_VERSION_MAJOR)
    #error "IDAsset 公开头把 IDLog 头带进了消费者：IDLog 是 PRIVATE 依赖，公开头不得传播其头与宏"
#endif

#if defined(ID_JSON_API) || defined(ID_JSON_ENABLE_LOG)
    #error "IDAsset 公开头把 IDJson 头带进了消费者：IDJson 是 PRIVATE 依赖，公开头不得传播其头与宏"
#endif
