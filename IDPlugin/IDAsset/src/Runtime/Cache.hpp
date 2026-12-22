#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "IDAsset/Runtime/LoadOptions.hpp"

/**
 *  IDAsset 内部：文件来源加载的缓存条目表（不进公开 include 路径）。
 *
 *  缓存键 = (解析后的绝对路径, TypeKey, LayoutKey, FormatKey, variant, TypeCode,
 *            layout_index, view_version, 完整 LoadOptions, codec 身份与版本)。
 *  条目只保存槽号与代数；命中时还要重新核对槽位仍存活且代数一致，不保存修订/借用指针。
 *  条目数有上限吗？无固定上限（按需增长）；缓存是优化，写入失败不影响加载成功。
 */

namespace ID::Asset::Detail
{
    struct CacheKey
    {
        std::string_view    source_path{};
        std::string_view    type_key{};
        std::string_view    layout_key{};
        std::string_view    format_key{};
        std::string_view    variant{};
        std::string_view    codec_id{};
        std::uint32_t       codec_version       = 0;
        std::uint32_t       type_code           = 0;
        std::uint16_t       layout_index        = 0;
        std::uint32_t       view_version        = 0;
        std::uint64_t       source_fingerprint  = 0;        // 输入字节 FNV-1a 64 指纹（仅作缓存键，不作可信校验）
        std::size_t         source_size         = 0;
        LoadOptions         options{};
    };

    struct CacheEntry
    {
        char*               source_path         = nullptr;
        std::uint32_t       source_path_length  = 0;
        char                type_key[64]        = {};
        char                layout_key[64]      = {};
        char                format_key[64]      = {};
        char                variant[64]         = {};
        char                codec_id[64]        = {};
        std::uint32_t       codec_version       = 0;
        std::uint32_t       type_code           = 0;
        std::uint16_t       layout_index        = 0;
        std::uint32_t       view_version        = 0;
        std::uint64_t       source_fingerprint  = 0;
        std::size_t         source_size         = 0;
        std::size_t         max_bytes           = 0;
        std::uint32_t       slot                = 0;
        std::uint32_t       generation          = 0;
    };

    struct CacheStore
    {
        CacheEntry*         entries     = nullptr;
        std::uint32_t       count       = 0;
        std::uint32_t       capacity    = 0;
    };

    const CacheEntry* cache_find(const CacheStore& store, const CacheKey& key) noexcept;
    void cache_remove_entry(CacheStore& store, const CacheEntry* entry) noexcept;
    bool cache_insert(CacheStore& store, const CacheKey& key, std::uint32_t type_code,
                      std::uint16_t layout_index, std::uint32_t view_version,
                      std::uint32_t slot, std::uint32_t generation) noexcept;
    void cache_remove_slot(CacheStore& store, std::uint32_t type_code, std::uint32_t slot,
                           std::uint32_t generation) noexcept;
    void cache_clear(CacheStore& store) noexcept;
    void cache_destroy(CacheStore& store) noexcept;
} // namespace ID::Asset::Detail
