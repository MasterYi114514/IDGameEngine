#pragma once

/**
 *  IDRendererRHI 的版本宏与导出宏。
 *
 *  本文件只放"跨模块可见的编译期配置"：不包含任何头文件，也不承载任何类型、函数或常量声明；
 *  需要导出宏 `ID_RENDERERRHI_API` 的公开头各自包含它。`ID_FORCEINLINE` 不来自本文件：
 *  它定义在 `Common/Core/Core.hpp`，需要它的头直接包含 `Core/Core.hpp`。
 *
 *  交付形态与导出宏：
 *  - 当前只以 STATIC 交付（清单 `requirements` 为 `STATIC_ONLY`），构建清单对目标设置
 *    `ID_RENDERERRHI_STATIC`，宏展开为空（静态库不需要导入/导出声明）；
 *  - 静态形态仍按三段式预留导出宏：将来若改为 SHARED，只需在构建清单里为库自身定义
 *    `ID_RENDERERRHI_EXPORTS`，下面的 `dllexport`/`dllimport`（Windows）与
 *    `visibility("default")`（GCC/Clang）分支已经就位，消费者侧无需改代码；
 *  - 形态宏由本插件的构建目标传递，消费者不要自行定义任一形态宏。
 *
 *  版本口径：`ID_RENDERERRHI_VERSION_MAJOR` / `MINOR` / `PATCH` 是本插件的发布号，
 *  `ID_RENDERERRHI_API_VERSION` 是契约兼容性号；破坏性契约变更必须递增接口版本。
 *  当前公开面只有基础配置的四个入口（`init` / `shutdown` / `is_initialized` / `last_error`，
 *  声明在聚合入口头 `IDRendererRHI.hpp`）；RHI 渲染业务接口尚未编写，接口版本 1 仍只是骨架预留值，
 *  业务契约面落地时按实际契约重新核对。
 */

// 插件版本：MAJOR.MINOR.PATCH = 0.1.0
#define ID_RENDERERRHI_VERSION_MAJOR 0
#define ID_RENDERERRHI_VERSION_MINOR 1
#define ID_RENDERERRHI_VERSION_PATCH 0

// 接口版本：契约兼容性，破坏性变更必须递增
#define ID_RENDERERRHI_API_VERSION 1

// 导出宏：静态库形态下为空
#if defined(ID_RENDERERRHI_STATIC)
    #define ID_RENDERERRHI_API
#elif defined(_WIN32)
    #if defined(ID_RENDERERRHI_EXPORTS)
        #define ID_RENDERERRHI_API __declspec(dllexport)
    #else
        #define ID_RENDERERRHI_API __declspec(dllimport)
    #endif
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(ID_RENDERERRHI_EXPORTS)
        #define ID_RENDERERRHI_API __attribute__((visibility("default")))
    #else
        #define ID_RENDERERRHI_API
    #endif
#else
    #define ID_RENDERERRHI_API
#endif
