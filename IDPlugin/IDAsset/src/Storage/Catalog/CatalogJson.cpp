#include "Storage/Catalog/CatalogJson.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <optional>
#include <string_view>

#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Storage/AssetSource.hpp"
#include "IDJsonBuilder.hpp"
#include "IDJsonDocument.hpp"
#include "IDJsonParser.hpp"
#include "IDJsonValue.hpp"

/**
 *  IDAsset 内部：`catalog.json` 的 IDJson 构建与严格解析实现。
 *
 *  确定性写出：条目按 ID 字节升序；字段顺序固定为
 *  id/type/format/layout/variant/path/revision/deleted/dependencies；依赖排序键为
 *  （硬在前、ID 升序、类型键升序）后按 ID 去重（硬覆盖软）；无时间戳与随机量。
 *
 *  严格读回：根对象只允许 catalog_version 与 entries；条目必须给出全部九个字段；条目与依赖都必须
 *  严格有序（重复 ID/依赖被拒绝）；tombstone 的路径与依赖必须为空；全部字符串由 IDJson 解析。
 */

namespace ID::Asset
{
    namespace
    {
        constexpr std::string_view kRootKeys[] = { "catalog_version", "entries" };

        constexpr std::string_view kEntryKeys[] = {
            "id", "type", "format", "layout", "variant", "path", "revision", "deleted", "dependencies"
        };

        constexpr std::string_view kDependencyKeys[] = { "id", "type", "strength" };

        struct TextArrayGuard
        {
            char* pointer = nullptr;

            ~TextArrayGuard() noexcept
            {
                delete[] pointer;
            }
        };

        template <typename T>
        struct ArrayGuard
        {
            T* pointer = nullptr;

            ~ArrayGuard() noexcept
            {
                delete[] pointer;
            }
        };

        int compare_ids(const AssetId& lhs, const AssetId& rhs) noexcept
        {
            return std::memcmp(lhs.bytes, rhs.bytes, kAssetIdBytes);
        }

        std::size_t bounded_text_length(const char* text, std::size_t capacity) noexcept
        {
            if (text == nullptr)
            {
                return capacity;
            }
            std::size_t length = 0;
            while (length < capacity && text[length] != '\0')
            {
                ++length;
            }
            return length;
        }

        bool is_allowed_key(const std::string_view* allowed, std::size_t count, std::string_view key) noexcept
        {
            for (std::size_t index = 0; index < count; ++index)
            {
                if (allowed[index] == key)
                {
                    return true;
                }
            }
            return false;
        }

        bool validate_object_keys(const Json::JsonValue& value, const std::string_view* allowed,
            std::size_t count) noexcept
        {
            if (!value.is_object())
            {
                return false;
            }
            for (const Json::Detail::ObjectEntry* entry = value.members_begin();
                 entry != value.members_end(); ++entry)
            {
                const std::string_view key(entry->key, entry->key_length);
                if (!is_allowed_key(allowed, count, key))
                {
                    return false;
                }
            }
            return true;
        }

        AssetError map_build_error(Json::JsonBuildError error) noexcept
        {
            switch (error)
            {
            case Json::JsonBuildError::none:
                return AssetError::None;
            case Json::JsonBuildError::out_of_memory:
            case Json::JsonBuildError::not_initialized:
                return AssetError::OutOfBudget;
            default:
                return AssetError::InvalidData;
            }
        }

        // 写出时规范化后的依赖（指向调用方输入记录内的字符串）
        struct CanonicalDependency
        {
            AssetId             asset_id{};
            std::string_view    type_key{};
            bool                is_hard = true;
        };

        bool dependency_less(const CanonicalDependency& lhs, const CanonicalDependency& rhs) noexcept
        {
            if (lhs.is_hard != rhs.is_hard)
            {
                return lhs.is_hard;
            }
            const int id_order = compare_ids(lhs.asset_id, rhs.asset_id);
            if (id_order != 0)
            {
                return id_order < 0;
            }
            return lhs.type_key < rhs.type_key;
        }

