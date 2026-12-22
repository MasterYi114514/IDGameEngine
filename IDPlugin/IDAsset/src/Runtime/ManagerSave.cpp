#include "IDAsset/Runtime/AssetManager.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string_view>

#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Storage/AssetFormat.hpp"
#include "Registry/BuiltinFormats.hpp"
#include "Registry/CodecBridge.hpp"
#include "Registry/MediaBuiltins.hpp"
#include "Registry/Registry.hpp"
#include "Runtime/ManagerState.hpp"
#include "Storage/FileWriter.hpp"
#include "Storage/Idas.hpp"
#include "Storage/PathPolicy.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：`save_size` / `save_to_file` / `save_to_memory` 的实现。
 *
 *  不变量：
 *  1. 写出固定句柄当前修订（不追随槽位后续变化）；句柄无效/已释放/代数不符返回 InvalidHandle；
 *  2. 格式选择：显式 `SaveOptions::format_key` → 静态策略的 `kFormatKey` → 内置默认持久格式：
 *     - `Blob` / `Text` / 媒体类型（Texture / AudioClip / Document / DataTable）默认与显式 `idas.v1`
 *       走 IDAS v1 容器封装（写前做 Text UTF-8 或媒体规范载荷校验），显式 `raw.v1` 原样写出；
 *     - `Mesh` / `Model` / `Material` 默认与显式 `idas.v1` 走各自的内置载荷 codec（`mesh.v1` /
 *       `model.v1` / `material.v1`），由回调校验并从 CPU 数据模型重编码磁盘 Schema v1，不原样复制 CPU 对象；
 *     自定义类型必须显式给出已注册格式键；找不到返回 UnknownFormat，缺少 serialize 返回 UnsupportedOperation；
 *  3. 文件写出经临时文件 + 刷新 + 原子替换，失败清理临时文件并保留既有目标文件；目标位于只读挂载根下
 *     时以 InvalidData 拒绝，不尝试写盘；
 *  4. 内存写出容量不足时不写入并返回 OutOfBudget；所有写出缓冲在本模块内释放。
 */

namespace ID::Asset
{
    namespace
    {
        struct SaveCodec
        {
            enum class Source : std::uint8_t
            {
                None = 0,
                BuiltinIdas,
                BuiltinRaw,
                Registered,
                Policy,
            };

            Source          source          = Source::None;
            std::string_view type_key{};
            std::string_view layout_key{};
            std::string_view format_key{};
            std::string_view codec_id{};
            std::uint32_t   codec_version   = 0;
            std::uint32_t   schema_version  = 0;
            std::size_t     alignment       = 1;
            bool            is_full_file    = true;
            void*           user            = nullptr;
            SerializeFn     serialize       = nullptr;
        };

        void set_save_error_text(const char* context, AssetError error) noexcept
        {
            switch (error)
            {
            case AssetError::NotInitialized:
                Detail::set_error_text("ID::Asset::save: Manager 未初始化");
                break;
            case AssetError::InvalidHandle:
                Detail::set_error_text("ID::Asset::save: 句柄无效、已卸载或代数不符");
                break;
            case AssetError::UnknownFormat:
                Detail::set_error_text("ID::Asset::save: 没有可用的持久格式（UnknownFormat）");
                break;
            case AssetError::UnsupportedOperation:
                Detail::set_error_text("ID::Asset::save: 该格式不支持写出或当前能力未实现（UnsupportedOperation）");
                break;
            case AssetError::LayoutMismatch:
                Detail::set_error_text("ID::Asset::save: 槽位布局未注册（LayoutMismatch）");
                break;
            case AssetError::OutOfBudget:
                Detail::set_error_text("ID::Asset::save: 字节预算/缓冲容量不足或内存分配失败（OutOfBudget）");
                break;
            case AssetError::IoError:
                Detail::set_error_text("ID::Asset::save: 创建临时文件、写入、刷新或替换失败（IoError）");
                break;
            case AssetError::InvalidData:
                Detail::set_error_text("ID::Asset::save: 写出选项、路径或内容非法（InvalidData）");
                break;
            default:
                Detail::set_error_text(context);
                break;
            }
        }

