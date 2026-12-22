#pragma once

/**
 *  IDGameWorld 的版本宏与导出宏。
 *
 *  本文件只放"跨模块可见的编译期配置"：不包含任何头文件，也不承载类型或函数声明；IDGameWorld 的公开头都先包含它。
 *  公开面当前只有聚合入口头的四个生命周期入口（`init` / `shutdown` / `is_initialized` / `last_error`），
 *  游戏世界业务接口尚未编写、由插件作者按插件方案后续补齐；此后任何公开面变更递增接口版本。
 *  本文件不提供插件版本查询一类的运行期接口。
 *
 *  交付形态与导出宏：
 *  - 当前以 STATIC 交付（清单 `requirements` 为 `STATIC_ONLY`），构建清单对目标设置 `ID_GAMEWORLD_STATIC`，
 *    宏展开为空（静态库不需要导入/导出声明）；
 *  - 若将来改为 SHARED，只需在构建清单里为库自身定义 `ID_GAMEWORLD_EXPORTS`：下面的
 *    `dllexport`/`dllimport`（Windows）与 `visibility("default")`（GCC/Clang）分支已经就位，消费者侧无需改代码；
 *  - 静态形态宏 `ID_GAMEWORLD_STATIC` 由本插件的构建目标向消费者传递；`ID_GAMEWORLD_EXPORTS` 只由构建清单为
 *    库自身定义。消费者不要自行定义任一形态宏。
 *
 *  渲染依赖组派生的开关与宏：构建清单声明 CMake 选项变量 `IDGAMEWORLD_ENABLE_IDRENDERERRHI` 与
 *  `IDGAMEWORLD_ENABLE_IDRENDEREROPENGL`，并把对应的编译宏 `ID_GAMEWORLD_ENABLE_IDRENDERERRHI` 与
 *  `ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL` 以 PRIVATE 方式只定义在本插件自己的翻译单元上，取值显式为 `1`（ON）
 *  或 `0`（OFF）。它们不在本文件声明、也不向消费者传播；本插件的翻译单元当前尚不读取这两个宏
 *  （业务实现尚未编写）。
 */

// 插件版本：MAJOR.MINOR.PATCH = 0.1.0
#define ID_GAMEWORLD_VERSION_MAJOR 0
#define ID_GAMEWORLD_VERSION_MINOR 1
#define ID_GAMEWORLD_VERSION_PATCH 0

// 接口版本：契约兼容性，破坏性变更必须递增
// 1：接口版本初值（公开面只有四个生命周期入口，业务公开面尚未编写）；任何公开面变更都从本值递增。
#define ID_GAMEWORLD_API_VERSION 1

// 导出宏：静态库形态下为空
#if defined(ID_GAMEWORLD_STATIC)
    #define ID_GAMEWORLD_API
#elif defined(_WIN32)
    #if defined(ID_GAMEWORLD_EXPORTS)
        #define ID_GAMEWORLD_API __declspec(dllexport)
    #else
        #define ID_GAMEWORLD_API __declspec(dllimport)
    #endif
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(ID_GAMEWORLD_EXPORTS)
        #define ID_GAMEWORLD_API __attribute__((visibility("default")))
    #else
        #define ID_GAMEWORLD_API
    #endif
#else
    #define ID_GAMEWORLD_API
#endif
