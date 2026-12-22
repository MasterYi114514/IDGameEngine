#pragma once

/**
 *  IDAsset 的版本宏与导出宏。
 *
 *  本文件只放"跨模块可见的编译期配置"：不包含任何头文件，也不承载类型、函数或常量声明；
 *  IDAsset 的公开头都先包含它。
 *
 *  交付形态与导出宏：
 *  - 清单 `requirements` 为空，静态/动态形态均可被项目选择、默认 `STATIC`；静态形态下构建清单对目标设置
 *    `ID_ASSET_STATIC`，`ID_ASSET_API` 展开为空（静态库不需要导入/导出声明）；
 *  - 若以 `SHARED` 交付，只需在构建清单里为库自身定义 `ID_ASSET_EXPORTS`：下面的
 *    `dllexport`/`dllimport`（Windows）与 `visibility("default")`（GCC/Clang）分支已经就位，
 *    消费者侧无需改代码；
 *  - 形态宏由本插件的构建目标传递或由构建清单定义，消费者不要自行定义 `ID_ASSET_STATIC` / `ID_ASSET_EXPORTS`。
 */

// 插件版本：MAJOR.MINOR.PATCH = 0.1.0
#define ID_ASSET_VERSION_MAJOR 0
#define ID_ASSET_VERSION_MINOR 1
#define ID_ASSET_VERSION_PATCH 0

// 接口版本：契约兼容性，破坏性变更必须递增
// 1：公开接口尚未编写，先以 1 作为首个接口版本号；公开命名空间 `ID::Asset` 的公开面尚未冻结。
#define ID_ASSET_API_VERSION 1

// 导出宏：静态库形态下为空
#if defined(ID_ASSET_STATIC)
    #define ID_ASSET_API
#elif defined(_WIN32)
    #if defined(ID_ASSET_EXPORTS)
        #define ID_ASSET_API __declspec(dllexport)
    #else
        #define ID_ASSET_API __declspec(dllimport)
    #endif
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(ID_ASSET_EXPORTS)
        #define ID_ASSET_API __attribute__((visibility("default")))
    #else
        #define ID_ASSET_API
    #endif
#else
    #define ID_ASSET_API
#endif
