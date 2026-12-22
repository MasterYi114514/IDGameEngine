#pragma once

/**
 *  IDPhysics 的版本宏与导出宏。
 *
 *  本文件只放"跨模块可见的编译期配置"：不包含任何头文件，也不承载类型或函数声明。
 *  本插件的公开头需要导出宏时各自包含它，不靠聚合入口头间接获得。
 *  当前公开接口尚未编写，本文件此刻只有版本宏与导出宏，命名空间 `ID::Physics` 为空。
 *
 *  交付形态与导出宏：
 *  - 清单 `requirements` 为空：静态与动态两种形态均可、默认静态。静态形态下构建清单对目标设置
 *    `ID_PHYSICS_STATIC`，宏展开为空（静态库不需要导入/导出声明）；
 *  - 若以 SHARED 交付，只需在构建清单里为库自身定义 `ID_PHYSICS_EXPORTS`：下面的
 *    `dllexport`/`dllimport`（Windows）与 `visibility("default")`（GCC/Clang）分支已经就位，
 *    消费者侧无需改代码；
 *  - 形态宏由本插件的构建目标向消费者传递，消费者不要自行定义任一形态宏。
 */

// 插件版本：MAJOR.MINOR.PATCH = 0.1.0
#define ID_PHYSICS_VERSION_MAJOR 0
#define ID_PHYSICS_VERSION_MINOR 1
#define ID_PHYSICS_VERSION_PATCH 0

// 接口版本：契约兼容性，破坏性变更必须递增
// 1：接口版本初值（当前无公开接口；首个公开面落地时按契约递增）
#define ID_PHYSICS_API_VERSION 1

// 导出宏：静态库形态下为空
#if defined(ID_PHYSICS_STATIC)
    #define ID_PHYSICS_API
#elif defined(_WIN32)
    #if defined(ID_PHYSICS_EXPORTS)
        #define ID_PHYSICS_API __declspec(dllexport)
    #else
        #define ID_PHYSICS_API __declspec(dllimport)
    #endif
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(ID_PHYSICS_EXPORTS)
        #define ID_PHYSICS_API __attribute__((visibility("default")))
    #else
        #define ID_PHYSICS_API
    #endif
#else
    #define ID_PHYSICS_API
#endif
