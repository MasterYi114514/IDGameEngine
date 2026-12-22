#pragma once

/**
 *  IDGameWorldECS 的版本宏与导出宏。
 *
 *  本文件只放"跨模块可见的编译期配置"：不包含任何头文件，也不承载类型或函数声明；
 *  IDGameWorldECS 的公开头都先包含它。
 *
 *  交付形态与导出宏：
 *  - 当前以 STATIC 交付（清单 `requirements` 为 `STATIC_ONLY`），构建清单对目标设置
 *    `ID_GAMEWORLDECS_STATIC`，宏展开为空（静态库不需要导入/导出声明）；
 *  - 若将来改为 SHARED，只需在构建清单里为库自身定义 `ID_GAMEWORLDECS_EXPORTS`：下面的
 *    `dllexport`/`dllimport`（Windows）与 `visibility("default")`（GCC/Clang）分支已经就位，
 *    消费者侧无需改代码；
 *  - 形态宏由本插件的构建目标传递（静态宏向消费者传递，导出宏只由构建清单为库自身定义）。
 *    消费者不要自行定义任一形态宏。
 *
 *  渲染依赖组派生宏 `ID_GAMEWORLDECS_ENABLE_IDRENDERERRHI` 与
 *  `ID_GAMEWORLDECS_ENABLE_IDRENDEREROPENGL` 由构建清单以 PRIVATE 方式只定义在本插件的
 *  翻译单元上，取值显式为 `1`（ON）或 `0`（OFF），不向消费者传播；本文件不定义它们，
 *  也不补默认值。
 */

// 插件版本：MAJOR.MINOR.PATCH = 0.1.0
#define ID_GAMEWORLDECS_VERSION_MAJOR 0
#define ID_GAMEWORLDECS_VERSION_MINOR 1
#define ID_GAMEWORLDECS_VERSION_PATCH 0

// 接口版本：契约兼容性，破坏性变更必须递增
#define ID_GAMEWORLDECS_API_VERSION 1

// 导出宏：静态库形态下为空
#if defined(ID_GAMEWORLDECS_STATIC)
    #define ID_GAMEWORLDECS_API
#elif defined(_WIN32)
    #if defined(ID_GAMEWORLDECS_EXPORTS)
        #define ID_GAMEWORLDECS_API __declspec(dllexport)
    #else
        #define ID_GAMEWORLDECS_API __declspec(dllimport)
    #endif
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(ID_GAMEWORLDECS_EXPORTS)
        #define ID_GAMEWORLDECS_API __attribute__((visibility("default")))
    #else
        #define ID_GAMEWORLDECS_API
    #endif
#else
    #define ID_GAMEWORLDECS_API
#endif
