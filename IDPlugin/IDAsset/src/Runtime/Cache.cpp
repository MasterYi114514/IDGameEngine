#include "Runtime/Cache.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

/**
 *  IDAsset 内部：加载缓存条目表的实现。
 *
 *  已冻结结构：`CacheEntry` 字符串定长拷贝，路径按条目单独 `new[]` 分配；删除条目时释放路径。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        void copy_text(char* destination, std::size_t capacity, std::string_view text) noexcept
        {
            if (destination == nullptr || capacity == 0)
            {
                return;
            }
            const std::size_t length = text.size() < capacity - 1u ? text.size() : capacity - 1u;
            for (std::size_t index = 0; index < length; ++index)
            {
                destination[index] = text[index];
            }
            destination[length] = '\0';
        }

        bool text_equal(std::string_view text, const char* stored) noexcept
        {
            if (stored == nullptr)
            {
                return text.empty();
            }
            const std::size_t length = std::strlen(stored);
            return text.size() == length && (length == 0 || std::memcmp(text.data(), stored, length) == 0);
        }

        void destroy_entry(CacheEntry& entry) noexcept
        {
            delete[] entry.source_path;
            entry.source_path = nullptr;
            entry.source_path_length = 0;
        }

        void remove_at(CacheStore& store, std::uint32_t index) noexcept
        {
            destroy_entry(store.entries[index]);
            const std::uint32_t last = store.count - 1u;
            if (index != last)
            {
                store.entries[index] = store.entries[last];
            }
            store.entries[last] = CacheEntry{};
            store.count = last;
        }

        bool key_matches(const CacheEntry& entry, const CacheKey& key) noexcept
        {
            if (entry.source_path_length != key.source_path.size())
            {
                return false;
            }
            if (entry.source_path_length > 0
                && std::memcmp(entry.source_path, key.source_path.data(), entry.source_path_length) != 0)
            {
                return false;
            }
            if (entry.codec_version != key.codec_version
                || entry.type_code != key.type_code
                || entry.layout_index != key.layout_index
                || entry.view_version != key.view_version
                || entry.source_fingerprint != key.source_fingerprint
                || entry.source_size != key.source_size
                || entry.max_bytes != key.options.max_bytes)
            {
                return false;
            }
            return text_equal(key.type_key, entry.type_key)
                && text_equal(key.layout_key, entry.layout_key)
                && text_equal(key.format_key, entry.format_key)
                && text_equal(key.variant, entry.variant)
                && text_equal(key.codec_id, entry.codec_id);
        }

        bool ensure_capacity(CacheStore& store) noexcept
        {
            if (store.count < store.capacity)
            {
                return true;
            }
            const std::uint32_t new_capacity = store.capacity == 0 ? 8u : store.capacity * 2u;
            if (new_capacity <= store.capacity)
            {
                return false;
            }
            CacheEntry* new_entries = new (std::nothrow) CacheEntry[new_capacity];
            if (new_entries == nullptr)
            {
                return false;
            }
            for (std::uint32_t index = 0; index < store.count; ++index)
            {
                new_entries[index] = store.entries[index];
            }
            delete[] store.entries;         // 条目路径指针已整体转移，旧数组只释放数组本身
            store.entries = new_entries;
            store.capacity = new_capacity;
            return true;
        }
    } // namespace

    const CacheEntry* cache_find(const CacheStore& store, const CacheKey& key) noexcept
    {
        for (std::uint32_t index = 0; index < store.count; ++index)
        {
            if (key_matches(store.entries[index], key))
            {
                return &store.entries[index];
            }
        }
        return nullptr;
    }

    void cache_remove_entry(CacheStore& store, const CacheEntry* entry) noexcept
    {
        if (entry == nullptr || store.entries == nullptr || entry < store.entries
            || entry >= store.entries + store.count)
        {
            return;
        }
        const std::uint32_t index = static_cast<std::uint32_t>(entry - store.entries);
        remove_at(store, index);
    }

    bool cache_insert(CacheStore& store, const CacheKey& key, std::uint32_t type_code,
                      std::uint16_t layout_index, std::uint32_t view_version,
                      std::uint32_t slot, std::uint32_t generation) noexcept
    {
        if (!ensure_capacity(store))
        {
            return false;
        }
        char* source_path = nullptr;
        if (key.source_path.size() > 0)
        {
            source_path = new (std::nothrow) char[key.source_path.size() + 1u];
            if (source_path == nullptr)
            {
                return false;
            }
            std::memcpy(source_path, key.source_path.data(), key.source_path.size());
            source_path[key.source_path.size()] = '\0';
        }

        CacheEntry& entry = store.entries[store.count];
        entry = CacheEntry{};
        entry.source_path = source_path;
        entry.source_path_length = static_cast<std::uint32_t>(key.source_path.size());
        copy_text(entry.type_key, sizeof(entry.type_key), key.type_key);
        copy_text(entry.layout_key, sizeof(entry.layout_key), key.layout_key);
        copy_text(entry.format_key, sizeof(entry.format_key), key.format_key);
        copy_text(entry.variant, sizeof(entry.variant), key.variant);
        copy_text(entry.codec_id, sizeof(entry.codec_id), key.codec_id);
        entry.codec_version = key.codec_version;
        entry.type_code = type_code;
        entry.layout_index = layout_index;
        entry.view_version = view_version;
        entry.source_fingerprint = key.source_fingerprint;
        entry.source_size = key.source_size;
        entry.max_bytes = key.options.max_bytes;
        entry.slot = slot;
        entry.generation = generation;
        ++store.count;
        return true;
    }

    void cache_remove_slot(CacheStore& store, std::uint32_t type_code, std::uint32_t slot,
                           std::uint32_t generation) noexcept
    {
        std::uint32_t index = 0;
        while (index < store.count)
        {
            const CacheEntry& entry = store.entries[index];
            if (entry.type_code == type_code && entry.slot == slot && entry.generation == generation)
            {
                remove_at(store, index);
                continue;
            }
            ++index;
        }
    }

    void cache_clear(CacheStore& store) noexcept
    {
        for (std::uint32_t index = 0; index < store.count; ++index)
        {
            destroy_entry(store.entries[index]);
        }
        delete[] store.entries;
        store.entries = nullptr;
        store.count = 0;
        store.capacity = 0;
    }

    void cache_destroy(CacheStore& store) noexcept
    {
        cache_clear(store);
    }
} // namespace ID::Asset::Detail
