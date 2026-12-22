#include "IDAsset/Storage/AssetCatalog.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "IDAsset/Core/AssetPayload.hpp"
#include "Storage/Catalog/CatalogImpl.hpp"
#include "Storage/Catalog/CatalogJson.hpp"
#include "Storage/FileWriter.hpp"
#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：目录快照的建立/释放、文件读取与原子发布、闭包与环诊断实现。
 *
 *  不变量：
 *  1. 快照不可变：建立后只读；`entries` 按 ID 字节严格升序，每个条目的依赖硬在前软在后、各自按 ID 升序；
 *  2. 字符串池一次分配、一次填满；条目与依赖数组一次分配，失败路径全部经 RAII 守卫释放；
 *  3. `write_catalog_file` 是发布点：条目文件由调用方先写出，本文件只把 `catalog.json` 原子替换；
 *  4. 闭包与环诊断用显式栈迭代（不递归），按条目下标做状态着色；输出顺序确定。
 */

namespace ID::Asset
{
    namespace
    {
        constexpr char kHexDigits[] = "0123456789abcdef";

        template <typename T>
        struct ArrayGuard
        {
            T*  pointer = nullptr;

            ~ArrayGuard() noexcept
            {
                delete[] pointer;
            }
        };

        int compare_ids(const AssetId& lhs, const AssetId& rhs) noexcept
        {
            return std::memcmp(lhs.bytes, rhs.bytes, kAssetIdBytes);
        }

        int hex_value(char ch) noexcept
        {
            if (ch >= '0' && ch <= '9')
            {
                return static_cast<int>(ch - '0');
            }
            if (ch >= 'a' && ch <= 'f')
            {
                return static_cast<int>(ch - 'a') + 10;
            }
            if (ch >= 'A' && ch <= 'F')
            {
                return static_cast<int>(ch - 'A') + 10;
            }
            return -1;
        }

        std::string_view copy_to_pool(std::string_view text, char* pool, std::size_t& cursor) noexcept
        {
            if (text.empty())
            {
                return std::string_view{};
            }
            std::memcpy(pool + cursor, text.data(), text.size());
            const std::string_view result(pool + cursor, text.size());
            cursor += text.size();
            return result;
        }

        // 按 ID 在已排序条目数组里二分查找下标
        bool find_entry_index(const Detail::CatalogImpl& catalog, const AssetId& asset_id,
            std::uint32_t& out_index) noexcept
        {
            std::size_t low = 0;
            std::size_t high = catalog.entry_count;
            while (low < high)
            {
                const std::size_t middle = low + (high - low) / 2;
                const int order = compare_ids(catalog.entries[middle].asset_id, asset_id);
                if (order == 0)
                {
                    out_index = static_cast<std::uint32_t>(middle);
                    return true;
                }
                if (order < 0)
                {
                    low = middle + 1;
                }
                else
                {
                    high = middle;
                }
            }
            return false;
        }

        struct ClosureFrame
        {
            std::uint32_t   entry       = 0;
            std::uint32_t   dep_cursor  = 0;
        };

        struct OverlayRef
        {
            const CatalogEntry* entry   = nullptr;
            std::size_t         layer   = 0;
        };
    } // namespace

    namespace Detail
    {
        void destroy_catalog(CatalogImpl* catalog) noexcept
        {
            if (catalog == nullptr)
            {
                return;
            }
            delete[] catalog->pool;
            catalog->pool = nullptr;
            delete[] catalog->entries;
            catalog->entries = nullptr;
            delete[] catalog->dependencies;
            catalog->dependencies = nullptr;
            delete catalog;
        }