        /**
         *  @brief 规范化一条记录的依赖：校验、按（硬、ID、类型键）排序并按 ID 去重（硬覆盖软）
         *  @return 成功返回 None 并写入 out_count；字段非法返回 InvalidData
         */
        AssetError canonicalize_dependencies(const CatalogRecord& record, CanonicalDependency* sorted,
            std::uint32_t& out_count) noexcept
        {
            out_count = 0;
            if (record.dependency_count > static_cast<std::uint32_t>(kMaxDependencies))
            {
                return AssetError::InvalidData;
            }

            std::uint32_t gathered = 0;
            for (std::uint32_t index = 0; index < record.dependency_count; ++index)
            {
                const CatalogRecordDependency& dependency = record.dependencies[index];
                if (is_empty_asset_id(dependency.asset_id))
                {
                    return AssetError::InvalidData;
                }
                const std::size_t type_length = bounded_text_length(dependency.type_key, sizeof(dependency.type_key));
                if (type_length == 0 || type_length >= sizeof(dependency.type_key))
                {
                    return AssetError::InvalidData;
                }
                const std::string_view type_key(dependency.type_key, type_length);
                if (!is_valid_key(type_key))
                {
                    return AssetError::InvalidData;
                }
                sorted[gathered].asset_id = dependency.asset_id;
                sorted[gathered].type_key = type_key;
                sorted[gathered].is_hard = dependency.is_hard;
                ++gathered;
            }

            for (std::uint32_t index = 1; index < gathered; ++index)
            {
                const CanonicalDependency value = sorted[index];
                std::uint32_t cursor = index;
                while (cursor > 0 && dependency_less(value, sorted[cursor - 1]))
                {
                    sorted[cursor] = sorted[cursor - 1];
                    --cursor;
                }
                sorted[cursor] = value;
            }

            std::uint32_t kept = 0;
            for (std::uint32_t index = 0; index < gathered; ++index)
            {
                bool duplicate = false;
                for (std::uint32_t previous = 0; previous < kept; ++previous)
                {
                    if (sorted[previous].asset_id == sorted[index].asset_id)
                    {
                        duplicate = true;       // 硬依赖已排在软依赖之前，先到者胜出
                        break;
                    }
                }
                if (!duplicate)
                {
                    sorted[kept] = sorted[index];
                    ++kept;
                }
            }
            out_count = kept;
            return AssetError::None;
        }
    } // namespace