        AssetError validate_save_options(const SaveOptions& options) noexcept
        {
            if (options.revision == 0)
            {
                return AssetError::InvalidData;
            }
            if (!is_valid_variant(options.variant))
            {
                return AssetError::InvalidData;
            }
            if (!options.format_key.empty() && !is_valid_key(options.format_key))
            {
                return AssetError::InvalidData;
            }
            const std::size_t dependency_count = options.dependencies.size();
            if (dependency_count > kMaxDependencies)
            {
                return AssetError::InvalidData;
            }
            if (dependency_count > 0 && options.dependencies.data() == nullptr)
            {
                return AssetError::InvalidData;
            }
            for (std::size_t index = 0; index < dependency_count; ++index)
            {
                const DependencyDesc& dependency = options.dependencies[index];
                if (dependency.id.empty() || dependency.id.size() > kMaxDependencyFieldBytes
                    || !is_valid_key(dependency.type_key))
                {
                    return AssetError::InvalidData;
                }
                for (const char ch : dependency.id)
                {
                    const unsigned char value = static_cast<unsigned char>(ch);
                    if (value < 0x20u || value == 0x7Fu)
                    {
                        return AssetError::InvalidData;
                    }
                }
            }
            return AssetError::None;
        }

        bool find_live_revision(Detail::ManagerState& state, AssetHandle handle,
                                Detail::Revision*& out_revision, std::uint16_t& out_layout_index) noexcept
        {
            out_revision = nullptr;
            out_layout_index = 0;
            if (!handle.is_valid())
            {
                return false;
            }
            const AssetTypeUINT type_code = type_of(handle);
            if (!is_valid_type_code(type_code))
            {
                return false;
            }
            const std::uint32_t generation = generation_of(handle);
            if (generation == 0)
            {
                return false;
            }
            Detail::TypePool* pool = state.pools[static_cast<std::uint32_t>(type_code)];
            if (pool == nullptr)
            {
                return false;
            }
            Detail::HotSlot* slot = pool->try_find(slot_of(handle), generation);
            if (slot == nullptr || slot->revision == nullptr)
            {
                return false;
            }
            if (slot->revision->type_code != static_cast<std::uint32_t>(type_code))
            {
                return false;
            }
            out_revision = slot->revision;
            out_layout_index = slot->layout_index;
            return true;
        }

        AssetError validate_policy_save_codec(const CodecDesc& desc) noexcept
        {
            if (!is_valid_key(desc.type_key) || !is_valid_key(desc.layout_key) || !is_valid_key(desc.format_key)
                || !is_valid_key(desc.codec_id))
            {
                return AssetError::InvalidData;
            }
            if (desc.codec_version == 0 || desc.schema_version == 0
                || !is_valid_payload_alignment(desc.alignment))
            {
                return AssetError::InvalidData;
            }
            if (!desc.is_full_file)
            {
                return AssetError::UnsupportedOperation;
            }
            if (desc.format_key == kFormatKeyIdasV1 || desc.format_key == kFormatKeyRawV1
                || desc.codec_id == kBuiltinIdasCodecId || desc.codec_id == kBuiltinRawCodecId)
            {
                return AssetError::InvalidData;
            }
            if (!desc.extension.empty() && !is_valid_extension(desc.extension))
            {
                return AssetError::InvalidData;
            }
            if (desc.serialize == nullptr)
            {
                return AssetError::UnsupportedOperation;
            }
            return AssetError::None;
        }

        bool is_builtin_raw_type_key(std::string_view type_key) noexcept
        {
            return type_key == kTypeKeyBlob || type_key == kTypeKeyText;
        }

