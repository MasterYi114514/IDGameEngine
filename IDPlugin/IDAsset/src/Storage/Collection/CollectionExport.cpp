#include "IDAsset/Storage/AssetCollection.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Storage/AssetCatalog.hpp"
#include "IDAsset/Storage/AssetPackage.hpp"
#include "IDAssetLifeCycle.hpp"
#include "Registry/Registry.hpp"
#include "Runtime/ManagerState.hpp"
#include "Storage/Collection/CollectionCommon.hpp"
#include "Storage/FileSource.hpp"
#include "Storage/FileWriter.hpp"
#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：`export_collection` 实现（原子导出依赖集合）。
 *
 *  不变量：
 *  1. 条目元数据与句柄实际类型/布局必须一致（经注册表按句柄 TypeCode 与槽位布局索引解析）；格式键空时只
 *     接受内置 Blob/Text 的 `idas.v1`；
 *  2. 稳定 ID：显式给定则沿用（冲突即失败）；未给定按内容确定性派生，哈希只做加速，碰撞由完整内容比较
 *     判定并按输入顺序确定性重选；稳定 ID 与内容全同的输入条目合并去重；
 *  3. 导出集合 = 从显式根经硬引用可达的条目闭包；软引用只进目录依赖；载荷内嵌引用返回
 *     UnsupportedOperation，不假装重写；
 *  4. 既有 `catalog.json` 的条目完整保留且不覆盖既有条目文件；本次新写出的文件在失败路径全部删除，
 *     `write_catalog_file` 是唯一可见提交点；
 *  5. 所有分配走 `new (std::nothrow)`，失败返回 OutOfBudget，不抛异常。
 */

namespace ID::Asset
{
    namespace
    {
        constexpr std::uint32_t kMaxProbeCount = 64;

        template <typename T>
        struct ArrayGuard
        {
            T*  pointer = nullptr;

            ~ArrayGuard() noexcept
            {
                delete[] pointer;
            }
        };

        struct LeaseArrayGuard
        {
            AssetByteLease* pointer = nullptr;

            ~LeaseArrayGuard() noexcept
            {
                delete[] pointer;
            }
        };

        struct CreatedFileSet
        {
            char*           buffer      = nullptr;
            std::uint32_t   capacity    = 0;
            std::uint32_t   count       = 0;
            bool            committed   = false;

            ~CreatedFileSet() noexcept
            {
                if (!committed && buffer != nullptr)
                {
                    for (std::uint32_t index = 0; index < count; ++index)
                    {
                        const char* const path_text = buffer + static_cast<std::size_t>(index) * Detail::Collection::kMaxPathBufferBytes;
                        (void)Detail::Collection::remove_file_utf8(std::string_view(path_text));
                    }
                }
                delete[] buffer;
            }

            bool add(std::string_view path) noexcept
            {
                if (buffer == nullptr || count >= capacity)
                {
                    return false;
                }
                char* const slot = buffer + static_cast<std::size_t>(count) * Detail::Collection::kMaxPathBufferBytes;
                if (!Detail::Collection::copy_cstr(path, slot, Detail::Collection::kMaxPathBufferBytes))
                {
                    return false;
                }
                ++count;
                return true;
            }
        };

        struct ItemState
        {
            char                    temp_key[kMaxKeyBytes + 1]       = {};
            char                    type_key[kMaxKeyBytes + 1]       = {};
            char                    layout_key[kMaxKeyBytes + 1]     = {};
            char                    format_key[kMaxKeyBytes + 1]     = {};
            char                    variant[kMaxVariantBytes + 1]    = {};
            AssetHandle             handle{};
            AssetId                 stable_id{};
            Detail::Collection::Digest128 base_digest{};
            ByteView                canonical{};
            std::uint32_t           revision                        = 1;
            std::int32_t            group                           = -1;
            bool                    has_embedded                    = false;
        };

        struct ExportGroup
        {
            char            type_key[kMaxKeyBytes + 1]      = {};
            char            layout_key[kMaxKeyBytes + 1]    = {};
            char            format_key[kMaxKeyBytes + 1]    = {};
            char            variant[kMaxVariantBytes + 1]   = {};
            AssetId         id{};
            std::uint32_t   first_item                      = 0;
            std::uint32_t   revision                        = 1;
            bool            is_root                         = false;
        };

        struct ResolvedRef
        {
            char            target_type[kMaxKeyBytes + 1]   = {};
            AssetId         target_id{};
            std::int32_t    owner_group                     = -1;
            std::int32_t    target_group                    = -1;       // -1 = 外部目标
            bool            is_hard                         = true;
            bool            is_meta                         = true;
        };

        struct DepEntry
        {
            char        type_key[kMaxKeyBytes + 1]  = {};
            AssetId     id{};
            bool        is_hard                     = true;
        };

        struct GroupDeps
        {
            DepEntry        entries[kMaxDependencies]   = {};
            std::uint32_t   count                       = 0;
        };

        void set_export_error(const char* message) noexcept
        {
            Detail::set_error_text(message);
        }

        bool identity_matches(const ItemState& lhs, const ItemState& rhs) noexcept
        {
            if (std::string_view(lhs.type_key) != std::string_view(rhs.type_key)
                || std::string_view(lhs.layout_key) != std::string_view(rhs.layout_key)
                || std::string_view(lhs.format_key) != std::string_view(rhs.format_key)
                || std::string_view(lhs.variant) != std::string_view(rhs.variant)
                || lhs.revision != rhs.revision
                || lhs.canonical.size != rhs.canonical.size)
            {
                return false;
            }
            if (lhs.canonical.size == 0)
            {
                return true;
            }
            if (lhs.canonical.data == nullptr || rhs.canonical.data == nullptr)
            {
                return false;
            }
            return std::memcmp(lhs.canonical.data, rhs.canonical.data, lhs.canonical.size) == 0;
        }

