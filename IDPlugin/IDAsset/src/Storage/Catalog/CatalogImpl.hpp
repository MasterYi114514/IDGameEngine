#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "IDAsset/Storage/AssetCatalog.hpp"

/**
 *  IDAsset 内部：目录快照实现（不进公开 include 路径）。
 *
 *  不变量：
 *  1. 快照不可变：`pool`、`entries`、`dependencies` 在建立时一次填好，之后只读；
 *  2. 条目的字符串视图与依赖视图都指向本快照持有的 `pool` 与 `dependencies`，关闭前始终有效；
 *  3. `entries` 按 ID 字节严格升序、互不相同（查找用二分）；每个条目的依赖硬依赖在前、软依赖在后，
 *     每组按 ID 严格升序（与写出字节一致）。
 */

namespace ID::Asset::Detail
{
    struct CatalogImpl
    {
        char*               pool                = nullptr;      // 字符串池（new[]：键、变体、路径、依赖类型键）
        std::size_t         pool_size           = 0;
        CatalogEntry*       entries             = nullptr;      // new[]，按 ID 字节严格升序
        std::uint32_t       entry_count         = 0;
        CatalogDependency*  dependencies        = nullptr;      // new[]，各条目的依赖按条目顺序连续存放
        std::uint32_t       dependency_count    = 0;
    };

    /**
     *  @brief 释放快照（字符串池、条目数组、依赖数组与快照本身）；空指针安全
     */
    void destroy_catalog(CatalogImpl* catalog) noexcept;

    /**
     *  @brief 由已校验且严格有序的条目视图建立快照（复制全部字符串与依赖）
     *  @param entries 条目视图数组；调用方保证 ID 非空、严格升序，依赖数组已按其规则排序
     *  @param count 条目数
     *  @return 成功返回引用计数为 1 的快照；分配失败返回 nullptr
     *  @note 视图里的字符串与依赖只在调用期间被读取，返回值不引用它们
     */
    CatalogImpl* build_catalog_snapshot(const CatalogEntry* entries, std::size_t count) noexcept;
} // namespace ID::Asset::Detail
