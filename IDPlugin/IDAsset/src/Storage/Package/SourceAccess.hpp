#pragma once

#include "IDAsset/Storage/AssetSource.hpp"

/**
 *  IDAsset 内部：AssetSource 私有实现指针的同模块桥（不进公开 include 路径）。
 *
 *  只有同模块的包实现（`AssetPackage.cpp`）用它把引用计数已为 1 的源节点包装成 `AssetSource`；
 *  公开头只声明友元 `Detail::SourceAccess`，不为消费者开放任何把裸指针变成源的入口。
 */

namespace ID::Asset::Detail
{
    struct SourceAccess
    {
        // 接管一个引用计数为 1 的源节点，返回已打开的 AssetSource
        static AssetSource wrap(void* impl) noexcept;

        // 取实现指针（不增减引用）；未打开返回 nullptr
        static void* raw(const AssetSource& source) noexcept;

        // 按包装节点引用计数增减
        static void retain(void* impl) noexcept;
        static void release(void* impl) noexcept;
    };
} // namespace ID::Asset::Detail