        bool group_matches_item(const ExportGroup& group, const ItemState& item) noexcept
        {
            return std::string_view(group.type_key) == std::string_view(item.type_key)
                && std::string_view(group.layout_key) == std::string_view(item.layout_key)
                && std::string_view(group.format_key) == std::string_view(item.format_key)
                && std::string_view(group.variant) == std::string_view(item.variant)
                && group.revision == item.revision;
        }

        bool deps_less(const DepEntry& lhs, const DepEntry& rhs) noexcept
        {
            if (lhs.is_hard != rhs.is_hard)
            {
                return lhs.is_hard;
            }
            const int id_order = Detail::Collection::compare_ids_order(lhs.id, rhs.id);
            if (id_order != 0)
            {
                return id_order < 0;
            }
            return std::string_view(lhs.type_key) < std::string_view(rhs.type_key);
        }

        void build_item_rel_path(const AssetId& asset_id, char* out) noexcept
        {
            const AssetIdHex id_hex = format_asset_id_hex(asset_id);
            std::memcpy(out, id_hex.text, kAssetIdBytes * 2);
            const char* const suffix = ".idasset";
            std::memcpy(out + kAssetIdBytes * 2, suffix, 9);     // 含结尾 NUL 共 9 字节
        }

        bool catalog_entry_matches_group(const CatalogEntry& entry, const ExportGroup& group,
            const GroupDeps& deps, const char* relative_path) noexcept
        {
            if (entry.is_tombstone)
            {
                return false;
            }
            if (entry.type_key != std::string_view(group.type_key)
                || entry.layout_key != std::string_view(group.layout_key)
                || entry.format_key != std::string_view(group.format_key)
                || entry.variant != std::string_view(group.variant)
                || entry.relative_path != std::string_view(relative_path)
                || entry.revision != group.revision)
            {
                return false;
            }
            if (entry.dependencies.size() != static_cast<std::size_t>(deps.count))
            {
                return false;
            }
            for (std::size_t index = 0; index < entry.dependencies.size(); ++index)
            {
                const CatalogDependency& dependency = entry.dependencies[index];
                const DepEntry& expected = deps.entries[index];
                if (dependency.asset_id != expected.id || dependency.is_hard != expected.is_hard
                    || dependency.type_key != std::string_view(expected.type_key))
                {
                    return false;
                }
            }
            return true;
        }

        const CatalogEntry* find_old_entry(const AssetCatalog& catalog, const AssetId& asset_id) noexcept
        {
            return catalog.find(asset_id);
        }

        AssetError copy_old_catalog_records(const AssetCatalog& catalog, CatalogRecord* records,
            std::uint32_t capacity) noexcept
        {
            const std::span<const CatalogEntry> entries = catalog.entries();
            if (entries.size() != static_cast<std::size_t>(capacity))
            {
                return AssetError::InvalidData;
            }
            for (std::size_t index = 0; index < entries.size(); ++index)
            {
                const CatalogEntry& entry = entries[index];
                CatalogRecord& record = records[index];
                record.asset_id = entry.asset_id;
                record.revision = entry.revision;
                record.is_tombstone = entry.is_tombstone;
                if (!Detail::Collection::copy_cstr(entry.type_key, record.type_key, sizeof(record.type_key))
                    || !Detail::Collection::copy_cstr(entry.format_key, record.format_key, sizeof(record.format_key))
                    || !Detail::Collection::copy_cstr(entry.layout_key, record.layout_key, sizeof(record.layout_key))
                    || !Detail::Collection::copy_cstr(entry.variant, record.variant, sizeof(record.variant))
                    || !Detail::Collection::copy_cstr(entry.relative_path, record.relative_path,
                        sizeof(record.relative_path)))
                {
                    return AssetError::InvalidData;
                }
                if (entry.dependencies.size() > static_cast<std::size_t>(kMaxDependencies))
                {
                    return AssetError::InvalidData;
                }
                record.dependency_count = static_cast<std::uint32_t>(entry.dependencies.size());
                for (std::size_t position = 0; position < entry.dependencies.size(); ++position)
                {
                    const CatalogDependency& dependency = entry.dependencies[position];
                    record.dependencies[position].asset_id = dependency.asset_id;
                    record.dependencies[position].is_hard = dependency.is_hard;
                    if (!Detail::Collection::copy_cstr(dependency.type_key, record.dependencies[position].type_key,
                            sizeof(record.dependencies[position].type_key)))
                    {
                        return AssetError::InvalidData;
                    }
                }
            }
            return AssetError::None;
        }

        // 把目录条目与群组元数据、依赖、相对路径填入一条新记录（调用方保证字段已校验）
        void fill_new_catalog_record(CatalogRecord& record, const ExportGroup& group, const GroupDeps& deps,
            const char* relative_path) noexcept
        {
            record = CatalogRecord{};
            record.asset_id = group.id;
            record.revision = group.revision;
            record.is_tombstone = false;
            (void)Detail::Collection::copy_cstr(group.type_key, record.type_key, sizeof(record.type_key));
            (void)Detail::Collection::copy_cstr(group.format_key, record.format_key, sizeof(record.format_key));
            (void)Detail::Collection::copy_cstr(group.layout_key, record.layout_key, sizeof(record.layout_key));
            (void)Detail::Collection::copy_cstr(group.variant, record.variant, sizeof(record.variant));
            (void)Detail::Collection::copy_cstr(relative_path, record.relative_path, sizeof(record.relative_path));
            record.dependency_count = deps.count;
            for (std::uint32_t index = 0; index < deps.count; ++index)
            {
                record.dependencies[index].asset_id = deps.entries[index].id;
                record.dependencies[index].is_hard = deps.entries[index].is_hard;
                (void)Detail::Collection::copy_cstr(deps.entries[index].type_key,
                    record.dependencies[index].type_key, sizeof(record.dependencies[index].type_key));
            }
        }
    } // namespace