    namespace Detail
    {
        AssetError build_catalog_json(std::span<const CatalogRecord> records, char*& out_text,
            std::size_t& out_size) noexcept
        {
            out_text = nullptr;
            out_size = 0;
            if (records.size() > static_cast<std::size_t>(kCatalogMaxEntries))
            {
                return AssetError::InvalidData;
            }

            const std::size_t count = records.size();
            ArrayGuard<std::size_t> order{ new (std::nothrow) std::size_t[count == 0 ? 1 : count] };
            if (order.pointer == nullptr)
            {
                return AssetError::OutOfBudget;
            }
            for (std::size_t index = 0; index < count; ++index)
            {
                order.pointer[index] = index;
                if (is_empty_asset_id(records[index].asset_id))
                {
                    return AssetError::InvalidData;
                }
            }
            std::sort(order.pointer, order.pointer + count,
                [&records](std::size_t lhs, std::size_t rhs) noexcept
                {
                    return compare_ids(records[lhs].asset_id, records[rhs].asset_id) < 0;
                });
            for (std::size_t index = 1; index < count; ++index)
            {
                if (compare_ids(records[order.pointer[index - 1]].asset_id, records[order.pointer[index]].asset_id) == 0)
                {
                    return AssetError::InvalidData;     // 重复 ID
                }
            }

            Json::JsonBuilder builder;
            if (!builder.is_ready())
            {
                return AssetError::OutOfBudget;
            }
            AssetError error = map_build_error(builder.open_object());
            if (error != AssetError::None
                || (error = map_build_error(builder.key("catalog_version"))) != AssetError::None
                || (error = map_build_error(builder.integer(static_cast<std::int64_t>(kCatalogVersion)))) != AssetError::None
                || (error = map_build_error(builder.key("entries"))) != AssetError::None
                || (error = map_build_error(builder.open_array())) != AssetError::None)
            {
                return error;
            }

            std::uint32_t canonical_count = 0;
            CanonicalDependency canonical[kMaxDependencies] = {};
            for (std::size_t position = 0; position < count; ++position)
            {
                const CatalogRecord& record = records[order.pointer[position]];

                const std::size_t type_length = bounded_text_length(record.type_key, sizeof(record.type_key));
                const std::size_t format_length = bounded_text_length(record.format_key, sizeof(record.format_key));
                const std::size_t layout_length = bounded_text_length(record.layout_key, sizeof(record.layout_key));
                const std::size_t variant_length = bounded_text_length(record.variant, sizeof(record.variant));
                const std::size_t path_length =
                    bounded_text_length(record.relative_path, sizeof(record.relative_path));
                if (type_length == 0 || type_length >= sizeof(record.type_key)
                    || format_length >= sizeof(record.format_key) || layout_length >= sizeof(record.layout_key)
                    || variant_length >= sizeof(record.variant) || path_length >= sizeof(record.relative_path))
                {
                    return AssetError::InvalidData;     // 缺少结尾 NUL
                }

                const std::string_view type_key(record.type_key, type_length);
                const std::string_view format_key(record.format_key, format_length);
                const std::string_view layout_key(record.layout_key, layout_length);
                const std::string_view variant(record.variant, variant_length);
                const std::string_view relative_path(record.relative_path, path_length);
                if (!is_valid_key(type_key))
                {
                    return AssetError::InvalidData;
                }
                if (record.is_tombstone)
                {
                    if (!format_key.empty() || !layout_key.empty() || !variant.empty()
                        || !relative_path.empty() || record.dependency_count != 0)
                    {
                        return AssetError::InvalidData;     // tombstone 只带 ID、类型与修订
                    }
                }
                else
                {
                    if (!is_valid_key(format_key) || !is_valid_key(layout_key) || !is_valid_variant(variant)
                        || !is_valid_asset_relative_path(relative_path))
                    {
                        return AssetError::InvalidData;
                    }
                }
                if (record.revision == 0)
                {
                    return AssetError::InvalidData;
                }
                error = canonicalize_dependencies(record, canonical, canonical_count);
                if (error != AssetError::None)
                {
                    return error;
                }

                const AssetIdHex id_hex = format_asset_id_hex(record.asset_id);
                if ((error = map_build_error(builder.open_object())) != AssetError::None
                    || (error = map_build_error(builder.key("id"))) != AssetError::None
                    || (error = map_build_error(builder.string(std::string_view(id_hex.text, kAssetIdBytes * 2)))) != AssetError::None
                    || (error = map_build_error(builder.key("type"))) != AssetError::None
                    || (error = map_build_error(builder.string(type_key))) != AssetError::None
                    || (error = map_build_error(builder.key("format"))) != AssetError::None
                    || (error = map_build_error(builder.string(format_key))) != AssetError::None
                    || (error = map_build_error(builder.key("layout"))) != AssetError::None
                    || (error = map_build_error(builder.string(layout_key))) != AssetError::None
                    || (error = map_build_error(builder.key("variant"))) != AssetError::None
                    || (error = map_build_error(builder.string(variant))) != AssetError::None
                    || (error = map_build_error(builder.key("path"))) != AssetError::None
                    || (error = map_build_error(builder.string(relative_path))) != AssetError::None
                    || (error = map_build_error(builder.key("revision"))) != AssetError::None
                    || (error = map_build_error(builder.integer(static_cast<std::int64_t>(record.revision)))) != AssetError::None
                    || (error = map_build_error(builder.key("deleted"))) != AssetError::None
                    || (error = map_build_error(builder.boolean(record.is_tombstone))) != AssetError::None
                    || (error = map_build_error(builder.key("dependencies"))) != AssetError::None
                    || (error = map_build_error(builder.open_array())) != AssetError::None)
                {
                    return error;
                }

                for (std::uint32_t index = 0; index < canonical_count; ++index)
                {
                    const AssetIdHex dependency_hex = format_asset_id_hex(canonical[index].asset_id);
                    if ((error = map_build_error(builder.open_object())) != AssetError::None
                        || (error = map_build_error(builder.key("id"))) != AssetError::None
                        || (error = map_build_error(builder.string(std::string_view(dependency_hex.text, kAssetIdBytes * 2)))) != AssetError::None
                        || (error = map_build_error(builder.key("type"))) != AssetError::None
                        || (error = map_build_error(builder.string(canonical[index].type_key))) != AssetError::None
                        || (error = map_build_error(builder.key("strength"))) != AssetError::None
                        || (error = map_build_error(builder.integer(canonical[index].is_hard ? 1 : 0))) != AssetError::None
                        || (error = map_build_error(builder.close())) != AssetError::None)
                    {
                        return error;
                    }
                }

                if ((error = map_build_error(builder.close())) != AssetError::None
                    || (error = map_build_error(builder.close())) != AssetError::None)
                {
                    return error;
                }
            }

            if ((error = map_build_error(builder.close())) != AssetError::None
                || (error = map_build_error(builder.close())) != AssetError::None)
            {
                return error;
            }

            Json::JsonWriteError write_error = Json::JsonWriteError::none;
            const std::size_t needed = builder.serialize(nullptr, 0, Json::JsonWriteOptions{}, &write_error);
            if (write_error != Json::JsonWriteError::none || needed == 0)
            {
                return AssetError::OutOfBudget;
            }
            if (needed > kCatalogMaxFileBytes)
            {
                return AssetError::InvalidData;
            }
            TextArrayGuard buffer{ new (std::nothrow) char[needed + 1u] };
            if (buffer.pointer == nullptr)
            {
                return AssetError::OutOfBudget;
            }
            write_error = Json::JsonWriteError::none;
            const std::size_t written = builder.serialize(buffer.pointer, needed + 1u,
                Json::JsonWriteOptions{}, &write_error);
            if (write_error != Json::JsonWriteError::none || written != needed)
            {
                return AssetError::InvalidData;
            }
            out_text = buffer.pointer;
            out_size = written;
            buffer.pointer = nullptr;
            return AssetError::None;
        }

