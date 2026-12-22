#pragma once

/**
 *  IDRendererOpenGL 的版本宏与导出宏。
 *
 *  本文件只放"跨模块可见的编译期配置"：不包含任何头文件，也不承载类型或函数声明；
 *  IDRendererOpenGL 的公开头都先包含它。本插件的渲染业务接口尚未编写，公开头当前只提供
 *  基础配置的生命周期入口。
 *
 *  交付形态与导出宏：
 *  - 固定以 STATIC 交付（清单 `requirements` 为 `STATIC_ONLY`），构建清单对目标设置
 *    `ID_RENDEREROPENGL_STATIC`，宏展开为空（静态库不需要导入/导出声明）；
 *  - 三段式导出宏已按静态 / 导出 / 导入三段预留：若将来改为 SHARED，只需在构建清单里只为库自身定义
 *    `ID_RENDEREROPENGL_EXPORTS`，下面的 `dllexport`/`dllimport`（Windows）与
 *    `visibility("default")`（GCC/Clang）分支已经就位，消费者侧无需改代码；
 *  - 静态形态宏 `ID_RENDEREROPENGL_STATIC` 由本插件的构建目标向消费者传递，
 *    `ID_RENDEREROPENGL_EXPORTS` 只由构建清单为库自身定义；消费者不要自行定义任一形态宏。
 */

// 插件版本：MAJOR.MINOR.PATCH = 0.1.0
#define ID_RENDEREROPENGL_VERSION_MAJOR 0
#define ID_RENDEREROPENGL_VERSION_MINOR 1
#define ID_RENDEREROPENGL_VERSION_PATCH 0

// 接口版本：契约兼容性，破坏性变更必须递增
#define ID_RENDEREROPENGL_API_VERSION 1

// 导出宏：静态库形态下为空
#if defined(ID_RENDEREROPENGL_STATIC)
    #define ID_RENDEREROPENGL_API
#elif defined(_WIN32)
    #if defined(ID_RENDEREROPENGL_EXPORTS)
        #define ID_RENDEREROPENGL_API __declspec(dllexport)
    #else
        #define ID_RENDEREROPENGL_API __declspec(dllimport)
    #endif
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(ID_RENDEREROPENGL_EXPORTS)
        #define ID_RENDEREROPENGL_API __attribute__((visibility("default")))
    #else
        #define ID_RENDEREROPENGL_API
    #endif
#else
    #define ID_RENDEREROPENGL_API
#endif