    Result<CollectionExportSummary> export_collection(std::string_view directory,
        std::span<const CollectionExportItem> items, std::span<const CollectionReference> references,
        std::span<const std::string_view> root_temp_keys, std::span<CollectionExportedEntry> out_entries) noexcept
    {
        if (!Storage::is_valid_mount_root(directory) || !Storage::is_existing_directory(directory))
        {
            set_export_error("ID::Asset::export_collection: 目标目录路径非法或不是已存在目录");
            return AssetError::InvalidData;
        }
        if (items.empty() || items.size() > kCollectionMaxItems)
        {
            set_export_error("ID::Asset::export_collection: 条目数量为空或超过上限");
            return AssetError::InvalidData;
        }
        if (references.size() > kCollectionMaxReferences)
        {
            set_export_error("ID::Asset::export_collection: 引用数量超过上限");
            return AssetError::InvalidData;
        }
        if (root_temp_keys.empty() || root_temp_keys.size() > kCollectionMaxRoots)
        {
            set_export_error("ID::Asset::export_collection: 根数量为空或超过上限");
            return AssetError::InvalidData;
        }

        char directory_cstr[Detail::Collection::kMaxPathBufferBytes] = {};
        if (!Detail::Collection::copy_cstr(directory, directory_cstr, sizeof(directory_cstr)))
        {
            set_export_error("ID::Asset::export_collection: 目录路径过长");
            return AssetError::InvalidData;
        }

        Detail::ManagerState* const state = Detail::ManagerAccess::state(AssetManager::instance());
        if (state == nullptr)
        {
            set_export_error("ID::Asset::export_collection: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        if (state->is_draining)
        {
            set_export_error("ID::Asset::export_collection: Manager 正在关停（Draining）");
            return AssetError::Busy;
        }
        if (state->registry == nullptr)
        {
            set_export_error("ID::Asset::export_collection: Manager 注册表未建立");
            return AssetError::InvalidHandle;
        }

        AssetManager& manager = AssetManager::instance();
        const std::size_t item_count = items.size();

        ArrayGuard<ItemState> item_states{ new (std::nothrow) ItemState[item_count] };
        if (item_states.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        LeaseArrayGuard leases{ new (std::nothrow) AssetByteLease[item_count] };
        if (leases.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        ArrayGuard<ExportGroup> groups{ new (std::nothrow) ExportGroup[item_count] };
        if (groups.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        std::uint32_t group_count = 0;
        std::uint32_t deduplicated_count = 0;

        // 1) 校验条目元数据、解析句柄并派生稳定 ID / 去重
        for (std::size_t index = 0; index < item_count; ++index)
        {
            const CollectionExportItem& input = items[index];
            ItemState& item = item_states.pointer[index];

            if (!is_valid_key(input.temp_key))
            {
                set_export_error("ID::Asset::export_collection: 条目临时键非法");
                return AssetError::InvalidData;
            }
            for (std::size_t previous = 0; previous < index; ++previous)
            {
                if (std::string_view(item_states.pointer[previous].temp_key) == input.temp_key)
                {
                    set_export_error("ID::Asset::export_collection: 条目临时键重复");
                    return AssetError::InvalidData;
                }
            }
            if (!is_valid_key(input.type_key))
            {
                set_export_error("ID::Asset::export_collection: 条目类型键非法");
                return AssetError::InvalidData;
            }
            if (!input.layout_key.empty() && !is_valid_key(input.layout_key))
            {
                set_export_error("ID::Asset::export_collection: 条目布局键非法");
                return AssetError::InvalidData;
            }
            if (!is_valid_variant(input.variant))
            {
                set_export_error("ID::Asset::export_collection: 条目变体键非法");
                return AssetError::InvalidData;
            }
            if (input.revision == 0)
            {
                set_export_error("ID::Asset::export_collection: 条目修订号不得为 0");
                return AssetError::InvalidData;
            }

            std::string_view layout_key = input.layout_key.empty()
                ? std::string_view(kLayoutKeyDefault) : input.layout_key;
            std::string_view format_key = input.format_key;
            if (format_key.empty())
            {
                if (input.type_key != kTypeKeyBlob && input.type_key != kTypeKeyText)
                {
                    set_export_error("ID::Asset::export_collection: 非内置 Blob/Text 类型必须显式给出格式键");
                    return AssetError::InvalidData;
                }
                format_key = kFormatKeyIdasV1;
            }
            else if (!is_valid_key(format_key))
            {
                set_export_error("ID::Asset::export_collection: 条目格式键非法");
                return AssetError::InvalidData;
            }

            if (!input.handle.is_valid())
            {
                set_export_error("ID::Asset::export_collection: 条目句柄无效");
                return AssetError::InvalidHandle;
            }
            const AssetTypeUINT type_code = type_of(input.handle);
            if (!is_valid_type_code(type_code))
            {
                set_export_error("ID::Asset::export_collection: 句柄类型编号非法");
                return AssetError::InvalidHandle;
            }
            const std::uint32_t generation = generation_of(input.handle);
            if (generation == 0)
            {
                set_export_error("ID::Asset::export_collection: 句柄代数非法");
                return AssetError::InvalidHandle;
            }
            const std::uint32_t type_index = static_cast<std::uint32_t>(type_code);
            Detail::TypePool* const pool = state->pools[type_index];
            if (pool == nullptr)
            {
                set_export_error("ID::Asset::export_collection: 句柄类型池不存在");
                return AssetError::InvalidHandle;
            }
            Detail::HotSlot* const slot = pool->try_find(slot_of(input.handle), generation);
            if (slot == nullptr || slot->revision == nullptr)
            {
                set_export_error("ID::Asset::export_collection: 句柄无效或已卸载");
                return AssetError::InvalidHandle;
            }
            const Detail::TypeRecord* const type = Detail::find_type_by_code(*state->registry, type_index);
            if (type == nullptr)
            {
                set_export_error("ID::Asset::export_collection: 句柄类型未注册");
                return AssetError::InvalidHandle;
            }
            if (Detail::record_text(type->type_key) != input.type_key)
            {
                set_export_error("ID::Asset::export_collection: 条目类型键与句柄实际类型不一致（TypeMismatch）");
                return AssetError::TypeMismatch;
            }
            const Detail::LayoutRecord* const layout = Detail::find_layout_by_index(*type, slot->layout_index);
            if (layout == nullptr || Detail::record_text(layout->layout_key) != layout_key)
            {
                set_export_error("ID::Asset::export_collection: 条目布局键与句柄实际布局不一致（LayoutMismatch）");
                return AssetError::LayoutMismatch;
            }

            Result<AssetByteLease> acquired = manager.acquire_bytes(input.handle);
            if (!acquired)
            {
                return acquired.error();
            }
            leases.pointer[index] = std::move(acquired).value();
            const std::span<const std::byte> view = leases.pointer[index].view();

            item.handle = input.handle;
            item.revision = input.revision;
            item.has_embedded = input.has_embedded_references;
            if (!Detail::Collection::copy_cstr(input.temp_key, item.temp_key, sizeof(item.temp_key))
                || !Detail::Collection::copy_cstr(input.type_key, item.type_key, sizeof(item.type_key))
                || !Detail::Collection::copy_cstr(layout_key, item.layout_key, sizeof(item.layout_key))
                || !Detail::Collection::copy_cstr(format_key, item.format_key, sizeof(item.format_key))
                || !Detail::Collection::copy_cstr(input.variant, item.variant, sizeof(item.variant)))
            {
                set_export_error("ID::Asset::export_collection: 条目元数据键超长");
                return AssetError::InvalidData;
            }
            item.canonical = ByteView{ view.data(), view.size() };

            Detail::Collection::Digest128 digest{};
            Detail::Collection::digest_begin(digest);
            Detail::Collection::digest_u64(digest, static_cast<std::uint64_t>(std::strlen(item.type_key)));
            Detail::Collection::digest_bytes(digest, item.type_key, std::strlen(item.type_key));
            Detail::Collection::digest_u64(digest, static_cast<std::uint64_t>(std::strlen(item.layout_key)));
            Detail::Collection::digest_bytes(digest, item.layout_key, std::strlen(item.layout_key));
            Detail::Collection::digest_u64(digest, static_cast<std::uint64_t>(std::strlen(item.format_key)));
            Detail::Collection::digest_bytes(digest, item.format_key, std::strlen(item.format_key));
            Detail::Collection::digest_u64(digest, static_cast<std::uint64_t>(std::strlen(item.variant)));
            Detail::Collection::digest_bytes(digest, item.variant, std::strlen(item.variant));
            Detail::Collection::digest_u32(digest, item.revision);
            Detail::Collection::digest_u64(digest, static_cast<std::uint64_t>(item.canonical.size));
            Detail::Collection::digest_bytes(digest, item.canonical.data, item.canonical.size);
            item.base_digest = digest;

            const bool has_explicit_id = !is_empty_asset_id(input.stable_id);
            AssetId candidate = has_explicit_id
                ? input.stable_id : Detail::Collection::digest_to_asset_id(digest);
            bool assigned = false;
            for (std::uint32_t probe = 0; probe <= kMaxProbeCount; ++probe)
            {
                std::int32_t existing_group = -1;
                for (std::uint32_t group_index = 0; group_index < group_count; ++group_index)
                {
                    if (groups.pointer[group_index].id == candidate)
                    {
                        existing_group = static_cast<std::int32_t>(group_index);
                        break;
                    }
                }
                if (existing_group >= 0)
                {
                    if (group_matches_item(groups.pointer[existing_group], item)
                        && identity_matches(item_states.pointer[groups.pointer[existing_group].first_item], item))
                    {
                        item.group = existing_group;
                        item.stable_id = candidate;
                        ++deduplicated_count;
                        assigned = true;
                        break;
                    }
                    if (has_explicit_id)
                    {
                        set_export_error("ID::Asset::export_collection: 显式稳定 ID 与另一不同内容条目冲突");
                        return AssetError::InvalidData;
                    }
                    if (probe == kMaxProbeCount)
                    {
                        set_export_error("ID::Asset::export_collection: 派生稳定 ID 连续碰撞，无法分配");
                        return AssetError::InvalidData;
                    }
                    Detail::Collection::Digest128 salted = item.base_digest;
                    Detail::Collection::digest_u32(salted, probe + 1u);
                    candidate = Detail::Collection::digest_to_asset_id(salted);
                    continue;
                }

                if (group_count >= kCollectionMaxItems)
                {
                    return AssetError::CapacityExceeded;
                }
                ExportGroup& group = groups.pointer[group_count];
                group = ExportGroup{};
                group.id = candidate;
                group.first_item = static_cast<std::uint32_t>(index);
                group.revision = item.revision;
                (void)Detail::Collection::copy_cstr(item.type_key, group.type_key, sizeof(group.type_key));
                (void)Detail::Collection::copy_cstr(item.layout_key, group.layout_key, sizeof(group.layout_key));
                (void)Detail::Collection::copy_cstr(item.format_key, group.format_key, sizeof(group.format_key));
                (void)Detail::Collection::copy_cstr(item.variant, group.variant, sizeof(group.variant));
                item.stable_id = candidate;
                item.group = static_cast<std::int32_t>(group_count);
                ++group_count;
                assigned = true;
                break;
            }
            if (!assigned)
            {
                return AssetError::InvalidData;
            }
        }

        // 2) 校验并解析显式引用（临时键/外部 ID 二选一）
        ArrayGuard<ResolvedRef> resolved_refs{ new (std::nothrow) ResolvedRef[references.empty() ? 1 : references.size()] };
        if (resolved_refs.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        for (std::size_t index = 0; index < references.size(); ++index)
        {
            const CollectionReference& input = references[index];
            ResolvedRef& resolved = resolved_refs.pointer[index];

            if (!is_valid_key(input.owner_temp_key))
            {
                set_export_error("ID::Asset::export_collection: 引用方临时键非法");
                return AssetError::InvalidData;
            }
            if (!is_valid_key(input.target_type_key))
            {
                set_export_error("ID::Asset::export_collection: 引用目标类型键非法");
                return AssetError::InvalidData;
            }
            if (input.kind != CollectionReferenceKind::Meta && input.kind != CollectionReferenceKind::Embedded)
            {
                set_export_error("ID::Asset::export_collection: 引用种类非法");
                return AssetError::InvalidData;
            }

            std::int32_t owner_index = -1;
            for (std::size_t item_index = 0; item_index < item_count; ++item_index)
            {
                if (std::string_view(item_states.pointer[item_index].temp_key) == input.owner_temp_key)
                {
                    owner_index = static_cast<std::int32_t>(item_index);
                    break;
                }
            }
            if (owner_index < 0)
            {
                set_export_error("ID::Asset::export_collection: 引用方临时键不在条目集合内");
                return AssetError::InvalidData;
            }
            resolved.owner_group = item_states.pointer[owner_index].group;
            resolved.is_hard = input.is_hard;
            resolved.is_meta = input.kind == CollectionReferenceKind::Meta;
            if (!Detail::Collection::copy_cstr(input.target_type_key, resolved.target_type,
                    sizeof(resolved.target_type)))
            {
                return AssetError::InvalidData;
            }

            const bool has_temp_target = !input.target_temp_key.empty();
            const bool has_external_target = !is_empty_asset_id(input.target_id);
            if (has_temp_target == has_external_target)
            {
                set_export_error("ID::Asset::export_collection: 引用目标必须且只能在临时键与持久 ID 之间二选一");
                return AssetError::InvalidData;
            }

            if (has_temp_target)
            {
                if (!is_valid_key(input.target_temp_key))
                {
                    set_export_error("ID::Asset::export_collection: 引用目标临时键非法");
                    return AssetError::InvalidData;
                }
                std::int32_t target_index = -1;
                for (std::size_t item_index = 0; item_index < item_count; ++item_index)
                {
                    if (std::string_view(item_states.pointer[item_index].temp_key) == input.target_temp_key)
                    {
                        target_index = static_cast<std::int32_t>(item_index);
                        break;
                    }
                }
                if (target_index < 0)
                {
                    set_export_error("ID::Asset::export_collection: 引用目标临时键缺失（MissingDependency）");
                    return AssetError::MissingDependency;
                }
                const std::int32_t target_group = item_states.pointer[target_index].group;
                const ExportGroup& target = groups.pointer[target_group];
                if (std::string_view(target.type_key) != input.target_type_key)
                {
                    set_export_error("ID::Asset::export_collection: 引用目标类型键与目标条目类型不一致（TypeMismatch）");
                    return AssetError::TypeMismatch;
                }
                resolved.target_group = target_group;
                resolved.target_id = target.id;
            }
            else
            {
                if (input.is_hard)
                {
                    set_export_error("ID::Asset::export_collection: 硬依赖不能指向导出集合外的目标（MissingDependency）");
                    return AssetError::MissingDependency;
                }
                resolved.target_group = -1;
                resolved.target_id = input.target_id;
            }
        }

        // 3) 硬依赖闭包（显式根经硬 Meta 引用可达）；同时检出硬依赖环
        ArrayGuard<std::int32_t> root_groups{ new (std::nothrow) std::int32_t[kCollectionMaxRoots] };
        if (root_groups.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        std::uint32_t root_group_count = 0;
        for (const std::string_view root_key : root_temp_keys)
        {
            if (!is_valid_key(root_key))
            {
                set_export_error("ID::Asset::export_collection: 根临时键非法");
                return AssetError::InvalidData;
            }
            std::int32_t found_index = -1;
            for (std::size_t item_index = 0; item_index < item_count; ++item_index)
            {
                if (std::string_view(item_states.pointer[item_index].temp_key) == root_key)
                {
                    found_index = static_cast<std::int32_t>(item_index);
                    break;
                }
            }
            if (found_index < 0)
            {
                set_export_error("ID::Asset::export_collection: 根临时键不在条目集合内");
                return AssetError::InvalidData;
            }
            const std::int32_t root_group = item_states.pointer[found_index].group;
            groups.pointer[root_group].is_root = true;
            bool known_root = false;
            for (std::uint32_t existing = 0; existing < root_group_count; ++existing)
            {
                if (root_groups.pointer[existing] == root_group)
                {
                    known_root = true;
                    break;
                }
            }
            if (!known_root)
            {
                root_groups.pointer[root_group_count] = root_group;
                ++root_group_count;
            }
        }

        struct Adjacency
        {
            std::uint32_t   offset  = 0;
            std::uint32_t   count   = 0;
        };
        ArrayGuard<Adjacency> adjacency{ new (std::nothrow) Adjacency[group_count == 0 ? 1 : group_count] };
        ArrayGuard<std::int32_t> edges{ new (std::nothrow) std::int32_t[references.empty() ? 1 : references.size()] };
        if (adjacency.pointer == nullptr || edges.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        for (std::size_t index = 0; index < references.size(); ++index)
        {
            const ResolvedRef& ref = resolved_refs.pointer[index];
            if (!ref.is_hard || !ref.is_meta || ref.target_group < 0)
            {
                continue;
            }
            ++adjacency.pointer[ref.owner_group].count;
        }
        std::uint32_t edge_cursor = 0;
        for (std::uint32_t group_index = 0; group_index < group_count; ++group_index)
        {
            adjacency.pointer[group_index].offset = edge_cursor;
            edge_cursor += adjacency.pointer[group_index].count;
            adjacency.pointer[group_index].count = 0;
        }
        for (std::size_t index = 0; index < references.size(); ++index)
        {
            const ResolvedRef& ref = resolved_refs.pointer[index];
            if (!ref.is_hard || !ref.is_meta || ref.target_group < 0)
            {
                continue;
            }
            Adjacency& entry = adjacency.pointer[ref.owner_group];
            edges.pointer[entry.offset + entry.count] = ref.target_group;
            ++entry.count;
        }
        for (std::uint32_t group_index = 0; group_index < group_count; ++group_index)
        {
            Adjacency& entry = adjacency.pointer[group_index];
            if (entry.count <= 1)
            {
                continue;
            }
            std::int32_t* const begin = edges.pointer + entry.offset;
            std::sort(begin, begin + entry.count,
                [&groups](std::int32_t lhs, std::int32_t rhs) noexcept
                {
                    return Detail::Collection::compare_ids_order(groups.pointer[lhs].id,
                        groups.pointer[rhs].id) < 0;
                });
            std::uint32_t kept = 1;
            for (std::uint32_t cursor = 1; cursor < entry.count; ++cursor)
            {
                if (begin[cursor] != begin[kept - 1])
                {
                    begin[kept] = begin[cursor];
                    ++kept;
                }
            }
            entry.count = kept;
        }

        ArrayGuard<std::uint8_t> color{ new (std::nothrow) std::uint8_t[group_count == 0 ? 1 : group_count]() };
        struct ClosureFrame
        {
            std::uint32_t   group   = 0;
            std::uint32_t   cursor  = 0;
        };
        ArrayGuard<ClosureFrame> frames{ new (std::nothrow) ClosureFrame[group_count == 0 ? 1 : group_count] };
        ArrayGuard<std::uint32_t> closure_order{ new (std::nothrow) std::uint32_t[group_count == 0 ? 1 : group_count] };
        if (color.pointer == nullptr || frames.pointer == nullptr || closure_order.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        std::uint32_t closure_count = 0;
        for (std::uint32_t root_index = 0; root_index < root_group_count; ++root_index)
        {
            const std::uint32_t root_group = static_cast<std::uint32_t>(root_groups.pointer[root_index]);
            if (color.pointer[root_group] != 0)
            {
                continue;
            }
            closure_order.pointer[closure_count] = root_group;
            ++closure_count;
            color.pointer[root_group] = 1;
            frames.pointer[0].group = root_group;
            frames.pointer[0].cursor = 0;
            std::size_t depth = 1;
            while (depth > 0)
            {
                ClosureFrame& top = frames.pointer[depth - 1];
                const Adjacency& list = adjacency.pointer[top.group];
                if (top.cursor >= list.count)
                {
                    color.pointer[top.group] = 2;
                    --depth;
                    continue;
                }
                const std::uint32_t target = static_cast<std::uint32_t>(edges.pointer[list.offset + top.cursor]);
                ++top.cursor;
                if (color.pointer[target] == 2)
                {
                    continue;
                }
                if (color.pointer[target] == 1)
                {
                    set_export_error("ID::Asset::export_collection: 硬依赖成环（DependencyCycle）");
                    return AssetError::DependencyCycle;
                }
                closure_order.pointer[closure_count] = target;
                ++closure_count;
                color.pointer[target] = 1;
                frames.pointer[depth].group = target;
                frames.pointer[depth].cursor = 0;
                ++depth;
            }
        }

        // 4) 内嵌引用：只对可达条目判定；不支持即返回 UnsupportedOperation，不假装重写
        for (std::uint32_t order_index = 0; order_index < closure_count; ++order_index)
        {
            const std::uint32_t group_index = closure_order.pointer[order_index];
            for (std::size_t item_index = 0; item_index < item_count; ++item_index)
            {
                if (static_cast<std::uint32_t>(item_states.pointer[item_index].group) == group_index
                    && item_states.pointer[item_index].has_embedded)
                {
                    set_export_error("ID::Asset::export_collection: 条目载荷内嵌 ID 引用不支持重写（UnsupportedOperation）");
                    return AssetError::UnsupportedOperation;
                }
            }
            for (std::size_t ref_index = 0; ref_index < references.size(); ++ref_index)
            {
                const ResolvedRef& ref = resolved_refs.pointer[ref_index];
                if (static_cast<std::uint32_t>(ref.owner_group) == group_index && !ref.is_meta)
                {
                    set_export_error("ID::Asset::export_collection: 载荷内嵌 ID 引用不支持重写（UnsupportedOperation）");
                    return AssetError::UnsupportedOperation;
                }
            }
        }

        // 5) 每个可达条目的规范依赖列表（硬在前、ID 升序、按 ID 去重且硬覆盖软）
        ArrayGuard<GroupDeps> group_deps{ new (std::nothrow) GroupDeps[group_count == 0 ? 1 : group_count] };
        if (group_deps.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        for (std::uint32_t order_index = 0; order_index < closure_count; ++order_index)
        {
            const std::uint32_t group_index = closure_order.pointer[order_index];
            GroupDeps& deps = group_deps.pointer[group_index];
            deps.count = 0;
            for (std::size_t ref_index = 0; ref_index < references.size(); ++ref_index)
            {
                const ResolvedRef& ref = resolved_refs.pointer[ref_index];
                if (static_cast<std::uint32_t>(ref.owner_group) != group_index)
                {
                    continue;
                }
                const char* const type_text = ref.target_group >= 0
                    ? groups.pointer[ref.target_group].type_key : ref.target_type;
                std::uint32_t found = deps.count;
                for (std::uint32_t dep_index = 0; dep_index < deps.count; ++dep_index)
                {
                    if (deps.entries[dep_index].id == ref.target_id)
                    {
                        found = dep_index;
                        break;
                    }
                }
                if (found < deps.count)
                {
                    if (ref.is_hard)
                    {
                        deps.entries[found].is_hard = true;     // 硬依赖覆盖同名软依赖
                    }
                    continue;
                }
                if (deps.count >= kMaxDependencies)
                {
                    set_export_error("ID::Asset::export_collection: 单条目依赖数超过上限");
                    return AssetError::InvalidData;
                }
                DepEntry& target_dep = deps.entries[deps.count];
                target_dep.id = ref.target_id;
                target_dep.is_hard = ref.is_hard;
                if (!Detail::Collection::copy_cstr(type_text, target_dep.type_key, sizeof(target_dep.type_key)))
                {
                    return AssetError::InvalidData;
                }
                ++deps.count;
            }
            if (deps.count > 1)
            {
                std::sort(deps.entries, deps.entries + deps.count, &deps_less);
            }
        }

        if (out_entries.size() < static_cast<std::size_t>(closure_count))
        {
            set_export_error("ID::Asset::export_collection: 条目输出缓冲容量不足");
            return AssetError::OutOfBudget;
        }

        // 6) 读取既有目录（如果有）并检测冲突；既有条目完整保留
        CatalogRecord* old_records = nullptr;
        std::uint32_t old_count = 0;
        AssetCatalog old_catalog{};
        {
            const Storage::FileReadResult catalog_read = Storage::read_bounded_file(directory_cstr,
                kCatalogFileName, kCatalogMaxFileBytes);
            if (catalog_read.status != Storage::FileReadStatus::Missing)
            {
                const AssetError catalog_error = Detail::Collection::map_read_status(catalog_read.status);
                if (catalog_error != AssetError::None)
                {
                    delete[] catalog_read.bytes;
                    set_export_error("ID::Asset::export_collection: 既有 catalog.json 读取失败");
                    return catalog_error;
                }
                const std::span<const std::byte> catalog_bytes(catalog_read.bytes, catalog_read.size);
                Result<AssetCatalog> parsed = AssetCatalog::parse(catalog_bytes);
                delete[] catalog_read.bytes;
                if (!parsed)
                {
                    set_export_error("ID::Asset::export_collection: 既有 catalog.json 非法");
                    return parsed.error();
                }
                old_catalog = std::move(parsed).value();
                old_count = static_cast<std::uint32_t>(old_catalog.entry_count());
            }
        }
        ArrayGuard<CatalogRecord> old_guard{ old_count == 0 ? nullptr : new (std::nothrow) CatalogRecord[old_count] };
        if (old_count > 0)
        {
            if (old_guard.pointer == nullptr)
            {
                return AssetError::OutOfBudget;
            }
            const AssetError copy_error = copy_old_catalog_records(old_catalog, old_guard.pointer, old_count);
            if (copy_error != AssetError::None)
            {
                set_export_error("ID::Asset::export_collection: 既有目录条目无法复制");
                return copy_error;
            }
        }
        old_records = old_guard.pointer;

        ArrayGuard<std::uint32_t> new_only_groups{ new (std::nothrow) std::uint32_t[closure_count] };
        if (new_only_groups.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        std::uint32_t new_only_count = 0;
        for (std::uint32_t order_index = 0; order_index < closure_count; ++order_index)
        {
            const std::uint32_t group_index = closure_order.pointer[order_index];
            const ExportGroup& group = groups.pointer[group_index];
            const GroupDeps& deps = group_deps.pointer[group_index];
            char relative_path[kAssetRelativePathMaxBytes + 1] = {};
            build_item_rel_path(group.id, relative_path);
            if (!is_valid_asset_relative_path(relative_path))
            {
                return AssetError::InvalidData;
            }

            const CatalogEntry* const existing = find_old_entry(old_catalog, group.id);
            if (existing != nullptr)
            {
                if (!catalog_entry_matches_group(*existing, group, deps, relative_path))
                {
                    set_export_error("ID::Asset::export_collection: 稳定 ID 与既有目录条目冲突，不覆盖旧快照内容");
                    return AssetError::InvalidData;
                }
                continue;
            }
            for (const CatalogEntry& old_entry : old_catalog.entries())
            {
                if (!old_entry.is_tombstone && old_entry.asset_id != group.id
                    && old_entry.relative_path == std::string_view(relative_path))
                {
                    set_export_error("ID::Asset::export_collection: 条目文件路径与既有目录条目冲突");
                    return AssetError::InvalidData;
                }
            }
            new_only_groups.pointer[new_only_count] = group_index;
            ++new_only_count;
        }

        const std::uint32_t final_count = old_count + new_only_count;
        if (final_count > kCatalogMaxEntries || final_count == 0)
        {
            if (final_count > kCatalogMaxEntries)
            {
                return AssetError::CapacityExceeded;
            }
            return AssetError::InvalidData;
        }
        ArrayGuard<CatalogRecord> final_records{ new (std::nothrow) CatalogRecord[final_count] };
        if (final_records.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        for (std::uint32_t index = 0; index < old_count; ++index)
        {
            final_records.pointer[index] = old_records[index];
        }
        for (std::uint32_t index = 0; index < new_only_count; ++index)
        {
            const std::uint32_t group_index = new_only_groups.pointer[index];
            const ExportGroup& group = groups.pointer[group_index];
            char relative_path[kAssetRelativePathMaxBytes + 1] = {};
            build_item_rel_path(group.id, relative_path);
            fill_new_catalog_record(final_records.pointer[old_count + index], group,
                group_deps.pointer[group_index], relative_path);
        }

        // 7) 逐项写出（或复用同内容既有文件）；任何失败经 CreatedFileSet 回滚本次新写出的文件
        CreatedFileSet created{};
        created.capacity = closure_count;
        created.buffer = new (std::nothrow) char[static_cast<std::size_t>(closure_count) * Detail::Collection::kMaxPathBufferBytes];
        if (created.buffer == nullptr)
        {
            return AssetError::OutOfBudget;
        }

        CollectionExportSummary summary{};
        summary.deduplicated_item_count = deduplicated_count;
        summary.published_entry_count = final_count;

        for (std::uint32_t order_index = 0; order_index < closure_count; ++order_index)
        {
            const std::uint32_t group_index = closure_order.pointer[order_index];
            const ExportGroup& group = groups.pointer[group_index];
            const GroupDeps& deps = group_deps.pointer[group_index];
            const AssetHandle handle = item_states.pointer[group.first_item].handle;

            SaveOptions options{};
            options.format_key = std::string_view(group.format_key);
            options.variant = std::string_view(group.variant);
            options.asset_id = group.id;
            options.revision = group.revision;
            DependencyDesc dependency_descs[kMaxDependencies] = {};
            AssetIdHex dependency_hex[kMaxDependencies] = {};
            for (std::uint32_t dep_index = 0; dep_index < deps.count; ++dep_index)
            {
                dependency_hex[dep_index] = format_asset_id_hex(deps.entries[dep_index].id);
                dependency_descs[dep_index].id = std::string_view(dependency_hex[dep_index].text, kAssetIdBytes * 2);
                dependency_descs[dep_index].type_key = std::string_view(deps.entries[dep_index].type_key);
                dependency_descs[dep_index].is_hard = deps.entries[dep_index].is_hard;
            }
            options.dependencies = deps.count == 0
                ? std::span<const DependencyDesc>{}
                : std::span<const DependencyDesc>(dependency_descs, deps.count);

            Result<std::size_t> size_result = manager.save_size(handle, options);
            if (!size_result)
            {
                return size_result.error();
            }
            const std::size_t entry_size = size_result.value();
            if (entry_size > kCollectionMaxEntryBytes)
            {
                set_export_error("ID::Asset::export_collection: 单个条目写出字节超过上限");
                return AssetError::OutOfBudget;
            }

            ArrayGuard<std::byte> entry_bytes{
                entry_size == 0 ? nullptr : new (std::nothrow) std::byte[entry_size]
            };
            if (entry_size > 0 && entry_bytes.pointer == nullptr)
            {
                return AssetError::OutOfBudget;
            }
            Result<std::size_t> saved = manager.save_to_memory(handle,
                std::span<std::byte>(entry_bytes.pointer, entry_size), options);
            if (!saved)
            {
                return saved.error();
            }
            if (saved.value() != entry_size)
            {
                set_export_error("ID::Asset::export_collection: 写出字节数与预计长度不一致");
                return AssetError::InvalidData;
            }

            char relative_path[kAssetRelativePathMaxBytes + 1] = {};
            build_item_rel_path(group.id, relative_path);
            const std::string_view relative_view(relative_path);

            const Storage::FileReadResult existing = Storage::read_bounded_file(directory_cstr,
                relative_view, kCollectionMaxEntryBytes);
            if (existing.status == Storage::FileReadStatus::Ok)
            {
                const bool identical = existing.size == entry_size
                    && (entry_size == 0
                        || (existing.bytes != nullptr
                            && std::memcmp(existing.bytes, entry_bytes.pointer, entry_size) == 0));
                delete[] existing.bytes;
                if (!identical)
                {
                    set_export_error("ID::Asset::export_collection: 既有条目文件内容不同，不覆盖旧快照内容");
                    return AssetError::InvalidData;
                }
                ++summary.reused_entry_count;
                continue;
            }
            delete[] existing.bytes;
            if (existing.status != Storage::FileReadStatus::Missing)
            {
                const AssetError read_error = Detail::Collection::map_read_status(existing.status);
                set_export_error("ID::Asset::export_collection: 既有条目文件检查失败");
                return read_error;
            }

            char absolute_path[Detail::Collection::kMaxPathBufferBytes] = {};
            std::size_t absolute_length = 0;
            if (!Detail::Collection::join_path(directory, relative_view, absolute_path,
                    sizeof(absolute_path), absolute_length))
            {
                set_export_error("ID::Asset::export_collection: 条目绝对路径过长");
                return AssetError::InvalidData;
            }
            const std::string_view absolute_view(absolute_path, absolute_length);
            if (!Storage::is_valid_write_path(absolute_view))
            {
                set_export_error("ID::Asset::export_collection: 条目绝对路径非法");
                return AssetError::InvalidData;
            }
            const Storage::FileWriteStatus write_status = Storage::write_file_atomic(absolute_view,
                ByteView{ entry_bytes.pointer, entry_size });
            if (write_status == Storage::FileWriteStatus::InvalidPath)
            {
                return AssetError::InvalidData;
            }
            if (write_status != Storage::FileWriteStatus::Ok)
            {
                set_export_error("ID::Asset::export_collection: 条目文件写出失败");
                return AssetError::IoError;
            }
            if (!created.add(absolute_view))
            {
                (void)Detail::Collection::remove_file_utf8(absolute_view);
                return AssetError::OutOfBudget;
            }
            ++summary.written_entry_count;
            summary.written_bytes += entry_size;
        }

        // 8) 唯一可见提交点：原子发布 catalog.json
        Result<void> published = write_catalog_file(directory,
            std::span<const CatalogRecord>(final_records.pointer, final_count));
        if (!published)
        {
            set_export_error("ID::Asset::export_collection: catalog.json 原子发布失败，已回滚本次新写出的文件");
            return published.error();
        }
        created.committed = true;

        for (std::uint32_t order_index = 0; order_index < closure_count; ++order_index)
        {
            const std::uint32_t group_index = closure_order.pointer[order_index];
            const ExportGroup& group = groups.pointer[group_index];
            CollectionExportedEntry& out = out_entries[order_index];
            out = CollectionExportedEntry{};
            const ItemState& first_item = item_states.pointer[group.first_item];
            (void)Detail::Collection::copy_cstr(first_item.temp_key, out.temp_key, sizeof(out.temp_key));
            out.asset_id = group.id;
            build_item_rel_path(group.id, out.relative_path);
            (void)Detail::Collection::copy_cstr(group.type_key, out.type_key, sizeof(out.type_key));
            (void)Detail::Collection::copy_cstr(group.format_key, out.format_key, sizeof(out.format_key));
            (void)Detail::Collection::copy_cstr(group.layout_key, out.layout_key, sizeof(out.layout_key));
            (void)Detail::Collection::copy_cstr(group.variant, out.variant, sizeof(out.variant));
            out.revision = group.revision;
            out.is_root = group.is_root;
        }
        return summary;
    }
} // namespace ID::Asset