        AssetError resolve_save_codec(const Detail::ManagerState& state, std::uint32_t type_code,
            std::uint16_t layout_index, const SaveOptions& options, const CodecDesc* policy_codec,
            SaveCodec& out) noexcept
        {
            out = SaveCodec{};

            if (policy_codec != nullptr)
            {
                const CodecDesc& policy = *policy_codec;
                const AssetError policy_error = validate_policy_save_codec(policy);
                if (policy_error != AssetError::None)
                {
                    return policy_error;
                }
                if (!options.format_key.empty() && options.format_key != policy.format_key)
                {
                    return AssetError::UnknownFormat;
                }
                out.source = SaveCodec::Source::Policy;
                out.type_key = policy.type_key;
                out.layout_key = policy.layout_key;
                out.format_key = policy.format_key;
                out.codec_id = policy.codec_id;
                out.codec_version = policy.codec_version;
                out.schema_version = policy.schema_version;
                out.alignment = policy.alignment;
                out.is_full_file = policy.is_full_file;
                out.user = policy.user;
                out.serialize = policy.serialize;
                return AssetError::None;
            }

            if (state.registry == nullptr)
            {
                return AssetError::UnknownFormat;
            }
            const Detail::TypeRecord* type = Detail::find_type_by_code(*state.registry, type_code);
            if (type == nullptr)
            {
                return AssetError::UnknownFormat;
            }
            const Detail::LayoutRecord* layout = Detail::find_layout_by_index(*type, layout_index);
            if (layout == nullptr)
            {
                return AssetError::LayoutMismatch;
            }
            const std::string_view type_key = Detail::record_text(type->type_key);
            const std::string_view layout_key = Detail::record_text(layout->layout_key);
            const bool is_default_layout = layout_key == kLayoutKeyDefault;
            const std::string_view builtin_payload_format = Detail::builtin_idas_format_key(type_key);
            const bool is_builtin_payload_type = !builtin_payload_format.empty() && is_default_layout;
            const bool is_generic_idas_type = is_default_layout
                && (is_builtin_raw_type_key(type_key) || Detail::is_media_type_key(type_key));

            // 默认持久格式与显式 idas.v1：内置载荷类型（Mesh/Model/Material）走各自 codec 重编码，
            // Blob/Text/媒体类型走通用 IDAS v1 容器封装
            if (options.format_key.empty() || options.format_key == kFormatKeyIdasV1)
            {
                if (is_builtin_payload_type)
                {
                    const Detail::CodecRecord* record = Detail::find_codec(*state.registry, type_key, layout_key,
                                                                           builtin_payload_format);
                    if (record == nullptr)
                    {
                        return AssetError::UnknownFormat;
                    }
                    if (record->serialize == nullptr)
                    {
                        return AssetError::UnsupportedOperation;
                    }
                    out.source = SaveCodec::Source::Registered;
                    out.type_key = Detail::record_text(record->type_key);
                    out.layout_key = Detail::record_text(record->layout_key);
                    out.format_key = Detail::record_text(record->format_key);
                    out.codec_id = Detail::record_text(record->codec_id);
                    out.codec_version = record->codec_version;
                    out.schema_version = record->schema_version;
                    out.alignment = record->alignment;
                    out.is_full_file = record->is_full_file;
                    out.user = record->user;
                    out.serialize = record->serialize;
                    return AssetError::None;
                }
                if (is_generic_idas_type)
                {
                    out.source = SaveCodec::Source::BuiltinIdas;
                    out.type_key = type_key;
                    out.layout_key = layout_key;
                    out.format_key = kFormatKeyIdasV1;
                    out.codec_id = kBuiltinIdasCodecId;
                    out.codec_version = kBuiltinIdasCodecVersion;
                    out.schema_version = kBuiltinSchemaVersion;
                    out.alignment = layout->alignment;
                    out.is_full_file = false;
                    return AssetError::None;
                }
                if (options.format_key.empty())
                {
                    return AssetError::UnknownFormat;   // 自定义类型必须显式给出已注册格式键
                }
                return AssetError::UnsupportedOperation;
            }

            // 显式 raw.v1：只覆盖 Blob/Text 默认布局的原样写出
            if (options.format_key == kFormatKeyRawV1)
            {
                if (!is_builtin_raw_type_key(type_key) || !is_default_layout)
                {
                    return AssetError::UnsupportedOperation;
                }
                out.source = SaveCodec::Source::BuiltinRaw;
                out.type_key = type_key;
                out.layout_key = layout_key;
                out.format_key = kFormatKeyRawV1;
                out.codec_id = kBuiltinRawCodecId;
                out.codec_version = kBuiltinRawCodecVersion;
                out.schema_version = kBuiltinSchemaVersion;
                out.alignment = layout->alignment;
                out.is_full_file = false;
                return AssetError::None;
            }

            const Detail::CodecRecord* record = Detail::find_codec(*state.registry, type_key, layout_key,
                                                                   options.format_key);
            if (record == nullptr)
            {
                return AssetError::UnknownFormat;
            }
            if (record->serialize == nullptr)
            {
                return AssetError::UnsupportedOperation;
            }
            out.source = SaveCodec::Source::Registered;
            out.type_key = Detail::record_text(record->type_key);
            out.layout_key = Detail::record_text(record->layout_key);
            out.format_key = Detail::record_text(record->format_key);
            out.codec_id = Detail::record_text(record->codec_id);
            out.codec_version = record->codec_version;
            out.schema_version = record->schema_version;
            out.alignment = record->alignment;
            out.is_full_file = record->is_full_file;
            out.user = record->user;
            out.serialize = record->serialize;
            return AssetError::None;
        }

