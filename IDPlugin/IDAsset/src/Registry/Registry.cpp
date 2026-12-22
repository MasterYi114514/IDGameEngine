#include "Registry/Registry.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "IDAsset/Types/Material.hpp"
#include "IDAsset/Types/Mesh.hpp"
#include "IDAsset/Types/Model.hpp"
#include "Registry/BuiltinFormats.hpp"
#include "Registry/MediaBuiltins.hpp"
#include "Runtime/ManagerState.hpp"

/**
 *  IDAsset 内部：类型/布局/codec 注册表的实现。
 *
 *  - 内置类型（Blob / Text / Mesh / Model / Material）在 `registry_initialize` 时按固定编号与默认布局
 *    预注册；内置格式 codec 随后由 `BuiltinFormats` 的固定注册入口接入；
 *  - 失败不留下部分写入：`register_type` / `register_layout` / `register_codec` 全部校验通过后才写条目；
 *  - `registry_freeze` 先检查可用扩展编号数量再分配，耗尽时不修改任何类型。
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

        // 不构造临时字符串的比较（避免冷路径额外分配）
        bool bytes_equal(std::string_view left, const char* right) noexcept
        {
            if (right == nullptr)
            {
                return left.empty();
            }
            const std::size_t right_length = std::strlen(right);
            if (left.size() != right_length)
            {
                return false;
            }
            return left.empty() || std::memcmp(left.data(), right, left.size()) == 0;
        }

        bool is_builtin_reserved_type_key(std::string_view key) noexcept
        {
            return key == kTypeKeyBlob || key == kTypeKeyText || key == kTypeKeyMesh || key == kTypeKeyModel
                || key == kTypeKeyMaterial || is_media_type_key(key);
        }

        bool is_reserved_codec_id(std::string_view id) noexcept
        {
            return id == kBuiltinIdasCodecId || id == kBuiltinRawCodecId || is_builtin_format_codec_id(id)
                || is_media_codec_id(id);
        }

        void register_builtin_type(Registry& registry, std::string_view type_key, AssetTypeUINT type_code,
                                   std::size_t layout_alignment) noexcept
        {
            if (registry.type_count >= kMaxRegisteredTypes)
            {
                return;
            }
            TypeRecord& record = registry.types[registry.type_count];
            record = TypeRecord{};
            record.used = true;
            record.type_code = type_code;
            copy_text(record.type_key, sizeof(record.type_key), type_key);
            copy_text(record.default_layout_key, sizeof(record.default_layout_key), kLayoutKeyDefault);
            record.layout_count = 1;
            record.layouts[0] = LayoutRecord{};
            record.layouts[0].used = true;
            copy_text(record.layouts[0].layout_key, sizeof(record.layouts[0].layout_key), kLayoutKeyDefault);
            record.layouts[0].layout_index = 0;
            record.layouts[0].view_version = 1;
            record.layouts[0].alignment = layout_alignment;
            ++registry.type_count;
        }
    } // namespace

    bool registry_initialize(Registry& registry) noexcept
    {
        registry = Registry{};
        registry.types = new (std::nothrow) TypeRecord[kMaxRegisteredTypes]{};
        if (registry.types == nullptr)
        {
            set_error_text("ID::Asset::registry_initialize: 类型注册表内存分配失败（OutOfBudget）");
            return false;
        }
        registry.codecs = new (std::nothrow) CodecRecord[kMaxRegisteredCodecs]{};
        if (registry.codecs == nullptr)
        {
            delete[] registry.types;
            registry.types = nullptr;
            set_error_text("ID::Asset::registry_initialize: 编解码器注册表内存分配失败（OutOfBudget）");
            return false;
        }

        register_builtin_type(registry, kTypeKeyBlob, static_cast<AssetTypeUINT>(AssetType::Blob), 1);
        register_builtin_type(registry, kTypeKeyText, static_cast<AssetTypeUINT>(AssetType::Text), 1);
        register_builtin_type(registry, kTypeKeyMesh, static_cast<AssetTypeUINT>(AssetType::Mesh), 16);
        register_builtin_type(registry, kTypeKeyModel, static_cast<AssetTypeUINT>(AssetType::Model), 16);
        register_builtin_type(registry, kTypeKeyMaterial, static_cast<AssetTypeUINT>(AssetType::Material), 16);

        if (register_builtin_formats(registry) != AssetError::None)
        {
            // 具体失败原因（格式族与错误码）已由 register_builtin_formats 写入 last_error()
            registry_destroy(registry);
            return false;
        }
        // 内置格式 codec 是库内实现（错误文本线程本地、外链读取只读冻结状态），可在线程安全地执行；
        // 消费者注册的 codec 一律按显式 is_thread_safe 声明，默认 OwnerThreadOnly。
        for (std::uint32_t index = 0; index < registry.codec_count; ++index)
        {
            registry.codecs[index].is_thread_safe = true;
        }
        return true;
    }

    void registry_destroy(Registry& registry) noexcept
    {
        delete[] registry.types;
        delete[] registry.codecs;
        registry = Registry{};
    }

    AssetError registry_freeze(Registry& registry) noexcept
    {
        if (registry.is_frozen)
        {
            return AssetError::None;
        }

        std::uint32_t auto_count = 0;
        for (std::uint32_t index = 0; index < registry.type_count; ++index)
        {
            if (registry.types[index].used && registry.types[index].type_code == 0)
            {
                ++auto_count;
            }
        }

        const std::uint32_t first_code = kExtensionTypeCodeFirst;
        const std::uint32_t last_code = kExtensionTypeCodeLast;
        std::uint32_t available = 0;
        for (std::uint32_t code = first_code; code <= last_code; ++code)
        {
            bool taken = false;
            for (std::uint32_t index = 0; index < registry.type_count; ++index)
            {
                const TypeRecord& record = registry.types[index];
                if (record.used && record.type_code == code)
                {
                    taken = true;
                    break;
                }
            }
            if (!taken)
            {
                ++available;
            }
        }
        if (available < auto_count)
        {
            return AssetError::CapacityExceeded;
        }

        std::uint32_t next_code = first_code;
        for (std::uint32_t index = 0; index < registry.type_count; ++index)
        {
            TypeRecord& record = registry.types[index];
            if (!record.used || record.type_code != 0)
            {
                continue;
            }
            for (;;)
            {
                if (next_code > last_code)
                {
                    return AssetError::CapacityExceeded;
                }
                bool taken = false;
                for (std::uint32_t other = 0; other < registry.type_count; ++other)
                {
                    const TypeRecord& candidate = registry.types[other];
                    if (candidate.used && candidate.type_code == next_code)
                    {
                        taken = true;
                        break;
                    }
                }
                if (!taken)
                {
                    record.type_code = static_cast<AssetTypeUINT>(next_code);
                    ++next_code;
                    break;
                }
                ++next_code;
            }
        }

        registry.is_frozen = true;
        return AssetError::None;
    }

    AssetError registry_register_type(Registry& registry, const TypeDesc& desc) noexcept
    {
        if (registry.is_frozen)
        {
            return AssetError::Busy;
        }
        if (!is_valid_key(desc.type_key))
        {
            return AssetError::InvalidData;
        }
        if (is_builtin_reserved_type_key(desc.type_key))
        {
            return AssetError::InvalidData;
        }
        const std::string_view default_layout = desc.default_layout_key.empty()
            ? kLayoutKeyDefault : desc.default_layout_key;
        if (!is_valid_key(default_layout))
        {
            return AssetError::InvalidData;
        }
        if (find_type_by_key(registry, desc.type_key) != nullptr)
        {
            return AssetError::InvalidData;
        }
        if (desc.type_code != 0)
        {
            if (desc.type_code < kExtensionTypeCodeFirst || desc.type_code > kExtensionTypeCodeLast)
            {
                return AssetError::InvalidData;         // 内置编号区保留给内置类型，禁止运行时注册占用
            }
            if (find_type_by_code(registry, desc.type_code) != nullptr)
            {
                return AssetError::InvalidData;
            }
        }
        if (registry.type_count >= kMaxRegisteredTypes)
        {
            return AssetError::CapacityExceeded;
        }

        TypeRecord& record = registry.types[registry.type_count];
        record = TypeRecord{};
        record.used = true;
        record.type_code = desc.type_code;
        copy_text(record.type_key, sizeof(record.type_key), desc.type_key);
        copy_text(record.default_layout_key, sizeof(record.default_layout_key), default_layout);
        record.layout_count = 0;
        ++registry.type_count;
        return AssetError::None;
    }

    AssetError registry_register_layout(Registry& registry, const LayoutDesc& desc) noexcept
    {
        if (registry.is_frozen)
        {
            return AssetError::Busy;
        }
        if (!is_valid_key(desc.type_key) || !is_valid_key(desc.layout_key))
        {
            return AssetError::InvalidData;
        }
        if (desc.view_version == 0)
        {
            return AssetError::InvalidData;
        }
        if (!is_valid_payload_alignment(desc.alignment))
        {
            return AssetError::InvalidData;
        }

        TypeRecord* type = nullptr;
        for (std::uint32_t index = 0; index < registry.type_count; ++index)
        {
            if (registry.types[index].used && bytes_equal(desc.type_key, registry.types[index].type_key))
            {
                type = &registry.types[index];
                break;
            }
        }
        if (type == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (find_layout_by_key(*type, desc.layout_key) != nullptr)
        {
            return AssetError::InvalidData;
        }
        if (type->layout_count >= kMaxLayoutsPerType)
        {
            return AssetError::CapacityExceeded;
        }

        LayoutRecord& layout = type->layouts[type->layout_count];
        layout = LayoutRecord{};
        layout.used = true;
        copy_text(layout.layout_key, sizeof(layout.layout_key), desc.layout_key);
        layout.layout_index = static_cast<std::uint16_t>(type->layout_count);
        layout.view_version = desc.view_version;
        layout.alignment = desc.alignment;
        ++type->layout_count;
        return AssetError::None;
    }

    namespace
    {
        // 公开与内置 registrar 共用的 codec 登记实现；is_builtin=true 时允许使用库内置保留身份
        AssetError register_codec_impl(Registry& registry, const CodecDesc& desc, bool is_builtin) noexcept
        {
            // ABI 校验必须先于其它字段读取：偏移 0 的 abi_version / struct_size 对旧布局描述符也安全可读
            if (desc.abi_version != kCodecDescAbiVersion || desc.struct_size != sizeof(CodecDesc))
            {
                return AssetError::UnsupportedVersion;
            }
            if (registry.is_frozen)
            {
                return AssetError::Busy;
            }
            if (!desc.is_full_file)
            {
                return AssetError::UnsupportedOperation;    // 仅覆盖 IDAS 类型载荷当前未实现
            }
            if (!is_valid_key(desc.type_key) || !is_valid_key(desc.layout_key) || !is_valid_key(desc.format_key)
                || !is_valid_key(desc.codec_id))
            {
                return AssetError::InvalidData;
            }
            if (desc.format_key == kFormatKeyIdasV1 || desc.format_key == kFormatKeyRawV1)
            {
                return AssetError::InvalidData;             // 内置默认/原始格式键保留
            }
            if (!is_builtin && is_reserved_codec_id(desc.codec_id))
            {
                return AssetError::InvalidData;
            }
            if (!desc.extension.empty() && !is_valid_extension(desc.extension))
            {
                return AssetError::InvalidData;             // 必须为小写、无点、无分隔符
            }
            if (desc.codec_version == 0 || desc.schema_version == 0)
            {
                return AssetError::InvalidData;
            }
            if (!is_valid_payload_alignment(desc.alignment))
            {
                return AssetError::InvalidData;
            }
            if (desc.probe == nullptr && desc.parse == nullptr && desc.deserialize == nullptr
                && desc.serialize == nullptr)
            {
                return AssetError::InvalidData;
            }

            const TypeRecord* type = find_type_by_key(registry, desc.type_key);
            if (type == nullptr)
            {
                return AssetError::InvalidData;
            }
            if (find_layout_by_key(*type, desc.layout_key) == nullptr)
            {
                return AssetError::InvalidData;
            }
            if (find_codec(registry, desc.type_key, desc.layout_key, desc.format_key) != nullptr)
            {
                return AssetError::InvalidData;
            }
            if (registry.codec_count >= kMaxRegisteredCodecs)
            {
                return AssetError::CapacityExceeded;
            }

            CodecRecord& record = registry.codecs[registry.codec_count];
            record = CodecRecord{};
            record.used = true;
            copy_text(record.type_key, sizeof(record.type_key), desc.type_key);
            copy_text(record.layout_key, sizeof(record.layout_key), desc.layout_key);
            copy_text(record.format_key, sizeof(record.format_key), desc.format_key);
            copy_text(record.codec_id, sizeof(record.codec_id), desc.codec_id);
            if (!desc.extension.empty())
            {
                copy_text(record.extension, sizeof(record.extension), desc.extension);
            }
            record.codec_version = desc.codec_version;
            record.schema_version = desc.schema_version;
            record.alignment = desc.alignment;
            record.is_full_file = desc.is_full_file;
            record.is_thread_safe = desc.is_thread_safe;
            record.user = desc.user;
            record.probe = desc.probe;
            record.parse = desc.parse;
            record.deserialize = desc.deserialize;
            record.serialize = desc.serialize;
            record.validate = desc.validate;
            ++registry.codec_count;
            return AssetError::None;
        }
    } // namespace

    AssetError registry_register_codec(Registry& registry, const CodecDesc& desc) noexcept
    {
        return register_codec_impl(registry, desc, false);
    }

    AssetError registry_register_builtin_codec(Registry& registry, const CodecDesc& desc) noexcept
    {
        return register_codec_impl(registry, desc, true);
    }

    const TypeRecord* find_type_by_code(const Registry& registry, std::uint32_t type_code) noexcept
    {
        for (std::uint32_t index = 0; index < registry.type_count; ++index)
        {
            const TypeRecord& record = registry.types[index];
            if (record.used && record.type_code == type_code)
            {
                return &record;
            }
        }
        return nullptr;
    }

    const TypeRecord* find_type_by_key(const Registry& registry, std::string_view type_key) noexcept
    {
        for (std::uint32_t index = 0; index < registry.type_count; ++index)
        {
            const TypeRecord& record = registry.types[index];
            if (record.used && bytes_equal(type_key, record.type_key))
            {
                return &record;
            }
        }
        return nullptr;
    }

    const LayoutRecord* find_layout_by_key(const TypeRecord& type, std::string_view layout_key) noexcept
    {
        for (std::uint8_t index = 0; index < type.layout_count; ++index)
        {
            const LayoutRecord& layout = type.layouts[index];
            if (layout.used && bytes_equal(layout_key, layout.layout_key))
            {
                return &layout;
            }
        }
        return nullptr;
    }

    const LayoutRecord* find_layout_by_index(const TypeRecord& type, std::uint16_t layout_index) noexcept
    {
        for (std::uint8_t index = 0; index < type.layout_count; ++index)
        {
            const LayoutRecord& layout = type.layouts[index];
            if (layout.used && layout.layout_index == layout_index)
            {
                return &layout;
            }
        }
        return nullptr;
    }

    const LayoutRecord* find_default_layout(const TypeRecord& type) noexcept
    {
        return find_layout_by_key(type, record_text(type.default_layout_key));
    }

    const CodecRecord* find_codec(const Registry& registry, std::string_view type_key,
                                  std::string_view layout_key, std::string_view format_key) noexcept
    {
        for (std::uint32_t index = 0; index < registry.codec_count; ++index)
        {
            const CodecRecord& record = registry.codecs[index];
            if (!record.used)
            {
                continue;
            }
            if (bytes_equal(type_key, record.type_key)
                && bytes_equal(layout_key, record.layout_key)
                && bytes_equal(format_key, record.format_key))
            {
                return &record;
            }
        }
        return nullptr;
    }
} // namespace ID::Asset::Detail
