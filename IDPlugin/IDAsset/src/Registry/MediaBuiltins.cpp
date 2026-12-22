#include "Registry/MediaBuiltins.hpp"

#include <array>
#include <cstddef>
#include <iterator>
#include <cstdint>
#include <string_view>
#include <vector>

#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Types/AudioClip.hpp"
#include "IDAsset/Types/DataTable.hpp"
#include "IDAsset/Types/Document.hpp"
#include "IDAsset/Types/Texture.hpp"
#include "Import/Media/BmpImport.hpp"
#include "Import/Media/CsvImport.hpp"
#include "Import/Media/JsonImport.hpp"
#include "Import/Media/StbImageImport.hpp"
#include "Import/Media/TgaImport.hpp"
#include "Import/Media/WavImport.hpp"
#include "Types/Media/AudioClipCanonical.hpp"
#include "Types/Media/DataTableCanonical.hpp"
#include "Types/Media/DocumentCanonical.hpp"
#include "Types/Media/MediaCommon.hpp"
#include "Types/Media/TextureCanonical.hpp"

/**
 *  IDAsset 内部：媒体内置类型注册钩子、codec 回调、能力清单与默认 IDAS 读写辅助。
 *
 *  不变量：
 *  1. 所有 codec 都是完整文件格式（`is_full_file = true`），只做“源格式 ↔ 规范载荷”的转换；
 *     规范载荷的统一校验在 `validate` 回调与 IDAS 读路径复用同一个函数，不另立第二套规则；
 *  2. 类型/布局注册只补必需的条目：内置编号（3/4/8/26）无法经公开 `register_type` 登记（该接口拒绝
 *     内置编号区），因此本钩子直接写 `Registry` 的条目，再经 `registry_register_layout` /
 *     `registry_register_codec` 走 P1 的校验与冲突判定；
 *  3. 回调不使用 `user` 上下文、不分配跨调用状态；所有格式键/扩展名/能力位来自同一张规格表，
 *     能力清单由规格表编译期派生，不手写第二份。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        inline constexpr std::uint32_t kBuiltinMediaCodecVersion = 1;

        // ------------------------------------------------------------------ 共享辅助

        AssetError resolve_8bit_color_space(std::string_view variant, TextureColorSpace& out) noexcept
        {
            if (variant.empty() || variant == "srgb")
            {
                out = TextureColorSpace::Srgb;
                return AssetError::None;
            }
            if (variant == "linear")
            {
                out = TextureColorSpace::Linear;
                return AssetError::None;
            }
            return AssetError::InvalidData;
        }

        AssetError set_payload_from_vector(AssetBuilder& builder, const std::vector<std::byte>& payload) noexcept
        {
            return builder.set_payload(payload.data(), payload.size(), 0);
        }

        ID_FORCEINLINE ByteView byte_view_of(PayloadView payload) noexcept
        {
            return ByteView{ static_cast<const std::byte*>(payload.data), payload.size };
        }

        // ------------------------------------------------------------------ 探测回调适配

        ProbeResult probe_bmp_cb(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return probe_bmp(prefix);
        }

        ProbeResult probe_png_cb(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return probe_png(prefix);
        }

        ProbeResult probe_jpeg_cb(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return probe_jpeg(prefix);
        }

        ProbeResult probe_hdr_cb(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return probe_hdr(prefix);
        }

        ProbeResult probe_wav_cb(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return probe_wav(prefix);
        }

        // ------------------------------------------------------------------ Texture 回调

        AssetError validate_texture_cb(void* user, PayloadView payload) noexcept
        {
            (void)user;
            return validate_texture_payload(byte_view_of(payload));
        }

        AssetError parse_bmp(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            TextureColorSpace color_space = TextureColorSpace::Srgb;
            const AssetError variant_error = resolve_8bit_color_space(context.variant, color_space);
            if (variant_error != AssetError::None)
            {
                return variant_error;
            }
            TextureData data{};
            AssetError error = import_bmp(context.input, color_space, data);
            if (error != AssetError::None)
            {
                return error;
            }
            std::vector<std::byte> payload;
            error = encode_texture_payload(data, payload);
            if (error != AssetError::None)
            {
                return error;
            }
            return set_payload_from_vector(builder, payload);
        }

        AssetError parse_tga(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            TextureColorSpace color_space = TextureColorSpace::Srgb;
            const AssetError variant_error = resolve_8bit_color_space(context.variant, color_space);
            if (variant_error != AssetError::None)
            {
                return variant_error;
            }
            TextureData data{};
            AssetError error = import_tga(context.input, color_space, data);
            if (error != AssetError::None)
            {
                return error;
            }
            std::vector<std::byte> payload;
            error = encode_texture_payload(data, payload);
            if (error != AssetError::None)
            {
                return error;
            }
            return set_payload_from_vector(builder, payload);
        }

        AssetError parse_png(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            TextureColorSpace color_space = TextureColorSpace::Srgb;
            const AssetError variant_error = resolve_8bit_color_space(context.variant, color_space);
            if (variant_error != AssetError::None)
            {
                return variant_error;
            }
            TextureData data{};
            AssetError error = import_png(context.input, color_space, data);
            if (error != AssetError::None)
            {
                return error;
            }
            std::vector<std::byte> payload;
            error = encode_texture_payload(data, payload);
            if (error != AssetError::None)
            {
                return error;
            }
            return set_payload_from_vector(builder, payload);
        }

        AssetError parse_jpeg(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            TextureColorSpace color_space = TextureColorSpace::Srgb;
            const AssetError variant_error = resolve_8bit_color_space(context.variant, color_space);
            if (variant_error != AssetError::None)
            {
                return variant_error;
            }
            TextureData data{};
            AssetError error = import_jpeg(context.input, color_space, data);
            if (error != AssetError::None)
            {
                return error;
            }
            std::vector<std::byte> payload;
            error = encode_texture_payload(data, payload);
            if (error != AssetError::None)
            {
                return error;
            }
            return set_payload_from_vector(builder, payload);
        }

        AssetError parse_hdr(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            if (!context.variant.empty() && context.variant != "linear")
            {
                return AssetError::InvalidData;             // HDR 恒为线性色，不接受 srgb 变体
            }
            TextureData data{};
            AssetError error = import_hdr(context.input, data);
            if (error != AssetError::None)
            {
                return error;
            }
            std::vector<std::byte> payload;
            error = encode_texture_payload(data, payload);
            if (error != AssetError::None)
            {
                return error;
            }
            return set_payload_from_vector(builder, payload);
        }

        AssetError serialize_texture_bmp(void* user, const SerializeContext& context, PayloadView payload,
            AssetWriter& writer) noexcept
        {
            (void)user;
            (void)context;
            const AssetError error = validate_texture_payload(byte_view_of(payload));
            if (error != AssetError::None)
            {
                return error;
            }
            const TextureView view = AssetTraits<Texture>::make_view(payload.data, payload.size);
            if (view.width == 0)
            {
                return AssetError::InvalidData;
            }
            return export_bmp(view, writer);
        }

        AssetError serialize_texture_tga(void* user, const SerializeContext& context, PayloadView payload,
            AssetWriter& writer) noexcept
        {
            (void)user;
            (void)context;
            const AssetError error = validate_texture_payload(byte_view_of(payload));
            if (error != AssetError::None)
            {
                return error;
            }
            const TextureView view = AssetTraits<Texture>::make_view(payload.data, payload.size);
            if (view.width == 0)
            {
                return AssetError::InvalidData;
            }
            return export_tga(view, writer);
        }

        // ------------------------------------------------------------------ AudioClip 回调

        AssetError validate_audio_clip_cb(void* user, PayloadView payload) noexcept
        {
            (void)user;
            return validate_audio_clip_payload(byte_view_of(payload));
        }

        AssetError parse_wav(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            AudioClipData data{};
            AssetError error = import_wav(context.input, data);
            if (error != AssetError::None)
            {
                return error;
            }
            std::vector<std::byte> payload;
            error = encode_audio_clip_payload(data, payload);
            if (error != AssetError::None)
            {
                return error;
            }
            return set_payload_from_vector(builder, payload);
        }

        AssetError serialize_audio_clip_wav(void* user, const SerializeContext& context, PayloadView payload,
            AssetWriter& writer) noexcept
        {
            (void)user;
            (void)context;
            const AssetError error = validate_audio_clip_payload(byte_view_of(payload));
            if (error != AssetError::None)
            {
                return error;
            }
            const AudioClipView view = AssetTraits<AudioClip>::make_view(payload.data, payload.size);
            if (view.channel_count == 0)
            {
                return AssetError::InvalidData;
            }
            return export_wav(view, writer);
        }

        // ------------------------------------------------------------------ Document 回调

        AssetError validate_document_cb(void* user, PayloadView payload) noexcept
        {
            (void)user;
            return validate_document_payload(byte_view_of(payload));
        }

        AssetError parse_json_document(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            std::vector<std::byte> payload;
            const AssetError error = import_json_document(context.input, payload);
            if (error != AssetError::None)
            {
                return error;
            }
            return set_payload_from_vector(builder, payload);
        }

        AssetError serialize_document_json(void* user, const SerializeContext& context, PayloadView payload,
            AssetWriter& writer) noexcept
        {
            (void)user;
            (void)context;
            const DocumentView view = AssetTraits<Document>::make_view(payload.data, payload.size);
            if (view.text.empty())
            {
                return AssetError::InvalidData;
            }
            return export_json_document(view, writer);
        }

        // ------------------------------------------------------------------ DataTable 回调

        AssetError validate_data_table_cb(void* user, PayloadView payload) noexcept
        {
            (void)user;
            return validate_data_table_payload(byte_view_of(payload));
        }

        AssetError parse_delimited(void* user, const ImportContext& context, AssetBuilder& builder,
            char delimiter) noexcept
        {
            (void)user;
            DataTableData data{};
            AssetError error = import_delimited(context.input, delimiter, data);
            if (error != AssetError::None)
            {
                return error;
            }
            std::vector<std::byte> payload;
            error = encode_data_table_payload(data, payload);
            if (error != AssetError::None)
            {
                return error;
            }
            return set_payload_from_vector(builder, payload);
        }

        AssetError parse_csv(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            return parse_delimited(user, context, builder, ',');
        }

        AssetError parse_tsv(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            return parse_delimited(user, context, builder, '\t');
        }

        AssetError serialize_delimited(void* user, const SerializeContext& context, PayloadView payload,
            AssetWriter& writer, char delimiter) noexcept
        {
            (void)user;
            (void)context;
            const AssetError error = validate_data_table_payload(byte_view_of(payload));
            if (error != AssetError::None)
            {
                return error;
            }
            const DataTableView view = AssetTraits<DataTable>::make_view(payload.data, payload.size);
            if (view.columns.empty())
            {
                return AssetError::InvalidData;
            }
            return export_delimited(view, delimiter, writer);
        }

        AssetError serialize_csv(void* user, const SerializeContext& context, PayloadView payload,
            AssetWriter& writer) noexcept
        {
            return serialize_delimited(user, context, payload, writer, ',');
        }

        AssetError serialize_tsv(void* user, const SerializeContext& context, PayloadView payload,
            AssetWriter& writer) noexcept
        {
            return serialize_delimited(user, context, payload, writer, '\t');
        }

        // ------------------------------------------------------------------ 规格表与能力清单

        struct MediaCodecSpec
        {
            std::string_view    format_key{};
            std::string_view    type_key{};
            std::string_view    extension{};
            std::string_view    codec_id{};
            std::size_t         alignment       = 1;
            ProbeFn             probe           = nullptr;
            ParseFn             parse           = nullptr;
            SerializeFn         serialize       = nullptr;
            ValidateFn          validate        = nullptr;
        };

        inline constexpr MediaCodecSpec kMediaCodecSpecs[] =
        {
            // Texture（默认布局对齐 8，规范载荷 64 字节头 + 像素区）
            { kTextureFormatKeyBmpV1, kTypeKeyTexture, "bmp", "idasset.media.bmp.v1", 8,
              &probe_bmp_cb, &parse_bmp, &serialize_texture_bmp, &validate_texture_cb },
            { kTextureFormatKeyTgaV1, kTypeKeyTexture, "tga", "idasset.media.tga.v1", 8,
              nullptr, &parse_tga, &serialize_texture_tga, &validate_texture_cb },
            { kTextureFormatKeyPngV1, kTypeKeyTexture, "png", "idasset.media.png.v1", 8,
              &probe_png_cb, &parse_png, nullptr, &validate_texture_cb },
            { kTextureFormatKeyJpgV1, kTypeKeyTexture, "jpg", "idasset.media.jpg.v1", 8,
              &probe_jpeg_cb, &parse_jpeg, nullptr, &validate_texture_cb },
            { kTextureFormatKeyJpegV1, kTypeKeyTexture, "jpeg", "idasset.media.jpeg.v1", 8,
              nullptr, &parse_jpeg, nullptr, &validate_texture_cb },
            { kTextureFormatKeyHdrV1, kTypeKeyTexture, "hdr", "idasset.media.hdr.v1", 8,
              &probe_hdr_cb, &parse_hdr, nullptr, &validate_texture_cb },
            // AudioClip（交错 f32 采样区按 4 字节对齐，布局与 codec 对齐取 8）
            { kAudioClipFormatKeyWavV1, kTypeKeyAudioClip, "wav", "idasset.media.wav.v1", 8,
              &probe_wav_cb, &parse_wav, &serialize_audio_clip_wav, &validate_audio_clip_cb },
            // Document（UTF-8 JSON 文本，无对齐要求）
            { kDocumentFormatKeyJsonV1, kTypeKeyDocument, "json", "idasset.media.json.v1", 1,
              nullptr, &parse_json_document, &serialize_document_json, &validate_document_cb },
            // DataTable（定宽 u64 列数组按 8 字节对齐）
            { kDataTableFormatKeyCsvV1, kTypeKeyDataTable, "csv", "idasset.media.csv.v1", 8,
              nullptr, &parse_csv, &serialize_csv, &validate_data_table_cb },
            { kDataTableFormatKeyTsvV1, kTypeKeyDataTable, "tsv", "idasset.media.tsv.v1", 8,
              nullptr, &parse_tsv, &serialize_tsv, &validate_data_table_cb },
        };

        constexpr MediaFormatCapability make_capability(const MediaCodecSpec& spec) noexcept
        {
            return MediaFormatCapability{ spec.format_key, spec.type_key, spec.extension,
                kBuiltinMediaCodecVersion, kMediaSchemaVersion, spec.probe != nullptr, spec.parse != nullptr,
                spec.serialize != nullptr, spec.validate != nullptr };
        }

        constexpr std::array<MediaFormatCapability, std::size(kMediaCodecSpecs)> build_capabilities() noexcept
        {
            std::array<MediaFormatCapability, std::size(kMediaCodecSpecs)> result{};
            for (std::size_t index = 0; index < result.size(); ++index)
            {
                result[index] = make_capability(kMediaCodecSpecs[index]);
            }
            return result;
        }

        inline constexpr auto kMediaCapabilities = build_capabilities();

        struct MediaBuiltinType
        {
            std::string_view    type_key{};
            AssetTypeUINT       type_code       = 0;
            std::uint32_t       view_version    = 1;
            std::size_t         alignment       = 1;
        };

        inline constexpr MediaBuiltinType kMediaBuiltinTypes[] =
        {
            { kTypeKeyDocument, kDocumentTypeCode, 1, 1 },
            { kTypeKeyDataTable, kDataTableTypeCode, 1, 8 },
            { kTypeKeyTexture, kTextureTypeCode, 1, 8 },
            { kTypeKeyAudioClip, kAudioClipTypeCode, 1, 8 },
        };

        // 与 Registry.cpp 的条目填充同形：内置编号区不能经 register_type 登记，故直接写类型条目；
        // 布局与 codec 仍经 P1 的 registry_register_layout / registry_register_codec 校验。
        void append_builtin_type(Registry& registry, const MediaBuiltinType& type) noexcept
        {
            TypeRecord& record = registry.types[registry.type_count];
            record = TypeRecord{};
            record.used = true;
            record.type_code = type.type_code;
            for (std::size_t index = 0; index < type.type_key.size() && index < kMaxKeyBytes; ++index)
            {
                record.type_key[index] = type.type_key[index];
            }
            record.type_key[type.type_key.size() < kMaxKeyBytes ? type.type_key.size() : kMaxKeyBytes] = '\0';
            for (std::size_t index = 0; index < kLayoutKeyDefault.size(); ++index)
            {
                record.default_layout_key[index] = kLayoutKeyDefault[index];
            }
            record.default_layout_key[kLayoutKeyDefault.size()] = '\0';
            record.layout_count = 0;
            ++registry.type_count;
        }
    } // namespace

    AssetError register_media_builtins(Registry& registry) noexcept
    {
        for (const MediaBuiltinType& type : kMediaBuiltinTypes)
        {
            if (registry.type_count >= kMaxRegisteredTypes)
            {
                return AssetError::CapacityExceeded;
            }
            const TypeRecord* existing = find_type_by_code(registry, static_cast<std::uint32_t>(type.type_code));
            if (existing != nullptr)
            {
                if (record_text(existing->type_key) != type.type_key)
                {
                    return AssetError::InvalidData;         // 编号已被别的类型占用
                }
            }
            else
            {
                if (find_type_by_key(registry, type.type_key) != nullptr)
                {
                    return AssetError::InvalidData;         // 类型键已注册为别的编号
                }
                append_builtin_type(registry, type);
                existing = &registry.types[registry.type_count - 1u];
            }

            const LayoutRecord* layout = find_layout_by_key(*existing, kLayoutKeyDefault);
            if (layout == nullptr)
            {
                LayoutDesc desc{};
                desc.type_key = type.type_key;
                desc.layout_key = kLayoutKeyDefault;
                desc.view_version = type.view_version;
                desc.alignment = type.alignment;
                const AssetError error = registry_register_layout(registry, desc);
                if (error != AssetError::None)
                {
                    return error;
                }
            }
            else if (layout->layout_index != 0 || layout->view_version != type.view_version
                     || layout->alignment != type.alignment)
            {
                return AssetError::InvalidData;             // 既有默认布局与媒体契约不一致
            }
        }

        for (const MediaCodecSpec& spec : kMediaCodecSpecs)
        {
            if (find_codec(registry, spec.type_key, kLayoutKeyDefault, spec.format_key) != nullptr)
            {
                continue;                                   // 幂等：已注册的同 (类型, 布局, 格式) 直接跳过
            }
            CodecDesc desc{};
            desc.type_key = spec.type_key;
            desc.layout_key = kLayoutKeyDefault;
            desc.format_key = spec.format_key;
            desc.codec_id = spec.codec_id;
            desc.extension = spec.extension;
            desc.codec_version = kBuiltinMediaCodecVersion;
            desc.schema_version = kMediaSchemaVersion;
            desc.alignment = spec.alignment;
            desc.is_full_file = true;
            desc.user = nullptr;
            desc.probe = spec.probe;
            desc.parse = spec.parse;
            desc.deserialize = nullptr;
            desc.serialize = spec.serialize;
            desc.validate = spec.validate;
            const AssetError error = registry_register_builtin_codec(registry, desc);
            if (error != AssetError::None)
            {
                return error;
            }
        }
        return AssetError::None;
    }

    bool is_media_type_key(std::string_view type_key) noexcept
    {
        return type_key == kTypeKeyTexture || type_key == kTypeKeyAudioClip
            || type_key == kTypeKeyDocument || type_key == kTypeKeyDataTable;
    }

    bool is_media_codec_id(std::string_view codec_id) noexcept
    {
        for (const MediaCodecSpec& spec : kMediaCodecSpecs)
        {
            if (codec_id == spec.codec_id)
            {
                return true;
            }
        }
        return false;
    }

    std::string_view media_type_key_of_code(std::uint32_t type_code) noexcept
    {
        switch (type_code)
        {
        case kDocumentTypeCode:     return kTypeKeyDocument;
        case kDataTableTypeCode:    return kTypeKeyDataTable;
        case kTextureTypeCode:      return kTypeKeyTexture;
        case kAudioClipTypeCode:    return kTypeKeyAudioClip;
        default:                    return {};
        }
    }

    AssetError media_validate_canonical_payload(std::uint32_t type_code, ByteView payload) noexcept
    {
        switch (type_code)
        {
        case kTextureTypeCode:      return validate_texture_payload(payload);
        case kAudioClipTypeCode:    return validate_audio_clip_payload(payload);
        case kDocumentTypeCode:     return validate_document_payload(payload);
        case kDataTableTypeCode:    return validate_data_table_payload(payload);
        default:                    return AssetError::UnsupportedOperation;
        }
    }

    AssetError media_build_idas_file(std::uint32_t type_code, std::string_view variant, std::uint32_t revision,
        const AssetId& asset_id, ByteView canonical_payload, std::byte*& out_bytes, std::size_t& out_size) noexcept
    {
        out_bytes = nullptr;
        out_size = 0;
        const std::string_view type_key = media_type_key_of_code(type_code);
        if (type_key.empty())
        {
            return AssetError::UnsupportedOperation;
        }
        const AssetError validate_error = media_validate_canonical_payload(type_code, canonical_payload);
        if (validate_error != AssetError::None)
        {
            return validate_error;
        }
        MetaRecord meta{};
        const AssetError meta_error = make_meta_record(type_key, kFormatKeyIdasV1, kLayoutKeyDefault, variant,
            revision, nullptr, 0, meta);
        if (meta_error != AssetError::None)
        {
            return meta_error;
        }
        return build_idas_default_file(meta, kBuiltinSchemaVersion, asset_id, canonical_payload, out_bytes, out_size);
    }

    AssetError media_decode_idas_file(std::uint32_t type_code, ByteView file_bytes, IdasDecoded& out) noexcept
    {
        const std::string_view type_key = media_type_key_of_code(type_code);
        if (type_key.empty())
        {
            return AssetError::UnsupportedOperation;
        }
        IdasDecoded decoded{};
        const AssetError decode_error = decode_idas_default_file(file_bytes, decoded);
        if (decode_error != AssetError::None)
        {
            return decode_error;
        }
        if (meta_text(decoded.meta.type_key) != type_key)
        {
            return AssetError::TypeMismatch;
        }
        if (meta_text(decoded.meta.layout_key) != kLayoutKeyDefault)
        {
            return AssetError::LayoutMismatch;
        }
        if (meta_text(decoded.meta.format_key) != kFormatKeyIdasV1)
        {
            return AssetError::UnknownFormat;
        }
        const AssetError payload_error = media_validate_canonical_payload(type_code, decoded.payload);
        if (payload_error != AssetError::None)
        {
            return payload_error;
        }
        out = decoded;
        return AssetError::None;
    }

    std::span<const MediaFormatCapability> media_format_capabilities() noexcept
    {
        return std::span<const MediaFormatCapability>(kMediaCapabilities.data(), kMediaCapabilities.size());
    }

    const MediaFormatCapability* media_find_format_capability(std::string_view format_key) noexcept
    {
        for (const MediaFormatCapability& capability : kMediaCapabilities)
        {
            if (capability.format_key == format_key)
            {
                return &capability;
            }
        }
        return nullptr;
    }
} // namespace ID::Asset::Detail
