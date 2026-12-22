#include "Storage/Idas.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "IDJsonBuilder.hpp"
#include "IDJsonParser.hpp"
#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：IDAS v1 容器字节读写、META/DESC JSON 与 CRC-32/ISO-HDLC。
 *
 *  不变量：
 *  1. 写入顺序与填充固定：头 64 → 块表 3×48 → 16 字节对齐的 META/DESC/DATA，保留字段与填充字节清零；
 *  2. 读取先做全部范围/乘法/加法/对齐/覆盖检查，再校验必需块 CRC、解码长度与 META/DESC 语义；
 *     未知可选块跳过，未知必需块或保留标志位拒绝；
 *  3. 不把文件字节强转成 C++ 对象：META/DESC 用 IDJson 解析，DATA 以 ByteView 暴露给类型策略。
 */

namespace ID::Asset
{
    namespace
    {
        constexpr std::uint32_t make_crc_table_entry(std::uint32_t index) noexcept
        {
            std::uint32_t value = index;
            for (int bit = 0; bit < 8; ++bit)
            {
                value = (value & 1u) != 0 ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
            }
            return value;
        }

        constexpr std::array<std::uint32_t, 256> make_crc_table() noexcept
        {
            std::array<std::uint32_t, 256> table{};
            for (std::uint32_t index = 0; index < 256; ++index)
            {
                table[index] = make_crc_table_entry(index);
            }
            return table;
        }

        inline constexpr std::array<std::uint32_t, 256> kCrcTable = make_crc_table();