        // 构造完整写出字节（new[] 分配的缓冲，调用方 delete[]）；空输出允许 out_bytes 为 nullptr
        AssetError build_saved_bytes(Detail::ManagerState& state, AssetHandle handle, const SaveOptions& options,
            const CodecDesc* policy_codec, std::byte*& out_bytes, std::size_t& out_size) noexcept
        {
            out_bytes = nullptr;
            out_size = 0;

            const AssetError option_error = validate_save_options(options);
            if (option_error != AssetError::None)
            {
                return option_error;
            }

            Detail::Revision* revision = nullptr;
            std::uint16_t layout_index = 0;
            if (!find_live_revision(state, handle, revision, layout_index))
            {
                return AssetError::InvalidHandle;
            }
            const std::uint32_t type_code = type_of(handle);

            SaveCodec codec{};
            const AssetError codec_error = resolve_save_codec(state, type_code, layout_index, options,
                policy_codec, codec);
            if (codec_error != AssetError::None)
            {
                return codec_error;
            }

            const ByteView payload{ static_cast<const std::byte*>(revision->data), revision->size };

            if (codec.source == SaveCodec::Source::BuiltinIdas)
            {
                // 保存前校验：Text 严格 UTF-8；媒体类型规范载荷严格校验（与 IDAS 读路径共用同一规则）
                if (codec.type_key == kTypeKeyText)
                {
                    if (!Types::is_valid_utf8(payload.data, payload.size))
                    {
                        Detail::set_error_text("ID::Asset::save: Text 修订不是合法 UTF-8，拒绝写出");
                        return AssetError::InvalidData;
                    }
                }
                else if (Detail::is_media_type_key(codec.type_key))
                {
                    const AssetError validate_error = Detail::media_validate_canonical_payload(type_code, payload);
                    if (validate_error != AssetError::None)
                    {
                        Detail::set_error_text("ID::Asset::save: 媒体规范载荷校验失败，拒绝写出");
                        return validate_error;
                    }
                }

                Detail::MetaRecord meta{};
                const DependencyDesc* dependencies = options.dependencies.empty()
                    ? nullptr : options.dependencies.data();
                const AssetError meta_error = Detail::make_meta_record(codec.type_key, codec.format_key,
                    codec.layout_key, options.variant, options.revision, dependencies,
                    options.dependencies.size(), meta);
                if (meta_error != AssetError::None)
                {
                    return meta_error;
                }
                return Detail::build_idas_default_file(meta, codec.schema_version, options.asset_id,
                    payload, out_bytes, out_size);
            }

            if (codec.source == SaveCodec::Source::BuiltinRaw)
            {
                // 显式 raw.v1：保存前校验 Text UTF-8，原样输出修订字节（不套 IDAS 容器）
                if (codec.type_key == kTypeKeyText && !Types::is_valid_utf8(payload.data, payload.size))
                {
                    Detail::set_error_text("ID::Asset::save: Text 修订不是合法 UTF-8，拒绝原样写出");
                    return AssetError::InvalidData;
                }
                if (payload.size == 0)
                {
                    return AssetError::None;
                }
                std::byte* copy = new (std::nothrow) std::byte[payload.size];
                if (copy == nullptr)
                {
                    return AssetError::OutOfBudget;
                }
                std::memcpy(copy, payload.data, payload.size);
                out_bytes = copy;
                out_size = payload.size;
                return AssetError::None;
            }

            SerializeContext context{};
            context.type_key = codec.type_key;
            context.layout_key = codec.layout_key;
            context.format_key = codec.format_key;
            context.variant = options.variant;
            context.codec_id = codec.codec_id;
            context.codec_version = codec.codec_version;
            context.schema_version = codec.schema_version;
            context.revision = options.revision;
            context.asset_id = options.asset_id;
            context.is_full_file = codec.is_full_file;

            Detail::WriterState writer_state{};
            writer_state.max_bytes = state.max_source_bytes;        // 先限额再分配
            AssetWriter writer = Detail::CodecBridgeAccess::make_writer(writer_state);
            const AssetError serialize_error = codec.serialize(codec.user, context,
                PayloadView{ revision->data, revision->size }, writer);
            if (serialize_error != AssetError::None)
            {
                Detail::release_writer_state(writer_state);
                return serialize_error;
            }
            if (writer_state.is_failed)
            {
                Detail::release_writer_state(writer_state);
                return AssetError::OutOfBudget;
            }
            if (writer_state.size > 0 && writer_state.data == nullptr)
            {
                Detail::release_writer_state(writer_state);
                return AssetError::InvalidData;
            }
            out_bytes = writer_state.data;
            out_size = writer_state.size;
            writer_state.data = nullptr;
            writer_state.size = 0;
            writer_state.capacity = 0;
            Detail::release_writer_state(writer_state);
            return AssetError::None;
        }