        CatalogImpl* build_catalog_snapshot(const CatalogEntry* entries, std::size_t count) noexcept
        {
            CatalogImpl* const catalog = new (std::nothrow) CatalogImpl{};
            if (catalog == nullptr)
            {
                return nullptr;
            }

            std::size_t pool_total = 0;
            std::size_t dependency_total = 0;
            bool overflow = false;
            for (std::size_t index = 0; index < count && !overflow; ++index)
            {
                const CatalogEntry& entry = entries[index];
                const std::size_t texts[5] = {
                    entry.type_key.size(), entry.format_key.size(), entry.layout_key.size(),
                    entry.variant.size(), entry.relative_path.size()
                };
                for (const std::size_t size : texts)
                {
                    if (is_size_add_overflow(pool_total, size))
                    {
                        overflow = true;
                        break;
                    }
                    pool_total += size;
                }
                if (is_size_add_overflow(pool_total, entry.dependencies.size()))
                {
                    overflow = true;
                    break;
                }
                for (const CatalogDependency& dependency : entry.dependencies)
                {
                    if (is_size_add_overflow(pool_total, dependency.type_key.size()))
                    {
                        overflow = true;
                        break;
                    }
                    pool_total += dependency.type_key.size();
                    ++dependency_total;
                }
            }
            if (overflow)
            {
                destroy_catalog(catalog);
                return nullptr;
            }

            if (pool_total > 0)
            {
                catalog->pool = new (std::nothrow) char[pool_total];
                if (catalog->pool == nullptr)
                {
                    destroy_catalog(catalog);
                    return nullptr;
                }
                catalog->pool_size = pool_total;
            }
            if (count > 0)
            {
                catalog->entries = new (std::nothrow) CatalogEntry[count];
                if (catalog->entries == nullptr)
                {
                    destroy_catalog(catalog);
                    return nullptr;
                }
                catalog->entry_count = static_cast<std::uint32_t>(count);
            }
            if (dependency_total > 0)
            {
                catalog->dependencies = new (std::nothrow) CatalogDependency[dependency_total];
                if (catalog->dependencies == nullptr)
                {
                    destroy_catalog(catalog);
                    return nullptr;
                }
                catalog->dependency_count = static_cast<std::uint32_t>(dependency_total);
            }

            std::size_t pool_cursor = 0;
            std::size_t dependency_cursor = 0;
            for (std::size_t index = 0; index < count; ++index)
            {
                const CatalogEntry& source = entries[index];
                CatalogEntry& target = catalog->entries[index];
                target.asset_id = source.asset_id;
                target.type_key = copy_to_pool(source.type_key, catalog->pool, pool_cursor);
                target.format_key = copy_to_pool(source.format_key, catalog->pool, pool_cursor);
                target.layout_key = copy_to_pool(source.layout_key, catalog->pool, pool_cursor);
                target.variant = copy_to_pool(source.variant, catalog->pool, pool_cursor);
                target.relative_path = copy_to_pool(source.relative_path, catalog->pool, pool_cursor);
                target.revision = source.revision;
                target.is_tombstone = source.is_tombstone;
                target.dependencies = std::span<const CatalogDependency>{};

                const std::span<const CatalogDependency> dependencies = source.dependencies;
                if (!dependencies.empty())
                {
                    for (std::size_t position = 0; position < dependencies.size(); ++position)
                    {
                        CatalogDependency& copy = catalog->dependencies[dependency_cursor + position];
                        copy.asset_id = dependencies[position].asset_id;
                        copy.is_hard = dependencies[position].is_hard;
                        copy.type_key = copy_to_pool(dependencies[position].type_key, catalog->pool, pool_cursor);
                    }
                    target.dependencies = std::span<const CatalogDependency>(
                        catalog->dependencies + dependency_cursor, dependencies.size());
                    dependency_cursor += dependencies.size();
                }
            }
            return catalog;
        }
    } // namespace Detail

    AssetIdHex format_asset_id_hex(const AssetId& asset_id) noexcept
    {
        AssetIdHex result{};
        for (std::size_t index = 0; index < kAssetIdBytes; ++index)
        {
            result.text[index * 2] = kHexDigits[(asset_id.bytes[index] >> 4) & 0x0Fu];
            result.text[index * 2 + 1] = kHexDigits[asset_id.bytes[index] & 0x0Fu];
        }
        result.text[kAssetIdBytes * 2] = '\0';
        return result;
    }