        void write_u16_le(std::byte* destination, std::uint16_t value) noexcept
        {
            destination[0] = static_cast<std::byte>(value & 0xFFu);
            destination[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
        }

        void write_u32_le(std::byte* destination, std::uint32_t value) noexcept
        {
            destination[0] = static_cast<std::byte>(value & 0xFFu);
            destination[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
            destination[2] = static_cast<std::byte>((value >> 16) & 0xFFu);
            destination[3] = static_cast<std::byte>((value >> 24) & 0xFFu);
        }

        void write_u64_le(std::byte* destination, std::uint64_t value) noexcept
        {
            for (std::uint32_t index = 0; index < 8; ++index)
            {
                destination[index] = static_cast<std::byte>((value >> (index * 8u)) & 0xFFu);
            }
        }

        std::uint16_t read_u16_le(const std::byte* source) noexcept
        {
            return static_cast<std::uint16_t>(static_cast<std::uint32_t>(source[0])
                | (static_cast<std::uint32_t>(source[1]) << 8));
        }

        std::uint32_t read_u32_le(const std::byte* source) noexcept
        {
            return static_cast<std::uint32_t>(source[0])
                | (static_cast<std::uint32_t>(source[1]) << 8)
                | (static_cast<std::uint32_t>(source[2]) << 16)
                | (static_cast<std::uint32_t>(source[3]) << 24);
        }

        std::uint64_t read_u64_le(const std::byte* source) noexcept
        {
            std::uint64_t value = 0;
            for (std::uint32_t index = 0; index < 8; ++index)
            {
                value |= static_cast<std::uint64_t>(static_cast<unsigned>(source[index])) << (index * 8u);
            }
            return value;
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

        bool validate_dependency_id(std::string_view id) noexcept
        {
            if (id.empty() || id.size() > kMaxDependencyFieldBytes)
            {
                return false;
            }
            for (const char ch : id)
            {
                const unsigned char value = static_cast<unsigned char>(ch);
                if (value < 0x20u || value == 0x7Fu)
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

        AssetError serialize_builder_text(const Json::JsonBuilder& builder, char*& out_text,
                                          std::size_t& out_size) noexcept
        {
            Json::JsonWriteError write_error = Json::JsonWriteError::none;
            const std::size_t needed = builder.serialize(nullptr, 0, Json::JsonWriteOptions{}, &write_error);
            if (write_error != Json::JsonWriteError::none || needed == 0)
            {
                return (write_error == Json::JsonWriteError::non_finite_number)
                    ? AssetError::InvalidData
                    : AssetError::OutOfBudget;
            }
            if (needed > kIdasMaxMetaBytes)
            {
                return AssetError::InvalidData;
            }
            char* buffer = new (std::nothrow) char[needed + 1u];
            if (buffer == nullptr)
            {
                return AssetError::OutOfBudget;
            }
            write_error = Json::JsonWriteError::none;
            const std::size_t written = builder.serialize(buffer, needed + 1u, Json::JsonWriteOptions{}, &write_error);
            if (write_error != Json::JsonWriteError::none || written != needed)
            {
                delete[] buffer;
                return AssetError::InvalidData;
            }
            out_text = buffer;
            out_size = written;
            return AssetError::None;
        }

        struct ChunkInfo
        {
            std::uint32_t   kind        = 0;
            std::uint16_t   flags       = 0;
            std::uint16_t   compression = 0;
            std::uint64_t   offset      = 0;
            std::uint64_t   stored      = 0;
            std::uint64_t   decoded     = 0;
            std::uint32_t   alignment   = 1;
            std::uint32_t   ordinal     = 0;
            std::uint32_t   checksum    = 0;
            bool            is_known    = false;
        };
    } // namespace

    std::uint32_t idas_crc32(const std::byte* data, std::size_t size) noexcept
    {
        std::uint32_t crc = 0xFFFFFFFFu;
        if (data != nullptr)
        {
            for (std::size_t index = 0; index < size; ++index)
            {
                const std::uint32_t value = static_cast<std::uint32_t>(static_cast<unsigned char>(data[index]));
                crc = (crc >> 8) ^ kCrcTable[(crc ^ value) & 0xFFu];
            }
        }
        return crc ^ 0xFFFFFFFFu;
    }
} // namespace ID::Asset

namespace ID::Asset::Detail
{
    void set_meta_text(char* destination, std::size_t capacity, std::string_view text) noexcept
    {
        if (destination == nullptr || capacity == 0)
        {
            return;
        }
        const std::size_t copy_length = text.size() < capacity - 1u ? text.size() : capacity - 1u;
        for (std::size_t index = 0; index < copy_length; ++index)
        {
            destination[index] = text[index];
        }
        destination[copy_length] = '\0';
    }

    std::string_view meta_text(const char* source) noexcept
    {
        if (source == nullptr)
        {
            return {};
        }
        return std::string_view(source);
    }

    AssetError make_meta_record(std::string_view type_key, std::string_view format_key,
        std::string_view layout_key, std::string_view variant, std::uint32_t revision,
        const DependencyDesc* dependencies, std::size_t dependency_count, MetaRecord& out) noexcept
    {
        if (!is_valid_key(type_key) || !is_valid_key(format_key) || !is_valid_key(layout_key)
            || !is_valid_variant(variant) || revision == 0)
        {
            return AssetError::InvalidData;
        }
        if (dependency_count > kMaxDependencies)
        {
            return AssetError::InvalidData;
        }
        if (dependency_count > 0 && dependencies == nullptr)
        {
            return AssetError::InvalidData;
        }

        out = MetaRecord{};
        set_meta_text(out.type_key, sizeof(out.type_key), type_key);
        set_meta_text(out.format_key, sizeof(out.format_key), format_key);
        set_meta_text(out.layout_key, sizeof(out.layout_key), layout_key);
        set_meta_text(out.variant, sizeof(out.variant), variant);
        out.revision = revision;
        out.dependency_count = static_cast<std::uint32_t>(dependency_count);

        for (std::size_t index = 0; index < dependency_count; ++index)
        {
            const DependencyDesc& dependency = dependencies[index];
            if (!validate_dependency_id(dependency.id) || !is_valid_key(dependency.type_key))
            {
                return AssetError::InvalidData;
            }
            set_meta_text(out.dependencies[index].id, sizeof(out.dependencies[index].id), dependency.id);
            set_meta_text(out.dependencies[index].type_key, sizeof(out.dependencies[index].type_key),
                          dependency.type_key);
            out.dependencies[index].is_hard = dependency.is_hard;
        }
        return AssetError::None;
    }

    AssetError build_meta_json(const MetaRecord& meta, char*& out_text, std::size_t& out_size) noexcept
    {
        out_text = nullptr;
        out_size = 0;

        Json::JsonBuilder builder;
        if (!builder.is_ready())
        {
            return AssetError::OutOfBudget;
        }

        AssetError error = map_build_error(builder.open_object());
        if (error != AssetError::None)
        {
            return error;
        }
        if ((error = map_build_error(builder.key("type"))) != AssetError::None
            || (error = map_build_error(builder.string(meta_text(meta.type_key)))) != AssetError::None
            || (error = map_build_error(builder.key("format"))) != AssetError::None
            || (error = map_build_error(builder.string(meta_text(meta.format_key)))) != AssetError::None
            || (error = map_build_error(builder.key("layout"))) != AssetError::None
            || (error = map_build_error(builder.string(meta_text(meta.layout_key)))) != AssetError::None
            || (error = map_build_error(builder.key("variant"))) != AssetError::None
            || (error = map_build_error(builder.string(meta_text(meta.variant)))) != AssetError::None
            || (error = map_build_error(builder.key("revision"))) != AssetError::None
            || (error = map_build_error(builder.integer(static_cast<std::int64_t>(meta.revision)))) != AssetError::None
            || (error = map_build_error(builder.key("dependencies"))) != AssetError::None
            || (error = map_build_error(builder.open_array())) != AssetError::None)
        {
            return error;
        }

        for (std::uint32_t index = 0; index < meta.dependency_count; ++index)
        {
            const MetaDependency& dependency = meta.dependencies[index];
            if ((error = map_build_error(builder.open_object())) != AssetError::None
                || (error = map_build_error(builder.key("id"))) != AssetError::None
                || (error = map_build_error(builder.string(meta_text(dependency.id)))) != AssetError::None
                || (error = map_build_error(builder.key("type"))) != AssetError::None
                || (error = map_build_error(builder.string(meta_text(dependency.type_key)))) != AssetError::None
                || (error = map_build_error(builder.key("strength"))) != AssetError::None
                || (error = map_build_error(builder.integer(dependency.is_hard ? 1 : 0))) != AssetError::None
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
        return serialize_builder_text(builder, out_text, out_size);
    }

    AssetError parse_meta_json(ByteView meta_bytes, MetaRecord& out) noexcept
    {
        if (meta_bytes.size == 0 || meta_bytes.data == nullptr || meta_bytes.size > kIdasMaxMetaBytes)
        {
            return AssetError::InvalidData;
        }

        Json::JsonDocument document;
        if (!document.is_ready())
        {
            return AssetError::OutOfBudget;
        }
        Json::JsonParseError parse_error{};
        const std::string_view text(reinterpret_cast<const char*>(meta_bytes.data), meta_bytes.size);
        if (Json::parse(document, text, &parse_error) != Json::JsonError::none)
        {
            return AssetError::InvalidData;
        }
        const Json::JsonValue& root = document.root();

        static constexpr std::string_view kAllowed[] = {
            "type", "format", "layout", "variant", "revision", "dependencies"
        };
        if (!validate_object_keys(root, kAllowed, sizeof(kAllowed) / sizeof(kAllowed[0])))
        {
            return AssetError::InvalidData;
        }

        const Json::JsonValue* type_value = root.find("type");
        const Json::JsonValue* format_value = root.find("format");
        const Json::JsonValue* layout_value = root.find("layout");
        const Json::JsonValue* variant_value = root.find("variant");
        const Json::JsonValue* revision_value = root.find("revision");
        const Json::JsonValue* dependencies_value = root.find("dependencies");

        if (type_value == nullptr || !type_value->is_string()
            || format_value == nullptr || !format_value->is_string()
            || layout_value == nullptr || !layout_value->is_string()
            || revision_value == nullptr || !revision_value->is_int())
        {
            return AssetError::InvalidData;
        }
        if (variant_value != nullptr && !variant_value->is_string())
        {
            return AssetError::InvalidData;
        }
        if (dependencies_value != nullptr && !dependencies_value->is_array())
        {
            return AssetError::InvalidData;
        }

        const std::string_view type_key = type_value->as_string();
        const std::string_view format_key = format_value->as_string();
        const std::string_view layout_key = layout_value->as_string();
        const std::string_view variant = variant_value != nullptr ? variant_value->as_string() : std::string_view{};
        const std::int64_t revision_raw = revision_value->as_int64();
        if (!is_valid_key(type_key) || !is_valid_key(format_key) || !is_valid_key(layout_key)
            || !is_valid_variant(variant) || revision_raw < 1
            || revision_raw > static_cast<std::int64_t>(0xFFFFFFFFu))
        {
            return AssetError::InvalidData;
        }

        MetaRecord parsed{};
        set_meta_text(parsed.type_key, sizeof(parsed.type_key), type_key);
        set_meta_text(parsed.format_key, sizeof(parsed.format_key), format_key);
        set_meta_text(parsed.layout_key, sizeof(parsed.layout_key), layout_key);
        set_meta_text(parsed.variant, sizeof(parsed.variant), variant);
        parsed.revision = static_cast<std::uint32_t>(revision_raw);

        if (dependencies_value != nullptr)
        {
            static constexpr std::string_view kDependencyAllowed[] = { "id", "type", "strength" };
            const Json::JsonValue* item = dependencies_value->begin();
            const Json::JsonValue* end = dependencies_value->end();
            if (item != nullptr && end != nullptr)
            {
                std::uint32_t count = 0;
                for (; item != end; ++item)
                {
                    if (count >= kMaxDependencies)
                    {
                        return AssetError::InvalidData;
                    }
                    if (!validate_object_keys(*item, kDependencyAllowed,
                                              sizeof(kDependencyAllowed) / sizeof(kDependencyAllowed[0])))
                    {
                        return AssetError::InvalidData;
                    }
                    const Json::JsonValue* id_value = item->find("id");
                    const Json::JsonValue* dep_type_value = item->find("type");
                    const Json::JsonValue* strength_value = item->find("strength");
                    if (id_value == nullptr || !id_value->is_string()
                        || dep_type_value == nullptr || !dep_type_value->is_string()
                        || strength_value == nullptr || !strength_value->is_int())
                    {
                        return AssetError::InvalidData;
                    }
                    const std::string_view id = id_value->as_string();
                    const std::string_view dep_type = dep_type_value->as_string();
                    const std::int64_t strength = strength_value->as_int64();
                    if (!validate_dependency_id(id) || !is_valid_key(dep_type)
                        || (strength != 0 && strength != 1))
                    {
                        return AssetError::InvalidData;
                    }
                    set_meta_text(parsed.dependencies[count].id, sizeof(parsed.dependencies[count].id), id);
                    set_meta_text(parsed.dependencies[count].type_key,
                                  sizeof(parsed.dependencies[count].type_key), dep_type);
                    parsed.dependencies[count].is_hard = (strength == 1);
                    ++count;
                }
                parsed.dependency_count = count;
            }
        }

        out = parsed;
        return AssetError::None;
    }

    namespace
    {
        AssetError build_desc_json(const MetaRecord& meta, std::uint32_t schema_version, std::uint64_t bytes,
                                   char*& out_text, std::size_t& out_size) noexcept
        {
            out_text = nullptr;
            out_size = 0;

            Json::JsonBuilder builder;
            if (!builder.is_ready())
            {
                return AssetError::OutOfBudget;
            }
            AssetError error = map_build_error(builder.open_object());
            if (error != AssetError::None)
            {
                return error;
            }
            if ((error = map_build_error(builder.key("type"))) != AssetError::None
                || (error = map_build_error(builder.string(meta_text(meta.type_key)))) != AssetError::None
                || (error = map_build_error(builder.key("format"))) != AssetError::None
                || (error = map_build_error(builder.string(meta_text(meta.format_key)))) != AssetError::None
                || (error = map_build_error(builder.key("layout"))) != AssetError::None
                || (error = map_build_error(builder.string(meta_text(meta.layout_key)))) != AssetError::None
                || (error = map_build_error(builder.key("schema"))) != AssetError::None
                || (error = map_build_error(builder.integer(static_cast<std::int64_t>(schema_version)))) != AssetError::None
                || (error = map_build_error(builder.key("bytes"))) != AssetError::None
                || (error = map_build_error(builder.integer(static_cast<std::int64_t>(bytes)))) != AssetError::None
                || (error = map_build_error(builder.close())) != AssetError::None)
            {
                return error;
            }
            error = serialize_builder_text(builder, out_text, out_size);
            if (error != AssetError::None)
            {
                return error;
            }
            if (out_text == nullptr || out_size == 0)
            {
                return AssetError::OutOfBudget;
            }
            if (out_size > kIdasMaxDescBytes)
            {
                delete[] out_text;
                out_text = nullptr;
                out_size = 0;
                return AssetError::InvalidData;
            }
            return AssetError::None;
        }

        AssetError parse_desc_json(ByteView desc_bytes, const MetaRecord& meta, std::uint32_t schema_version,
                                   std::uint64_t data_bytes) noexcept
        {
            if (desc_bytes.size == 0 || desc_bytes.data == nullptr || desc_bytes.size > kIdasMaxDescBytes)
            {
                return AssetError::InvalidData;
            }

            Json::JsonDocument document;
            if (!document.is_ready())
            {
                return AssetError::OutOfBudget;
            }
            Json::JsonParseError parse_error{};
            const std::string_view text(reinterpret_cast<const char*>(desc_bytes.data), desc_bytes.size);
            if (Json::parse(document, text, &parse_error) != Json::JsonError::none)
            {
                return AssetError::InvalidData;
            }
            const Json::JsonValue& root = document.root();

            static constexpr std::string_view kAllowed[] = { "type", "format", "layout", "schema", "bytes" };
            if (!validate_object_keys(root, kAllowed, sizeof(kAllowed) / sizeof(kAllowed[0])))
            {
                return AssetError::InvalidData;
            }
            const Json::JsonValue* type_value = root.find("type");
            const Json::JsonValue* format_value = root.find("format");
            const Json::JsonValue* layout_value = root.find("layout");
            const Json::JsonValue* schema_value = root.find("schema");
            const Json::JsonValue* bytes_value = root.find("bytes");
            if (type_value == nullptr || !type_value->is_string()
                || format_value == nullptr || !format_value->is_string()
                || layout_value == nullptr || !layout_value->is_string()
                || schema_value == nullptr || !schema_value->is_int()
                || bytes_value == nullptr || !bytes_value->is_int())
            {
                return AssetError::InvalidData;
            }
            if (type_value->as_string() != meta_text(meta.type_key)
                || format_value->as_string() != meta_text(meta.format_key)
                || layout_value->as_string() != meta_text(meta.layout_key)
                || schema_value->as_int64() != static_cast<std::int64_t>(schema_version)
                || bytes_value->as_int64() < 0
                || static_cast<std::uint64_t>(bytes_value->as_int64()) != data_bytes)
            {
                return AssetError::InvalidData;
            }
            return AssetError::None;
        }
    } // namespace

    AssetError build_idas_default_file(const MetaRecord& meta, std::uint32_t schema_version,
        const AssetId& asset_id, ByteView payload, std::byte*& out_bytes, std::size_t& out_size) noexcept
    {
        out_bytes = nullptr;
        out_size = 0;
        if (schema_version != kBuiltinSchemaVersion)
        {
            return AssetError::InvalidData;
        }
        if (payload.size > 0 && payload.data == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (payload.size > static_cast<std::size_t>(0x7FFFFFFF))
        {
            return AssetError::InvalidData;
        }

        char* meta_json = nullptr;
        std::size_t meta_size = 0;
        AssetError error = build_meta_json(meta, meta_json, meta_size);
        if (error != AssetError::None)
        {
            return error;
        }
        char* desc_json = nullptr;
        std::size_t desc_size = 0;
        error = build_desc_json(meta, schema_version, static_cast<std::uint64_t>(payload.size), desc_json, desc_size);
        if (error != AssetError::None)
        {
            delete[] meta_json;
            return error;
        }

        const std::size_t chunk_count = 3;
        std::size_t table_end = 0;
        if (!align_up_checked(kIdasHeaderBytes + chunk_count * kIdasChunkEntryBytes, kIdasDefaultAlignment, table_end))
        {
            delete[] meta_json;
            delete[] desc_json;
            return AssetError::InvalidData;
        }

        const std::size_t meta_offset = table_end;
        std::size_t cursor = 0;
        if (is_size_add_overflow(meta_offset, meta_size))
        {
            delete[] meta_json;
            delete[] desc_json;
            return AssetError::InvalidData;
        }
        cursor = meta_offset + meta_size;
        std::size_t desc_offset = 0;
        if (!align_up_checked(cursor, kIdasDefaultAlignment, desc_offset)
            || is_size_add_overflow(desc_offset, desc_size))
        {
            delete[] meta_json;
            delete[] desc_json;
            return AssetError::InvalidData;
        }
        cursor = desc_offset + desc_size;
        std::size_t data_offset = 0;
        if (!align_up_checked(cursor, kIdasDefaultAlignment, data_offset)
            || is_size_add_overflow(data_offset, payload.size))
        {
            delete[] meta_json;
            delete[] desc_json;
            return AssetError::InvalidData;
        }
        const std::size_t total_bytes = data_offset + payload.size;

        std::byte* file = new (std::nothrow) std::byte[total_bytes];
        if (file == nullptr)
        {
            delete[] meta_json;
            delete[] desc_json;
            return AssetError::OutOfBudget;
        }
        std::memset(file, 0, total_bytes);

        // 头 64 字节
        for (std::size_t index = 0; index < sizeof(kIdasMagic); ++index)
        {
            file[index] = static_cast<std::byte>(kIdasMagic[index]);
        }
        write_u16_le(file + 4, kIdasContainerVersion);
        write_u16_le(file + 6, static_cast<std::uint16_t>(kIdasHeaderBytes));
        write_u32_le(file + 8, 0);                                      // header flags
        write_u32_le(file + 12, schema_version);
        for (std::size_t index = 0; index < kAssetIdBytes; ++index)
        {
            file[16 + index] = static_cast<std::byte>(asset_id.bytes[index]);
        }
        write_u64_le(file + 32, static_cast<std::uint64_t>(total_bytes));
        write_u64_le(file + 40, static_cast<std::uint64_t>(kIdasHeaderBytes));
        write_u32_le(file + 48, static_cast<std::uint32_t>(chunk_count));
        write_u32_le(file + 52, 0);                                     // meta_chunk_index = 0
        write_u64_le(file + 56, 0);                                     // reserved

        struct ChunkLayout
        {
            std::uint32_t   kind;
            std::size_t     offset;
            std::size_t     stored;
            const std::byte* data;
        };
        const ChunkLayout chunks[3] = {
            ChunkLayout{ kChunkKindMeta, meta_offset, meta_size, reinterpret_cast<const std::byte*>(meta_json) },
            ChunkLayout{ kChunkKindDesc, desc_offset, desc_size, reinterpret_cast<const std::byte*>(desc_json) },
            ChunkLayout{ kChunkKindData, data_offset, payload.size, payload.data },
        };

        for (std::size_t index = 0; index < chunk_count; ++index)
        {
            std::byte* entry = file + kIdasHeaderBytes + index * kIdasChunkEntryBytes;
            const ChunkLayout& chunk = chunks[index];
            write_u32_le(entry + 0, chunk.kind);
            write_u16_le(entry + 4, kIdasChunkFlagRequired);
            write_u16_le(entry + 6, kIdasCompressionNone);
            write_u64_le(entry + 8, static_cast<std::uint64_t>(chunk.offset));
            write_u64_le(entry + 16, static_cast<std::uint64_t>(chunk.stored));
            write_u64_le(entry + 24, static_cast<std::uint64_t>(chunk.stored));
            write_u32_le(entry + 32, static_cast<std::uint32_t>(kIdasDefaultAlignment));
            write_u32_le(entry + 36, 0);                                // ordinal = 0
            write_u32_le(entry + 40, idas_crc32(chunk.data, chunk.stored));
            write_u32_le(entry + 44, 0);                                // reserved
            if (chunk.stored > 0 && chunk.data != nullptr)
            {
                std::memcpy(file + chunk.offset, chunk.data, chunk.stored);
            }
        }

        delete[] meta_json;
        delete[] desc_json;
        out_bytes = file;
        out_size = total_bytes;
        return AssetError::None;
    }

    AssetError decode_idas_default_file(ByteView file_bytes, IdasDecoded& out) noexcept
    {
        if (file_bytes.data == nullptr || file_bytes.size < kIdasHeaderBytes)
        {
            return AssetError::InvalidData;
        }
        for (std::size_t index = 0; index < sizeof(kIdasMagic); ++index)
        {
            if (file_bytes.data[index] != static_cast<std::byte>(kIdasMagic[index]))
            {
                return AssetError::InvalidData;
            }
        }

        const std::uint16_t container_version = read_u16_le(file_bytes.data + 4);
        if (container_version != kIdasContainerVersion)
        {
            return AssetError::UnsupportedVersion;
        }
        const std::uint16_t header_bytes = read_u16_le(file_bytes.data + 6);
        if (header_bytes != kIdasHeaderBytes)
        {
            return AssetError::InvalidData;
        }
        const std::uint32_t header_flags = read_u32_le(file_bytes.data + 8);
        if (header_flags != 0)
        {
            return AssetError::UnsupportedVersion;
        }
        const std::uint32_t schema_version = read_u32_le(file_bytes.data + 12);
        if (schema_version != kBuiltinSchemaVersion)
        {
            return AssetError::UnsupportedVersion;
        }

        const std::uint64_t total_bytes = read_u64_le(file_bytes.data + 32);
        if (total_bytes != static_cast<std::uint64_t>(file_bytes.size))
        {
            return AssetError::InvalidData;
        }
        const std::uint64_t chunk_table_offset = read_u64_le(file_bytes.data + 40);
        const std::uint32_t chunk_count = read_u32_le(file_bytes.data + 48);
        const std::uint32_t meta_chunk_index = read_u32_le(file_bytes.data + 52);
        const std::uint64_t reserved = read_u64_le(file_bytes.data + 56);
        if (reserved != 0)
        {
            return AssetError::InvalidData;
        }
        if (chunk_count == 0 || chunk_count > kIdasMaxChunks || meta_chunk_index >= chunk_count)
        {
            return AssetError::InvalidData;
        }
        if (chunk_table_offset < kIdasHeaderBytes || chunk_table_offset > total_bytes)
        {
            return AssetError::InvalidData;
        }
        const std::size_t table_bytes = static_cast<std::size_t>(chunk_count) * kIdasChunkEntryBytes;
        if (table_bytes > total_bytes - chunk_table_offset)
        {
            return AssetError::InvalidData;
        }
        const std::uint64_t table_end = chunk_table_offset + table_bytes;

        ChunkInfo chunks[kIdasMaxChunks] = {};
        for (std::uint32_t index = 0; index < chunk_count; ++index)
        {
            const std::byte* entry = file_bytes.data + chunk_table_offset + static_cast<std::size_t>(index) * kIdasChunkEntryBytes;
            ChunkInfo chunk{};
            chunk.kind        = read_u32_le(entry + 0);
            chunk.flags       = read_u16_le(entry + 4);
            chunk.compression = read_u16_le(entry + 6);
            chunk.offset      = read_u64_le(entry + 8);
            chunk.stored      = read_u64_le(entry + 16);
            chunk.decoded     = read_u64_le(entry + 24);
            chunk.alignment   = read_u32_le(entry + 32);
            chunk.ordinal     = read_u32_le(entry + 36);
            chunk.checksum    = read_u32_le(entry + 40);
            const std::uint32_t chunk_reserved = read_u32_le(entry + 44);
            if (chunk_reserved != 0)
            {
                return AssetError::InvalidData;
            }
            if ((chunk.flags & static_cast<std::uint16_t>(~kIdasChunkFlagRequired)) != 0)
            {
                return AssetError::InvalidData;
            }
            if (!is_valid_payload_alignment(chunk.alignment))
            {
                return AssetError::InvalidData;
            }
            if ((chunk.offset % chunk.alignment) != 0)
            {
                return AssetError::InvalidData;
            }
            if (chunk.offset < kIdasHeaderBytes || chunk.offset > total_bytes)
            {
                return AssetError::InvalidData;
            }
            if (chunk.stored > total_bytes - chunk.offset)
            {
                return AssetError::InvalidData;
            }
            const std::uint64_t chunk_end = chunk.offset + chunk.stored;
            if (chunk.stored > 0 && chunk.offset < table_end && chunk_table_offset < chunk_end)
            {
                return AssetError::InvalidData;
            }

            for (std::uint32_t previous = 0; previous < index; ++previous)
            {
                const ChunkInfo& earlier = chunks[previous];
                if (earlier.kind == chunk.kind && earlier.ordinal == chunk.ordinal)
                {
                    return AssetError::InvalidData;             // (kind, ordinal) 必须唯一
                }
                if (chunk.stored > 0 && earlier.stored > 0
                    && chunk.offset < earlier.offset + earlier.stored
                    && earlier.offset < chunk_end)
                {
                    return AssetError::InvalidData;             // 块区间不得互相覆盖
                }
            }

            chunk.is_known = (chunk.kind == kChunkKindMeta || chunk.kind == kChunkKindDesc
                              || chunk.kind == kChunkKindData);
            if (!chunk.is_known)
            {
                if ((chunk.flags & kIdasChunkFlagRequired) != 0)
                {
                    return AssetError::UnsupportedVersion;      // 未知必需块：拒绝
                }
                chunks[index] = chunk;
                continue;                                       // 未知可选块：跳过
            }
            if (chunk.compression != kIdasCompressionNone)
            {
                return AssetError::UnsupportedOperation;
            }
            if (chunk.decoded != chunk.stored)
            {
                return AssetError::InvalidData;
            }
            if ((chunk.flags & kIdasChunkFlagRequired) == 0)
            {
                return AssetError::InvalidData;                 // 已知必需块缺少 required 位
            }
            if (chunk.ordinal != 0)
            {
                return AssetError::InvalidData;                 // v1 默认 Blob/Text 只定义 ordinal 0
            }
            chunks[index] = chunk;
        }

        // 定位必需块（META 由 meta_chunk_index 指定）
        const ChunkInfo& meta_chunk = chunks[meta_chunk_index];
        if (!meta_chunk.is_known || meta_chunk.kind != kChunkKindMeta || meta_chunk.ordinal != 0)
        {
            return AssetError::InvalidData;
        }
        const ChunkInfo* desc_chunk = nullptr;
        const ChunkInfo* data_chunk = nullptr;
        for (std::uint32_t index = 0; index < chunk_count; ++index)
        {
            const ChunkInfo& chunk = chunks[index];
            if (!chunk.is_known)
            {
                continue;
            }
            if (chunk.kind == kChunkKindMeta && index != meta_chunk_index)
            {
                return AssetError::InvalidData;
            }
            if (chunk.kind == kChunkKindDesc)
            {
                if (desc_chunk != nullptr)
                {
                    return AssetError::InvalidData;
                }
                desc_chunk = &chunk;
            }
            if (chunk.kind == kChunkKindData)
            {
                if (data_chunk != nullptr)
                {
                    return AssetError::InvalidData;
                }
                data_chunk = &chunk;
            }
        }
        if (desc_chunk == nullptr || data_chunk == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (meta_chunk.stored > kIdasMaxMetaBytes || desc_chunk->stored > kIdasMaxDescBytes)
        {
            return AssetError::InvalidData;
        }

        // 校验三个必需块的存储字节 CRC 与解码长度
        const std::byte* meta_data = file_bytes.data + meta_chunk.offset;
        if (idas_crc32(meta_data, static_cast<std::size_t>(meta_chunk.stored)) != meta_chunk.checksum)
        {
            return AssetError::InvalidData;
        }
        const std::byte* desc_data = file_bytes.data + desc_chunk->offset;
        if (idas_crc32(desc_data, static_cast<std::size_t>(desc_chunk->stored)) != desc_chunk->checksum)
        {
            return AssetError::InvalidData;
        }
        const std::byte* payload_data = data_chunk->stored > 0 ? file_bytes.data + data_chunk->offset : nullptr;
        if (idas_crc32(payload_data, static_cast<std::size_t>(data_chunk->stored)) != data_chunk->checksum)
        {
            return AssetError::InvalidData;
        }

        MetaRecord meta{};
        AssetError error = parse_meta_json(
            ByteView{ meta_data, static_cast<std::size_t>(meta_chunk.stored) }, meta);
        if (error != AssetError::None)
        {
            return error;
        }
        error = parse_desc_json(ByteView{ desc_data, static_cast<std::size_t>(desc_chunk->stored) },
                                meta, schema_version, data_chunk->decoded);
        if (error != AssetError::None)
        {
            return error;
        }

        out = IdasDecoded{};
        out.meta = meta;
        for (std::size_t index = 0; index < kAssetIdBytes; ++index)
        {
            out.asset_id.bytes[index] = static_cast<std::uint8_t>(file_bytes.data[16 + index]);
        }
        out.schema_version = schema_version;
        out.container_version = container_version;
        out.header_flags = header_flags;
        out.payload = ByteView{ payload_data, static_cast<std::size_t>(data_chunk->stored) };
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
