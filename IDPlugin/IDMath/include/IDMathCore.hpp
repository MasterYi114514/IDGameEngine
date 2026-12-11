#pragma once

/**
 *  IDMath 的版本宏与导出宏。
 *
 *  本文件只放"跨模块可见的编译期配置"：不包含任何头文件，也不承载类型或函数声明；IDMath 的公开头都先包含它。
 *  公开接口尚未冻结，本文件当前也不提供插件版本查询函数一类的运行期接口。
 *
 *  交付形态与导出宏：
 *  - 当前以 STATIC 交付（清单 `requirements` 为 `STATIC_ONLY`），构建清单对目标设置 `ID_MATH_STATIC`，
 *    宏展开为空（静态库不需要导入/导出声明）；
 *  - 若将来改为 SHARED，只需在构建清单里为库自身定义 `ID_MATH_EXPORTS`：下面的
 *    `dllexport`/`dllimport`（Windows）与 `visibility("default")`（GCC/Clang）分支已经就位，消费者侧无需改代码；
 *  - 静态形态宏 `ID_MATH_STATIC` 由本插件的构建目标向消费者传递；`ID_MATH_EXPORTS` 只由构建清单为库自身定义。
 *    消费者不要自行定义任一形态宏。
 */

// 插件版本：MAJOR.MINOR.PATCH = 0.1.0
#define ID_MATH_VERSION_MAJOR 0
#define ID_MATH_VERSION_MINOR 1
#define ID_MATH_VERSION_PATCH 0

// 接口版本：契约兼容性，破坏性变更必须递增
#define ID_MATH_API_VERSION 1

// 导出宏：静态库形态下为空
#if defined(ID_MATH_STATIC)
    #define ID_MATH_API
#elif defined(_WIN32)
    #if defined(ID_MATH_EXPORTS)
        #define ID_MATH_API __declspec(dllexport)
    #else
        #define ID_MATH_API __declspec(dllimport)
    #endif
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(ID_MATH_EXPORTS)
        #define ID_MATH_API __attribute__((visibility("default")))
    #else
        #define ID_MATH_API
    #endif
#else
    #define ID_MATH_API
#endif


#include "Core/Core.hpp"