    std::optional<AssetId> parse_asset_id_hex(std::string_view text) noexcept
    {
        if (text.size() != kAssetIdBytes * 2)
        {
            return std::nullopt;
        }
        AssetId result{};
        for (std::size_t index = 0; index < kAssetIdBytes; ++index)
        {
            const int high = hex_value(text[index * 2]);
            const int low = hex_value(text[index * 2 + 1]);
            if (high < 0 || low < 0)
            {
                return std::nullopt;
            }
            result.bytes[index] = static_cast<std::uint8_t>((high << 4) | low);
        }
        return result;
    }

    Result<std::size_t> serialize_catalog(std::span<const CatalogRecord> records,
        std::span<std::byte> out) noexcept
    {
        char* text = nullptr;
        std::size_t text_size = 0;
        const AssetError error = Detail::build_catalog_json(records, text, text_size);
        if (error != AssetError::None)
        {
            return error;
        }
        ArrayGuard<char> text_guard{ text };
        if (out.size() < text_size)
        {
            return AssetError::OutOfBudget;     // 缓冲容量不足
        }
        if (text_size > 0)
        {
            if (out.data() == nullptr)
            {
                return AssetError::InvalidData;
            }
            std::memcpy(out.data(), text, text_size);
        }
        return text_size;
    }

    Result<void> write_catalog_file(std::string_view directory, std::span<const CatalogRecord> records) noexcept
    {
        if (!Storage::is_valid_mount_root(directory))
        {
            return AssetError::InvalidData;
        }
        if (!Storage::is_existing_directory(directory))
        {
            return AssetError::IoError;
        }

        char path[Storage::kMaxWritePathBytes + 1] = {};
        const bool has_separator = !directory.empty()
            && (directory.back() == '/' || directory.back() == '\\');
        const std::size_t separator_bytes = has_separator ? 0u : 1u;
        const std::size_t needed = directory.size() + separator_bytes + kCatalogFileName.size();
        if (needed >= sizeof(path))
        {
            return AssetError::InvalidData;
        }
        std::memcpy(path, directory.data(), directory.size());
        std::size_t cursor = directory.size();
        if (!has_separator)
        {
            path[cursor] = '/';
            ++cursor;
        }
        std::memcpy(path + cursor, kCatalogFileName.data(), kCatalogFileName.size());
        cursor += kCatalogFileName.size();
        path[cursor] = '\0';
        const std::string_view absolute_path(path, cursor);
        if (!Storage::is_valid_write_path(absolute_path))
        {
            return AssetError::InvalidData;
        }

        char* text = nullptr;
        std::size_t text_size = 0;
        const AssetError error = Detail::build_catalog_json(records, text, text_size);
        if (error != AssetError::None)
        {
            return error;
        }
        ArrayGuard<char> text_guard{ text };

        const Storage::FileWriteStatus status = Storage::write_file_atomic(absolute_path,
            ByteView{ reinterpret_cast<const std::byte*>(text), text_size });
        if (status == Storage::FileWriteStatus::Ok)
        {
            return Result<void>::success();
        }
        return status == Storage::FileWriteStatus::InvalidPath ? AssetError::InvalidData : AssetError::IoError;
    }

    AssetCatalog::~AssetCatalog() noexcept
    {
        close();
    }

    AssetCatalog::AssetCatalog(AssetCatalog&& other) noexcept
        : m_impl(other.m_impl)
    {
        other.m_impl = nullptr;
    }

    AssetCatalog& AssetCatalog::operator=(AssetCatalog&& other) noexcept
    {
        if (this != &other)
        {
            close();
            m_impl = other.m_impl;
            other.m_impl = nullptr;
        }
        return *this;
    }