        bool is_under_readonly_mount(const Detail::ManagerState& state, std::string_view path) noexcept
        {
            for (std::uint32_t index = 0; index < state.mount_count; ++index)
            {
                const Detail::MountEntry& mount = state.mounts[index];
                if (Storage::is_path_under_root(path, std::string_view(mount.path, mount.length)))
                {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    Result<std::size_t> AssetManager::save_size_impl(AssetHandle handle, const SaveOptions& options,
        const CodecDesc* policy_codec) noexcept
    {
        if (m_state == nullptr)
        {
            set_save_error_text("save_size", AssetError::NotInitialized);
            return AssetError::NotInitialized;
        }
        std::byte* bytes = nullptr;
        std::size_t size = 0;
        const AssetError error = build_saved_bytes(*m_state, handle, options, policy_codec, bytes, size);
        if (error != AssetError::None)
        {
            set_save_error_text("save_size", error);
            return error;
        }
        delete[] bytes;
        return size;
    }

    Result<void> AssetManager::save_to_file_impl(AssetHandle handle, std::string_view absolute_path,
        const SaveOptions& options, const CodecDesc* policy_codec) noexcept
    {
        if (m_state == nullptr)
        {
            set_save_error_text("save_to_file", AssetError::NotInitialized);
            return AssetError::NotInitialized;
        }
        if (!Storage::is_valid_write_path(absolute_path))
        {
            set_save_error_text("save_to_file", AssetError::InvalidData);
            return AssetError::InvalidData;
        }
        if (is_under_readonly_mount(*m_state, absolute_path))
        {
            Detail::set_error_text("ID::Asset::save_to_file: 目标位于只读挂载根下，拒绝写入");
            return AssetError::InvalidData;
        }

        std::byte* bytes = nullptr;
        std::size_t size = 0;
        const AssetError error = build_saved_bytes(*m_state, handle, options, policy_codec, bytes, size);
        if (error != AssetError::None)
        {
            set_save_error_text("save_to_file", error);
            return error;
        }

        const Storage::FileWriteStatus status = Storage::write_file_atomic(absolute_path,
            ByteView{ bytes, size });
        delete[] bytes;
        if (status == Storage::FileWriteStatus::InvalidPath)
        {
            set_save_error_text("save_to_file", AssetError::InvalidData);
            return AssetError::InvalidData;
        }
        if (status != Storage::FileWriteStatus::Ok)
        {
            set_save_error_text("save_to_file", AssetError::IoError);
            return AssetError::IoError;
        }
        return Result<void>::success();
    }

    Result<std::size_t> AssetManager::save_to_memory_impl(AssetHandle handle, std::span<std::byte> out,
        const SaveOptions& options, const CodecDesc* policy_codec) noexcept
    {
        if (m_state == nullptr)
        {
            set_save_error_text("save_to_memory", AssetError::NotInitialized);
            return AssetError::NotInitialized;
        }

        std::byte* bytes = nullptr;
        std::size_t size = 0;
        const AssetError error = build_saved_bytes(*m_state, handle, options, policy_codec, bytes, size);
        if (error != AssetError::None)
        {
            set_save_error_text("save_to_memory", error);
            return error;
        }
        if (size > out.size() || (size > 0 && out.data() == nullptr))
        {
            delete[] bytes;
            set_save_error_text("save_to_memory", AssetError::OutOfBudget);
            return AssetError::OutOfBudget;
        }
        if (size > 0)
        {
            std::memcpy(out.data(), bytes, size);
        }
        delete[] bytes;
        return size;
    }

    Result<std::size_t> AssetManager::save_size(AssetHandle handle, const SaveOptions& options) noexcept
    {
        return save_size_impl(handle, options, nullptr);
    }

    Result<void> AssetManager::save_to_file(AssetHandle handle, std::string_view absolute_path,
                                            const SaveOptions& options) noexcept
    {
        return save_to_file_impl(handle, absolute_path, options, nullptr);
    }

    Result<std::size_t> AssetManager::save_to_memory(AssetHandle handle, std::span<std::byte> out,
                                                     const SaveOptions& options) noexcept
    {
        return save_to_memory_impl(handle, out, options, nullptr);
    }
} // namespace ID::Asset
