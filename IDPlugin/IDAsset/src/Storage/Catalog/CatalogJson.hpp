#pragma once

#include <cstddef>
#include <span>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Storage/AssetCatalog.hpp"
#include "Storage/Catalog/CatalogImpl.hpp"

/**
 *  IDAsset 内部：`catalog.json` 的 IDJson 构建与严格解析（不进公开 include 路径）。
 *
 *  - 写出：字段顺序固定、条目按 ID 字节升序、依赖硬在前软在后各自按 ID 升序去重（硬覆盖软）、
 *    无时间戳与随机量；UTF-8 文本全部由 IDJson 的 JsonBuilder 转义与序列化；
 *  - 读回：严格 RFC 8259 解析（IDJson），根对象只允许 `catalog_version` 与 `entries`，每个条目必须给出
 *    全部九个字段，重复 ID、重复依赖、未排序条目/依赖、非法键/路径/修订与不一致的 tombstone 一律拒绝。
 */

namespace ID::Asset::Detail
{
    /**
     *  @brief 把记录写成规范 `catalog.json` 文本（`new[]` 分配，调用方 `delete[]`）
     *  @param records 条目记录数组；ID 必须非空且互不相同，顺序不限
     *  @param out_text 成功时写入文本缓冲（UTF-8，不含结尾 NUL）
     *  @param out_size 成功时写入字节数
     *  @return 成功返回 None；记录非法/重复 ID 返回 InvalidData；分配失败返回 OutOfBudget
     */
    AssetError build_catalog_json(std::span<const CatalogRecord> records, char*& out_text,
        std::size_t& out_size) noexcept;

    /**
     *  @brief 严格解析 `catalog.json` 字节并建立快照
     *  @param bytes 目录文件的完整字节
     *  @param out_impl 成功时写入快照（调用方负责 destroy_catalog）；失败时不改写
     *  @return 成功返回 None；JSON/字段/顺序/路径非法返回 InvalidData；分配失败返回 OutOfBudget
     */
    AssetError parse_catalog_snapshot(std::span<const std::byte> bytes, CatalogImpl*& out_impl) noexcept;
} // namespace ID::Asset::Detail