        AssetError parse_catalog_snapshot(std::span<const std::byte> bytes, CatalogImpl*& out_impl) noexcept
        {
            out_impl = nullptr;
            if (bytes.data() == nullptr || bytes.size() == 0)
            {
                return AssetError::InvalidData;
            }
            if (bytes.size() > kCatalogMaxFileBytes)
            {
                return AssetError::OutOfBudget;
            }

            Json::JsonDocument document;
            if (!document.is_ready())
            {
                return AssetError::OutOfBudget;
            }
            Json::JsonParseError parse_error{};
            const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            if (Json::parse(document, text, &parse_error) != Json::JsonError::none)
            {
                return AssetError::InvalidData;
            }

            const Json::JsonValue& root = document.root();
            if (!validate_object_keys(root, kRootKeys, sizeof(kRootKeys) / sizeof(kRootKeys[0])))
            {
                return AssetError::InvalidData;
            }
            const Json::JsonValue* const version_value = root.find("catalog_version");
            const Json::JsonValue* const entries_value = root.find("entries");
            if (version_value == nullptr || !version_value->is_int()
                || version_value->as_int64() != static_cast<std::int64_t>(kCatalogVersion))
            {
                return AssetError::InvalidData;
            }
            if (entries_value == nullptr || !entries_value->is_array())
            {
                return AssetError::InvalidData;
            }
            const std::size_t count = entries_value->size();
            if (count > static_cast<std::size_t>(kCatalogMaxEntries))
            {
                return AssetError::InvalidData;
            }

            // 第一遍：只统计依赖总数，便于一次分配临时数组
            std::uint64_t total_dependencies = 0;
            for (std::size_t index = 0; index < count; ++index)
            {
                const Json::JsonValue& entry_value = (*entries_value)[index];
                if (!validate_object_keys(entry_value, kEntryKeys, sizeof(kEntryKeys) / sizeof(kEntryKeys[0])))
                {
                    return AssetError::InvalidData;
                }
                const Json::JsonValue* const dependencies_value = entry_value.find("dependencies");
                if (dependencies_value == nullptr || !dependencies_value->is_array())
                {
                    return AssetError::InvalidData;
                }
                if (dependencies_value->size() > static_cast<std::size_t>(kMaxDependencies))
                {
                    return AssetError::InvalidData;
                }
                total_dependencies += dependencies_value->size();
            }
            if (total_dependencies > static_cast<std::uint64_t>(kCatalogMaxEntries) * kMaxDependencies)
            {
                return AssetError::InvalidData;
            }

            ArrayGuard<CatalogEntry> temp_entries{ count == 0 ? nullptr : new (std::nothrow) CatalogEntry[count] };
            if (count != 0 && temp_entries.pointer == nullptr)
            {
                return AssetError::OutOfBudget;
            }
            ArrayGuard<CatalogDependency> temp_dependencies{
                total_dependencies == 0
                    ? nullptr
                    : new (std::nothrow) CatalogDependency[static_cast<std::size_t>(total_dependencies)]
            };
            if (total_dependencies != 0 && temp_dependencies.pointer == nullptr)
            {
                return AssetError::OutOfBudget;
            }

            std::size_t dependency_cursor = 0;
            for (std::size_t index = 0; index < count; ++index)
            {
                const Json::JsonValue& entry_value = (*entries_value)[index];

                const Json::JsonValue* const id_value = entry_value.find("id");
                const Json::JsonValue* const type_value = entry_value.find("type");
                const Json::JsonValue* const format_value = entry_value.find("format");
                const Json::JsonValue* const layout_value = entry_value.find("layout");
                const Json::JsonValue* const variant_value = entry_value.find("variant");
                const Json::JsonValue* const path_value = entry_value.find("path");
                const Json::JsonValue* const revision_value = entry_value.find("revision");
                const Json::JsonValue* const deleted_value = entry_value.find("deleted");
                const Json::JsonValue* const dependencies_value = entry_value.find("dependencies");
                if (id_value == nullptr || !id_value->is_string()
                    || type_value == nullptr || !type_value->is_string()
                    || format_value == nullptr || !format_value->is_string()
                    || layout_value == nullptr || !layout_value->is_string()
                    || variant_value == nullptr || !variant_value->is_string()
                    || path_value == nullptr || !path_value->is_string()
                    || revision_value == nullptr || !revision_value->is_int()
                    || deleted_value == nullptr || !deleted_value->is_bool()
                    || dependencies_value == nullptr || !dependencies_value->is_array())
                {
                    return AssetError::InvalidData;
                }

                const std::optional<AssetId> asset_id = parse_asset_id_hex(id_value->as_string());
                if (!asset_id.has_value() || is_empty_asset_id(*asset_id))
                {
                    return AssetError::InvalidData;
                }
                if (index > 0 && compare_ids(temp_entries.pointer[index - 1].asset_id, *asset_id) >= 0)
                {
                    return AssetError::InvalidData;     // 条目未按 ID 严格升序（含重复 ID）
                }

                const std::int64_t revision_raw = revision_value->as_int64();
                if (revision_raw < 1 || revision_raw > static_cast<std::int64_t>(0xFFFFFFFFu))
                {
                    return AssetError::InvalidData;
                }
                const std::string_view type_key = type_value->as_string();
                const std::string_view format_key = format_value->as_string();
                const std::string_view layout_key = layout_value->as_string();
                const std::string_view variant = variant_value->as_string();
                const std::string_view relative_path = path_value->as_string();
                const bool is_tombstone = deleted_value->as_bool();
                if (!is_valid_key(type_key))
                {
                    return AssetError::InvalidData;
                }
                if (is_tombstone)
                {
                    if (!format_key.empty() || !layout_key.empty() || !variant.empty() || !relative_path.empty()
                        || dependencies_value->size() != 0)
                    {
                        return AssetError::InvalidData;
                    }
                }
                else
                {
                    if (!is_valid_key(format_key) || !is_valid_key(layout_key) || !is_valid_variant(variant)
                        || !is_valid_asset_relative_path(relative_path))
                    {
                        return AssetError::InvalidData;
                    }
                }

                const std::size_t dependency_begin = dependency_cursor;
                const std::size_t dependency_size = dependencies_value->size();
                bool has_previous = false;
                bool previous_is_hard = true;
                AssetId previous_id{};
                for (std::size_t position = 0; position < dependency_size; ++position)
                {
                    const Json::JsonValue& dependency_value = (*dependencies_value)[position];
                    if (!validate_object_keys(dependency_value, kDependencyKeys,
                            sizeof(kDependencyKeys) / sizeof(kDependencyKeys[0])))
                    {
                        return AssetError::InvalidData;
                    }
                    const Json::JsonValue* const dependency_id = dependency_value.find("id");
                    const Json::JsonValue* const dependency_type = dependency_value.find("type");
                    const Json::JsonValue* const dependency_strength = dependency_value.find("strength");
                    if (dependency_id == nullptr || !dependency_id->is_string()
                        || dependency_type == nullptr || !dependency_type->is_string()
                        || dependency_strength == nullptr || !dependency_strength->is_int())
                    {
                        return AssetError::InvalidData;
                    }
                    const std::optional<AssetId> dependency_asset_id =
                        parse_asset_id_hex(dependency_id->as_string());
                    if (!dependency_asset_id.has_value() || is_empty_asset_id(*dependency_asset_id))
                    {
                        return AssetError::InvalidData;
                    }
                    const std::string_view dependency_type_key = dependency_type->as_string();
                    if (!is_valid_key(dependency_type_key))
                    {
                        return AssetError::InvalidData;
                    }
                    const std::int64_t strength = dependency_strength->as_int64();
                    if (strength != 0 && strength != 1)
                    {
                        return AssetError::InvalidData;
                    }
                    const bool is_hard = strength == 1;
                    if (has_previous)
                    {
                        if (is_hard && !previous_is_hard)
                        {
                            return AssetError::InvalidData;     // 软依赖之后出现硬依赖：未按硬在前排序
                        }
                        if (is_hard == previous_is_hard && compare_ids(previous_id, *dependency_asset_id) >= 0)
                        {
                            return AssetError::InvalidData;     // 同组未按 ID 严格升序（含重复依赖）
                        }
                    }
                    has_previous = true;
                    previous_is_hard = is_hard;
                    previous_id = *dependency_asset_id;

                    CatalogDependency& target = temp_dependencies.pointer[dependency_cursor];
                    target.asset_id = *dependency_asset_id;
                    target.type_key = dependency_type_key;
                    target.is_hard = is_hard;
                    ++dependency_cursor;
                }

                CatalogEntry& entry = temp_entries.pointer[index];
                entry.asset_id = *asset_id;
                entry.type_key = type_key;
                entry.format_key = format_key;
                entry.layout_key = layout_key;
                entry.variant = variant;
                entry.relative_path = relative_path;
                entry.revision = static_cast<std::uint32_t>(revision_raw);
                entry.is_tombstone = is_tombstone;
                entry.dependencies = dependency_size == 0
                    ? std::span<const CatalogDependency>{}
                    : std::span<const CatalogDependency>(temp_dependencies.pointer + dependency_begin, dependency_size);
            }

            CatalogImpl* const snapshot =
                build_catalog_snapshot(temp_entries.pointer, count);
            if (snapshot == nullptr)
            {
                return AssetError::OutOfBudget;
            }
            out_impl = snapshot;
            return AssetError::None;
        }
    } // namespace Detail
} // namespace ID::Asset