    Result<AssetCatalog> AssetCatalog::open_file(std::string_view absolute_path, std::size_t max_bytes) noexcept
    {
        const std::size_t budget = (max_bytes == 0 || max_bytes > kCatalogMaxFileBytes)
            ? kCatalogMaxFileBytes
            : max_bytes;

        Result<AssetSource> opened = AssetSource::open_file(absolute_path, budget);
        if (!opened)
        {
            return opened.error();
        }
        AssetSource source = std::move(opened).value();
        const std::uint64_t file_bytes = source.size();
        if (file_bytes == 0 || file_bytes > static_cast<std::uint64_t>(budget))
        {
            return file_bytes == 0 ? AssetError::InvalidData : AssetError::OutOfBudget;
        }

        const std::size_t size = static_cast<std::size_t>(file_bytes);
        ArrayGuard<std::byte> bytes{ new (std::nothrow) std::byte[size] };
        if (bytes.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        const Result<std::size_t> read = source.read_at(0, std::span<std::byte>(bytes.pointer, size));
        if (!read)
        {
            return read.error();
        }

        Detail::CatalogImpl* impl = nullptr;
        const AssetError error = Detail::parse_catalog_snapshot(
            std::span<const std::byte>(bytes.pointer, size), impl);
        if (error != AssetError::None)
        {
            return error;
        }
        return AssetCatalog(impl);
    }

    Result<AssetCatalog> AssetCatalog::parse(std::span<const std::byte> bytes) noexcept
    {
        Detail::CatalogImpl* impl = nullptr;
        const AssetError error = Detail::parse_catalog_snapshot(bytes, impl);
        if (error != AssetError::None)
        {
            return error;
        }
        return AssetCatalog(impl);
    }

    Result<AssetCatalog> AssetCatalog::open_overlay(std::span<const std::string_view> layer_paths) noexcept
    {
        if (layer_paths.empty())
        {
            return AssetError::InvalidData;
        }
        if (layer_paths.size() > static_cast<std::size_t>(kCatalogMaxEntries))
        {
            return AssetError::CapacityExceeded;
        }

        const std::size_t layer_count = layer_paths.size();
        ArrayGuard<AssetCatalog> layers{ new (std::nothrow) AssetCatalog[layer_count] };
        if (layers.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        std::size_t total_entries = 0;
        for (std::size_t index = 0; index < layer_count; ++index)
        {
            Result<AssetCatalog> opened = AssetCatalog::open_file(layer_paths[index]);
            if (!opened)
            {
                return opened.error();
            }
            layers.pointer[index] = std::move(opened).value();
            total_entries += layers.pointer[index].entry_count();
        }

        ArrayGuard<OverlayRef> refs{ total_entries == 0 ? nullptr : new (std::nothrow) OverlayRef[total_entries] };
        if (total_entries != 0 && refs.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        std::size_t cursor = 0;
        for (std::size_t index = 0; index < layer_count; ++index)
        {
            for (const CatalogEntry& entry : layers.pointer[index].entries())
            {
                refs.pointer[cursor].entry = &entry;
                refs.pointer[cursor].layer = index;
                ++cursor;
            }
        }
        if (total_entries > 1)
        {
            std::sort(refs.pointer, refs.pointer + total_entries,
                [](const OverlayRef& lhs, const OverlayRef& rhs) noexcept
                {
                    const int order = compare_ids(lhs.entry->asset_id, rhs.entry->asset_id);
                    if (order != 0)
                    {
                        return order < 0;
                    }
                    return lhs.layer < rhs.layer;
                });
        }

        const std::size_t merged_capacity = total_entries == 0 ? 1 : total_entries;
        ArrayGuard<CatalogEntry> merged{ new (std::nothrow) CatalogEntry[merged_capacity] };
        if (merged.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        std::size_t merged_count = 0;
        std::size_t scan = 0;
        while (scan < total_entries)
        {
            std::size_t group_end = scan + 1;
            while (group_end < total_entries
                && compare_ids(refs.pointer[group_end].entry->asset_id, refs.pointer[scan].entry->asset_id) == 0)
            {
                ++group_end;
            }
            merged.pointer[merged_count] = *refs.pointer[group_end - 1].entry;     // 最高优先级层覆盖低层
            ++merged_count;
            scan = group_end;
        }
        if (merged_count > static_cast<std::size_t>(kCatalogMaxEntries))
        {
            return AssetError::CapacityExceeded;
        }

        Detail::CatalogImpl* const impl = Detail::build_catalog_snapshot(merged.pointer, merged_count);
        if (impl == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        return AssetCatalog(impl);
    }

    bool AssetCatalog::is_open() const noexcept
    {
        return m_impl != nullptr;
    }

    std::size_t AssetCatalog::entry_count() const noexcept
    {
        if (m_impl == nullptr)
        {
            return 0;
        }
        return static_cast<const Detail::CatalogImpl*>(m_impl)->entry_count;
    }

    std::span<const CatalogEntry> AssetCatalog::entries() const noexcept
    {
        if (m_impl == nullptr)
        {
            return {};
        }
        const Detail::CatalogImpl* const impl = static_cast<const Detail::CatalogImpl*>(m_impl);
        if (impl->entries == nullptr || impl->entry_count == 0)
        {
            return {};
        }
        return std::span<const CatalogEntry>(impl->entries, impl->entry_count);
    }

    const CatalogEntry* AssetCatalog::find(const AssetId& asset_id) const noexcept
    {
        if (m_impl == nullptr || is_empty_asset_id(asset_id))
        {
            return nullptr;
        }
        const Detail::CatalogImpl* const impl = static_cast<const Detail::CatalogImpl*>(m_impl);
        std::uint32_t index = 0;
        if (!find_entry_index(*impl, asset_id, index))
        {
            return nullptr;
        }
        return &impl->entries[index];
    }

    Result<std::size_t> AssetCatalog::hard_closure(std::span<const AssetId> roots,
        std::span<AssetId> out) const noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        for (const AssetId& root : roots)
        {
            if (is_empty_asset_id(root))
            {
                return AssetError::InvalidData;
            }
        }
        if (roots.empty())
        {
            return std::size_t{ 0 };
        }

        const Detail::CatalogImpl& impl = *static_cast<const Detail::CatalogImpl*>(m_impl);
        const std::size_t entry_count = impl.entry_count;
        const std::size_t stack_capacity = entry_count == 0 ? 1 : entry_count;

        ArrayGuard<std::uint8_t> color{ new (std::nothrow) std::uint8_t[stack_capacity]() };
        ArrayGuard<ClosureFrame> frames{ new (std::nothrow) ClosureFrame[stack_capacity] };
        if (color.pointer == nullptr || frames.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }

        std::size_t written = 0;
        for (const AssetId& root : roots)
        {
            std::uint32_t root_index = 0;
            if (!find_entry_index(impl, root, root_index) || impl.entries[root_index].is_tombstone)
            {
                return AssetError::MissingDependency;
            }
            if (color.pointer[root_index] != 0)
            {
                continue;       // 已闭包或已在栈上（后者在此不可能，栈在两棵根之间为空）
            }

            if (written >= out.size())
            {
                return AssetError::OutOfBudget;
            }
            out[written] = impl.entries[root_index].asset_id;
            ++written;
            color.pointer[root_index] = 1;
            frames.pointer[0].entry = root_index;
            frames.pointer[0].dep_cursor = 0;
            std::size_t depth = 1;

            while (depth > 0)
            {
                ClosureFrame& top = frames.pointer[depth - 1];
                const CatalogEntry& entry = impl.entries[top.entry];
                if (top.dep_cursor >= entry.dependencies.size())
                {
                    color.pointer[top.entry] = 2;
                    --depth;
                    continue;
                }

                const CatalogDependency dependency = entry.dependencies[top.dep_cursor];
                ++top.dep_cursor;
                if (!dependency.is_hard)
                {
                    continue;
                }
                std::uint32_t dependency_index = 0;
                if (!find_entry_index(impl, dependency.asset_id, dependency_index)
                    || impl.entries[dependency_index].is_tombstone)
                {
                    return AssetError::MissingDependency;
                }
                const std::uint8_t state = color.pointer[dependency_index];
                if (state == 2)
                {
                    continue;
                }
                if (state == 1)
                {
                    return AssetError::DependencyCycle;
                }
                if (written >= out.size())
                {
                    return AssetError::OutOfBudget;
                }
                out[written] = impl.entries[dependency_index].asset_id;
                ++written;
                color.pointer[dependency_index] = 1;
                frames.pointer[depth].entry = dependency_index;
                frames.pointer[depth].dep_cursor = 0;
                ++depth;
            }
        }
        return written;
    }

    Result<CatalogCycleReport> AssetCatalog::find_hard_cycle(std::span<AssetId> out) const noexcept
    {
        CatalogCycleReport report{};
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        const Detail::CatalogImpl& impl = *static_cast<const Detail::CatalogImpl*>(m_impl);
        const std::size_t entry_count = impl.entry_count;
        if (entry_count == 0)
        {
            return report;
        }

        ArrayGuard<std::uint8_t> color{ new (std::nothrow) std::uint8_t[entry_count]() };
        ArrayGuard<ClosureFrame> frames{ new (std::nothrow) ClosureFrame[entry_count] };
        if (color.pointer == nullptr || frames.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }

        for (std::uint32_t start = 0; start < static_cast<std::uint32_t>(entry_count); ++start)
        {
            if (color.pointer[start] != 0)
            {
                continue;
            }
            color.pointer[start] = 1;
            frames.pointer[0].entry = start;
            frames.pointer[0].dep_cursor = 0;
            std::size_t depth = 1;

            while (depth > 0)
            {
                ClosureFrame& top = frames.pointer[depth - 1];
                const CatalogEntry& entry = impl.entries[top.entry];
                if (top.dep_cursor >= entry.dependencies.size())
                {
                    color.pointer[top.entry] = 2;
                    --depth;
                    continue;
                }

                const CatalogDependency dependency = entry.dependencies[top.dep_cursor];
                ++top.dep_cursor;
                if (!dependency.is_hard)
                {
                    continue;
                }
                std::uint32_t dependency_index = 0;
                if (!find_entry_index(impl, dependency.asset_id, dependency_index))
                {
                    continue;       // 目标缺失不构成环
                }
                const std::uint8_t state = color.pointer[dependency_index];
                if (state == 2)
                {
                    continue;
                }
                if (state == 1)
                {
                    std::size_t begin = 0;
                    for (std::size_t index = 0; index < depth; ++index)
                    {
                        if (frames.pointer[index].entry == dependency_index)
                        {
                            begin = index;
                            break;
                        }
                    }
                    const std::size_t cycle_length = (depth - begin) + 1;     // 环路径 + 收尾同一 ID
                    const std::size_t capacity = out.size();
                    std::size_t written = 0;
                    for (std::size_t index = begin; index < depth && written < capacity; ++index)
                    {
                        out[written] = impl.entries[frames.pointer[index].entry].asset_id;
                        ++written;
                    }
                    if (written < capacity)
                    {
                        out[written] = impl.entries[dependency_index].asset_id;
                        ++written;
                    }
                    report.has_cycle = true;
                    report.cycle_id_count = cycle_length;
                    report.ids_written = written;
                    return report;
                }
                color.pointer[dependency_index] = 1;
                frames.pointer[depth].entry = dependency_index;
                frames.pointer[depth].dep_cursor = 0;
                ++depth;
            }
        }
        return report;
    }

    void AssetCatalog::close() noexcept
    {
        if (m_impl != nullptr)
        {
            Detail::CatalogImpl* const impl = static_cast<Detail::CatalogImpl*>(m_impl);
            m_impl = nullptr;
            Detail::destroy_catalog(impl);
        }
    }
} // namespace ID::Asset
