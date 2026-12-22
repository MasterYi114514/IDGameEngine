#include "Import/Mesh/MaterialPayload.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string_view>
#include <type_traits>

#include "IDAssetLifeCycle.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：Material 规范载荷的校验、磁盘 Schema v1 编解码、CPU 规范块构建与视图实现。
 *
 *  - 规范字符串池 = 纹理路径字节池 + 材质名；材质名偏移指向追加在路径池之后的字节；
 *  - 磁盘编码逐字段小端写出（不写 C++ padding），节按 16 字节对齐、间隙零填充；
 *  - CPU 规范块用本机表示的私有头加真实构造的 `MaterialTextureRef` 对象与字符池；
 *  - 任何失败都不返回半成品。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::uint32_t kMaterialCpuMagic   = 0x4C54414Du;     // "MATL" 的小端 u32
        constexpr std::uint32_t kMaterialCpuVersion = 1u;

        constexpr std::uint32_t kCpuFlagDoubleSided = 1u << 0;

        constexpr std::size_t kDiskOffsetMagic          = 0;
        constexpr std::size_t kDiskOffsetVersion        = 4;
        constexpr std::size_t kDiskOffsetHeaderBytes    = 6;
        constexpr std::size_t kDiskOffsetFlags          = 8;
        constexpr std::size_t kDiskOffsetIllum          = 12;
        constexpr std::size_t kDiskOffsetAlphaMode      = 16;
        constexpr std::size_t kDiskOffsetTextureCount   = 20;
        constexpr std::size_t kDiskOffsetPoolBytes      = 24;
        constexpr std::size_t kDiskOffsetNameOffset     = 28;
        constexpr std::size_t kDiskOffsetNameLength     = 32;
        constexpr std::size_t kDiskOffsetTextures       = 36;
        constexpr std::size_t kDiskOffsetPool           = 40;
        constexpr std::size_t kDiskOffsetTotalBytes     = 44;
        constexpr std::size_t kDiskOffsetBaseColor      = 48;
        constexpr std::size_t kDiskOffsetEmissive       = 64;
        constexpr std::size_t kDiskOffsetAmbient        = 76;
        constexpr std::size_t kDiskOffsetSpecular       = 88;
        constexpr std::size_t kDiskOffsetMetallic       = 100;
        constexpr std::size_t kDiskOffsetRoughness      = 104;
        constexpr std::size_t kDiskOffsetShininess      = 108;
        constexpr std::size_t kDiskOffsetOpacity        = 112;
        constexpr std::size_t kDiskOffsetReserved       = 116;

        constexpr std::size_t kTextureOffsetSlot        = 0;
        constexpr std::size_t kTextureOffsetClamped     = 1;
        constexpr std::size_t kTextureOffsetReserved0   = 2;
        constexpr std::size_t kTextureOffsetPathOffset  = 4;
        constexpr std::size_t kTextureOffsetPathLength  = 8;
        constexpr std::size_t kTextureOffsetOffset      = 12;
        constexpr std::size_t kTextureOffsetScale       = 24;
        constexpr std::size_t kTextureOffsetBump        = 36;
        constexpr std::size_t kTextureOffsetReserved1   = 40;

        struct MaterialCpuHeader
        {
            std::uint32_t           magic;
            std::uint32_t           version;
            std::uint32_t           texture_count;
            std::uint32_t           pool_bytes;
            std::uint32_t           name_offset;
            std::uint32_t           name_length;
            std::uint32_t           textures_offset;
            std::uint32_t           pool_offset;
            std::uint32_t           total_bytes;
            std::uint32_t           illum;
            std::array<float, 4>    base_color;
            std::array<float, 3>    emissive;
            std::array<float, 3>    ambient;
            std::array<float, 3>    specular;
            float                   metallic;
            float                   roughness;
            float                   shininess;
            float                   opacity;
            std::uint32_t           flags;
            std::uint32_t           alpha_mode;
            std::uint32_t           reserved[2];
        };

        static_assert(std::is_trivially_copyable_v<MaterialCpuHeader>, "MaterialCpuHeader 必须可平凡复制");
        static_assert(std::is_standard_layout_v<MaterialCpuHeader>, "MaterialCpuHeader 必须标准布局");
        static_assert(sizeof(MaterialCpuHeader) == 124, "MaterialCpuHeader 只含 4 字节对齐的标量字段且无填充");
        static_assert(alignof(MaterialCpuHeader) == 4, "MaterialCpuHeader 的对齐必须是 4 字节");

        struct MaterialLayout
        {
            std::uint64_t   total_bytes     = 0;
            std::uint64_t   textures_offset = 0;
            std::uint64_t   pool_offset     = 0;
        };

        ID_FORCEINLINE std::uint64_t align16(std::uint64_t value) noexcept
        {
            return (value + 15u) & ~std::uint64_t{ 15 };
        }

        ID_FORCEINLINE std::uint64_t align_up(std::uint64_t value, std::uint64_t alignment) noexcept
        {
            return (value + (alignment - 1u)) & ~(alignment - 1u);
        }

        void place_section(std::uint64_t& cursor, std::uint64_t size, std::uint64_t alignment,
                           std::uint64_t& offset) noexcept
        {
            if (size == 0)
            {
                offset = 0;
                return;
            }
            const std::uint64_t aligned = align_up(cursor, alignment);
            offset = aligned;
            cursor = aligned + size;
        }

        MaterialLayout compute_disk_layout(std::uint64_t texture_count, std::uint64_t pool_bytes) noexcept
        {
            MaterialLayout layout{};
            std::uint64_t cursor = kMaterialPayloadHeaderBytes;
            place_section(cursor, texture_count * kMaterialTextureRecordBytes, 16, layout.textures_offset);
            place_section(cursor, pool_bytes, 16, layout.pool_offset);
            layout.total_bytes = cursor;
            return layout;
        }

        MaterialLayout compute_cpu_layout(std::uint64_t texture_count, std::uint64_t pool_bytes) noexcept
        {
            MaterialLayout layout{};
            std::uint64_t cursor = sizeof(MaterialCpuHeader);
            place_section(cursor, texture_count * sizeof(MaterialTextureRef), alignof(MaterialTextureRef),
                          layout.textures_offset);
            place_section(cursor, pool_bytes, alignof(char), layout.pool_offset);
            layout.total_bytes = cursor;
            return layout;
        }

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

        void write_float_le(std::byte* destination, float value) noexcept
        {
            write_u32_le(destination, std::bit_cast<std::uint32_t>(value));
        }

        std::uint16_t read_u16_le(const std::byte* source) noexcept
        {
            return static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(source[0]))
                 | static_cast<std::uint16_t>(
                     static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(source[1])) << 8);
        }

        std::uint32_t read_u32_le(const std::byte* source) noexcept
        {
            const std::uint32_t b0 = std::to_integer<std::uint8_t>(source[0]);
            const std::uint32_t b1 = std::to_integer<std::uint8_t>(source[1]);
            const std::uint32_t b2 = std::to_integer<std::uint8_t>(source[2]);
            const std::uint32_t b3 = std::to_integer<std::uint8_t>(source[3]);
            return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
        }

        float read_float_le(const std::byte* source) noexcept
        {
            return std::bit_cast<float>(read_u32_le(source));
        }

        bool all_finite(const float* values, std::size_t count) noexcept
        {
            for (std::size_t i = 0; i < count; ++i)
            {
                if (!std::isfinite(values[i]))
                {
                    return false;
                }
            }
            return true;
        }

        bool valid_pool_range(std::uint32_t offset, std::uint32_t length, std::uint64_t pool_bytes) noexcept
        {
            return static_cast<std::uint64_t>(offset) <= pool_bytes
                && static_cast<std::uint64_t>(length) <= pool_bytes - static_cast<std::uint64_t>(offset);
        }

        bool utf8_range(const std::string& pool, std::uint32_t offset, std::uint32_t length) noexcept
        {
            if (length == 0)
            {
                return true;
            }
            const std::byte* const bytes = reinterpret_cast<const std::byte*>(pool.data()) + offset;
            return Types::is_valid_utf8(bytes, length);
        }

        bool is_zero_range(const std::byte* base, std::uint64_t begin, std::uint64_t end) noexcept
        {
            for (std::uint64_t index = begin; index < end; ++index)
            {
                if (std::to_integer<std::uint8_t>(base[index]) != 0)
                {
                    return false;
                }
            }
            return true;
        }

        bool has_zero_padding(const std::byte* base, const MaterialLayout& layout, const std::uint64_t offsets[2],
                              const std::uint64_t sizes[2], std::uint64_t header_bytes) noexcept
        {
            std::uint64_t cursor = header_bytes;
            for (std::size_t section = 0; section < 2; ++section)
            {
                if (sizes[section] == 0)
                {
                    continue;
                }
                if (offsets[section] < cursor || !is_zero_range(base, cursor, offsets[section]))
                {
                    return false;
                }
                cursor = offsets[section] + sizes[section];
            }
            return cursor <= layout.total_bytes && is_zero_range(base, cursor, layout.total_bytes);
        }
    } // namespace

    Result<void> validate_material_data(const MaterialData& data, const MaterialPayloadLimits& limits) noexcept
    {
        constexpr std::uint64_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();
        const std::uint64_t path_pool_bytes = data.string_pool.size();
        const std::uint64_t name_bytes = data.name.size();
        if (data.textures.size() > limits.max_textures || data.textures.size() > kMaxU32)
        {
            set_error_text("Material 校验：纹理引用数超过配额");
            return AssetError::OutOfBudget;
        }
        if (path_pool_bytes > kMaxU32 || name_bytes > kMaxU32)
        {
            set_error_text("Material 校验：字符串池或材质名超过 32 位长度上限");
            return AssetError::OutOfBudget;
        }
        const std::uint64_t pool_bytes = path_pool_bytes + name_bytes;
        if (pool_bytes > limits.max_pool_bytes || pool_bytes > kMaxU32)
        {
            set_error_text("Material 校验：规范字符串池字节数超过配额");
            return AssetError::OutOfBudget;
        }
        if (!Types::is_valid_utf8(reinterpret_cast<const std::byte*>(data.string_pool.data()), path_pool_bytes)
            || !Types::is_valid_utf8(reinterpret_cast<const std::byte*>(data.name.data()), name_bytes))
        {
            set_error_text("Material 校验：材质名或纹理路径池不是合法 UTF-8");
            return AssetError::InvalidData;
        }

        const float scalars[4 + 3 + 3 + 3 + 4] = {
            data.base_color[0], data.base_color[1], data.base_color[2], data.base_color[3],
            data.emissive[0], data.emissive[1], data.emissive[2],
            data.ambient[0], data.ambient[1], data.ambient[2],
            data.specular[0], data.specular[1], data.specular[2],
            data.metallic, data.roughness, data.shininess, data.opacity,
        };
        if (!all_finite(scalars, sizeof(scalars) / sizeof(scalars[0])))
        {
            set_error_text("Material 校验：材质标量包含非有限浮点值");
            return AssetError::InvalidData;
        }
        if (data.illum > 10u)
        {
            set_error_text("Material 校验：illum 必须在 0..10 内");
            return AssetError::InvalidData;
        }
        if (to_material_alpha_mode_uint(data.alpha_mode) >= to_material_alpha_mode_uint(MaterialAlphaMode::Count))
        {
            set_error_text("Material 校验：透明模式枚举非法");
            return AssetError::InvalidData;
        }

        for (const MaterialTextureRef& texture : data.textures)
        {
            if (to_material_texture_slot_uint(texture.slot) >= to_material_texture_slot_uint(MaterialTextureSlot::Count))
            {
                set_error_text("Material 校验：纹理槽枚举非法");
                return AssetError::InvalidData;
            }
            if (!valid_pool_range(texture.path_offset, texture.path_length, path_pool_bytes))
            {
                set_error_text("Material 校验：纹理路径范围越出路径池");
                return AssetError::InvalidData;
            }
            if (!utf8_range(data.string_pool, texture.path_offset, texture.path_length))
            {
                set_error_text("Material 校验：纹理路径不是合法 UTF-8");
                return AssetError::InvalidData;
            }
            const float parameters[3 + 3 + 1] = {
                texture.offset[0], texture.offset[1], texture.offset[2],
                texture.scale[0], texture.scale[1], texture.scale[2],
                texture.bump_multiplier,
            };
            if (!all_finite(parameters, sizeof(parameters) / sizeof(parameters[0])))
            {
                set_error_text("Material 校验：纹理参数包含非有限浮点值");
                return AssetError::InvalidData;
            }
        }

        const MaterialLayout disk_layout = compute_disk_layout(data.textures.size(), pool_bytes);
        const MaterialLayout cpu_layout = compute_cpu_layout(data.textures.size(), pool_bytes);
        if (disk_layout.total_bytes > limits.max_total_bytes || cpu_layout.total_bytes > limits.max_total_bytes
            || disk_layout.total_bytes > kMaxU32 || cpu_layout.total_bytes > kMaxU32)
        {
            set_error_text("Material 校验：块字节数超过配额或 32 位上限");
            return AssetError::OutOfBudget;
        }
        return Result<void>::success();
    }

    Result<std::vector<std::byte>> encode_material_payload(const MaterialData& data,
                                                           const MaterialPayloadLimits& limits)
    {
        const Result<void> validated = validate_material_data(data, limits);
        if (!validated)
        {
            return validated.error();
        }

        const std::uint64_t texture_count = data.textures.size();
        const std::uint64_t path_pool_bytes = data.string_pool.size();
        const std::uint64_t name_offset = path_pool_bytes;
        const std::uint64_t name_length = data.name.size();
        const std::uint64_t pool_bytes = path_pool_bytes + name_length;
        const MaterialLayout layout = compute_disk_layout(texture_count, pool_bytes);

        std::vector<std::byte> block(static_cast<std::size_t>(layout.total_bytes), std::byte{ 0 });
        std::byte* const base = block.data();

        base[kDiskOffsetMagic + 0] = std::byte{ 'M' };
        base[kDiskOffsetMagic + 1] = std::byte{ 'A' };
        base[kDiskOffsetMagic + 2] = std::byte{ 'T' };
        base[kDiskOffsetMagic + 3] = std::byte{ 'L' };
        write_u16_le(base + kDiskOffsetVersion, static_cast<std::uint16_t>(kMaterialPayloadSchemaVersion));
        write_u16_le(base + kDiskOffsetHeaderBytes, static_cast<std::uint16_t>(kMaterialPayloadHeaderBytes));
        write_u32_le(base + kDiskOffsetFlags, data.double_sided ? kCpuFlagDoubleSided : 0u);
        write_u32_le(base + kDiskOffsetIllum, data.illum);
        write_u32_le(base + kDiskOffsetAlphaMode, static_cast<std::uint32_t>(to_material_alpha_mode_uint(data.alpha_mode)));
        write_u32_le(base + kDiskOffsetTextureCount, static_cast<std::uint32_t>(texture_count));
        write_u32_le(base + kDiskOffsetPoolBytes, static_cast<std::uint32_t>(pool_bytes));
        write_u32_le(base + kDiskOffsetNameOffset, static_cast<std::uint32_t>(name_offset));
        write_u32_le(base + kDiskOffsetNameLength, static_cast<std::uint32_t>(name_length));
        write_u32_le(base + kDiskOffsetTextures, static_cast<std::uint32_t>(layout.textures_offset));
        write_u32_le(base + kDiskOffsetPool, static_cast<std::uint32_t>(layout.pool_offset));
        write_u32_le(base + kDiskOffsetTotalBytes, static_cast<std::uint32_t>(layout.total_bytes));
        for (std::size_t i = 0; i < 4; ++i)
        {
            write_float_le(base + kDiskOffsetBaseColor + i * sizeof(float), data.base_color[i]);
        }
        for (std::size_t i = 0; i < 3; ++i)
        {
            write_float_le(base + kDiskOffsetEmissive + i * sizeof(float), data.emissive[i]);
            write_float_le(base + kDiskOffsetAmbient + i * sizeof(float), data.ambient[i]);
            write_float_le(base + kDiskOffsetSpecular + i * sizeof(float), data.specular[i]);
        }
        write_float_le(base + kDiskOffsetMetallic, data.metallic);
        write_float_le(base + kDiskOffsetRoughness, data.roughness);
        write_float_le(base + kDiskOffsetShininess, data.shininess);
        write_float_le(base + kDiskOffsetOpacity, data.opacity);

        if (layout.textures_offset != 0)
        {
            std::byte* const destination = base + layout.textures_offset;
            for (std::size_t i = 0; i < data.textures.size(); ++i)
            {
                const MaterialTextureRef& texture = data.textures[i];
                std::byte* const record = destination + i * kMaterialTextureRecordBytes;
                record[kTextureOffsetSlot] = static_cast<std::byte>(to_material_texture_slot_uint(texture.slot));
                record[kTextureOffsetClamped] = static_cast<std::byte>(texture.is_clamped ? 1 : 0);
                write_u16_le(record + kTextureOffsetReserved0, 0u);
                write_u32_le(record + kTextureOffsetPathOffset, texture.path_offset);
                write_u32_le(record + kTextureOffsetPathLength, texture.path_length);
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    write_float_le(record + kTextureOffsetOffset + axis * sizeof(float), texture.offset[axis]);
                    write_float_le(record + kTextureOffsetScale + axis * sizeof(float), texture.scale[axis]);
                }
                write_float_le(record + kTextureOffsetBump, texture.bump_multiplier);
                write_u32_le(record + kTextureOffsetReserved1, 0u);
                write_u32_le(record + kTextureOffsetReserved1 + 4, 0u);
            }
        }
        if (layout.pool_offset != 0)
        {
            std::byte* const destination = base + layout.pool_offset;
            if (path_pool_bytes > 0)
            {
                std::memcpy(destination, data.string_pool.data(), path_pool_bytes);
            }
            if (name_length > 0)
            {
                std::memcpy(destination + name_offset, data.name.data(), name_length);
            }
        }
        return block;
    }

    Result<MaterialData> decode_material_payload(std::span<const std::byte> bytes,
                                                 const MaterialPayloadLimits& limits)
    {
        constexpr std::uint64_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();
        if (bytes.size() < kMaterialPayloadHeaderBytes)
        {
            set_error_text("Material 载荷解码：字节数小于 128 字节头");
            return AssetError::InvalidData;
        }
        const std::byte* const base = bytes.data();
        if (std::to_integer<std::uint8_t>(base[0]) != 'M' || std::to_integer<std::uint8_t>(base[1]) != 'A'
            || std::to_integer<std::uint8_t>(base[2]) != 'T' || std::to_integer<std::uint8_t>(base[3]) != 'L')
        {
            set_error_text("Material 载荷解码：magic 不是 MATL");
            return AssetError::InvalidData;
        }
        if (read_u16_le(base + kDiskOffsetVersion) != kMaterialPayloadSchemaVersion)
        {
            set_error_text("Material 载荷解码：schema_version 不受支持");
            return AssetError::UnsupportedVersion;
        }
        if (read_u16_le(base + kDiskOffsetHeaderBytes) != kMaterialPayloadHeaderBytes)
        {
            set_error_text("Material 载荷解码：header_bytes 必须为 128");
            return AssetError::InvalidData;
        }
        const std::uint32_t flags = read_u32_le(base + kDiskOffsetFlags);
        if ((flags & ~kCpuFlagDoubleSided) != 0u)
        {
            set_error_text("Material 载荷解码：flags 含未知特性位");
            return AssetError::InvalidData;
        }
        for (std::size_t index = kDiskOffsetReserved; index < kMaterialPayloadHeaderBytes; ++index)
        {
            if (std::to_integer<std::uint8_t>(base[index]) != 0)
            {
                set_error_text("Material 载荷解码：reserved 区域必须为 0");
                return AssetError::InvalidData;
            }
        }

        const std::uint32_t texture_count = read_u32_le(base + kDiskOffsetTextureCount);
        const std::uint32_t pool_bytes = read_u32_le(base + kDiskOffsetPoolBytes);
        const std::uint32_t name_offset = read_u32_le(base + kDiskOffsetNameOffset);
        const std::uint32_t name_length = read_u32_le(base + kDiskOffsetNameLength);
        const std::uint32_t textures_offset = read_u32_le(base + kDiskOffsetTextures);
        const std::uint32_t pool_offset = read_u32_le(base + kDiskOffsetPool);
        const std::uint32_t total_bytes = read_u32_le(base + kDiskOffsetTotalBytes);

        if (texture_count > limits.max_textures || pool_bytes > limits.max_pool_bytes)
        {
            set_error_text("Material 载荷解码：纹理数或池字节数超过配额");
            return AssetError::OutOfBudget;
        }
        if (static_cast<std::uint64_t>(total_bytes) != static_cast<std::uint64_t>(bytes.size()))
        {
            set_error_text("Material 载荷解码：total_bytes 与输入字节数不一致");
            return AssetError::InvalidData;
        }
        if (total_bytes > limits.max_total_bytes)
        {
            set_error_text("Material 载荷解码：块字节数超过配额");
            return AssetError::OutOfBudget;
        }
        if (static_cast<std::uint64_t>(name_offset) + static_cast<std::uint64_t>(name_length)
            > static_cast<std::uint64_t>(pool_bytes))
        {
            set_error_text("Material 载荷解码：材质名范围越出字符串池");
            return AssetError::InvalidData;
        }

        const MaterialLayout layout = compute_disk_layout(texture_count, pool_bytes);
        if (layout.textures_offset != textures_offset || layout.pool_offset != pool_offset
            || layout.total_bytes != total_bytes)
        {
            set_error_text("Material 载荷解码：节偏移或总长不符合规范布局");
            return AssetError::InvalidData;
        }
        if (layout.total_bytes > kMaxU32)
        {
            set_error_text("Material 载荷解码：块字节数超过 32 位上限");
            return AssetError::OutOfBudget;
        }

        const std::uint64_t offsets[2] = { layout.textures_offset, layout.pool_offset };
        const std::uint64_t sizes[2] = {
            static_cast<std::uint64_t>(texture_count) * kMaterialTextureRecordBytes,
            static_cast<std::uint64_t>(pool_bytes),
        };
        if (!has_zero_padding(base, layout, offsets, sizes, kMaterialPayloadHeaderBytes))
        {
            set_error_text("Material 载荷解码：节间或节后填充字节必须为 0");
            return AssetError::InvalidData;
        }

        MaterialData data{};
        data.illum = read_u32_le(base + kDiskOffsetIllum);
        const std::uint32_t alpha_mode = read_u32_le(base + kDiskOffsetAlphaMode);
        if (alpha_mode >= to_material_alpha_mode_uint(MaterialAlphaMode::Count))
        {
            set_error_text("Material 载荷解码：透明模式枚举非法");
            return AssetError::InvalidData;
        }
        data.alpha_mode = to_material_alpha_mode(static_cast<MaterialAlphaModeUINT>(alpha_mode));
        data.double_sided = (flags & kCpuFlagDoubleSided) != 0;
        for (std::size_t i = 0; i < 4; ++i)
        {
            data.base_color[i] = read_float_le(base + kDiskOffsetBaseColor + i * sizeof(float));
        }
        for (std::size_t i = 0; i < 3; ++i)
        {
            data.emissive[i] = read_float_le(base + kDiskOffsetEmissive + i * sizeof(float));
            data.ambient[i] = read_float_le(base + kDiskOffsetAmbient + i * sizeof(float));
            data.specular[i] = read_float_le(base + kDiskOffsetSpecular + i * sizeof(float));
        }
        data.metallic = read_float_le(base + kDiskOffsetMetallic);
        data.roughness = read_float_le(base + kDiskOffsetRoughness);
        data.shininess = read_float_le(base + kDiskOffsetShininess);
        data.opacity = read_float_le(base + kDiskOffsetOpacity);

        if (layout.textures_offset != 0)
        {
            const std::byte* const source = base + layout.textures_offset;
            data.textures.resize(texture_count);
            for (std::size_t i = 0; i < texture_count; ++i)
            {
                const std::byte* const record = source + i * kMaterialTextureRecordBytes;
                MaterialTextureRef& texture = data.textures[i];
                const std::uint8_t slot_value = std::to_integer<std::uint8_t>(record[kTextureOffsetSlot]);
                if (slot_value >= to_material_texture_slot_uint(MaterialTextureSlot::Count))
                {
                    set_error_text("Material 载荷解码：纹理槽枚举非法");
                    return AssetError::InvalidData;
                }
                texture.slot = to_material_texture_slot(slot_value);
                const std::uint8_t clamped = std::to_integer<std::uint8_t>(record[kTextureOffsetClamped]);
                if (clamped > 1u)
                {
                    set_error_text("Material 载荷解码：is_clamped 必须为 0/1");
                    return AssetError::InvalidData;
                }
                texture.is_clamped = clamped != 0;
                if (read_u16_le(record + kTextureOffsetReserved0) != 0u
                    || read_u32_le(record + kTextureOffsetReserved1) != 0u
                    || read_u32_le(record + kTextureOffsetReserved1 + 4) != 0u)
                {
                    set_error_text("Material 载荷解码：纹理记录的保留字段必须为 0");
                    return AssetError::InvalidData;
                }
                texture.path_offset = read_u32_le(record + kTextureOffsetPathOffset);
                texture.path_length = read_u32_le(record + kTextureOffsetPathLength);
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    texture.offset[axis] = read_float_le(record + kTextureOffsetOffset + axis * sizeof(float));
                    texture.scale[axis] = read_float_le(record + kTextureOffsetScale + axis * sizeof(float));
                }
                texture.bump_multiplier = read_float_le(record + kTextureOffsetBump);
            }
        }
        if (layout.pool_offset != 0)
        {
            const std::string_view pool(reinterpret_cast<const char*>(base + layout.pool_offset), pool_bytes);
            data.string_pool.assign(pool.data(), name_offset);
            data.name.assign(pool.data() + name_offset, name_length);
        }

        const Result<void> validated = validate_material_data(data, limits);
        if (!validated)
        {
            return validated.error();
        }
        return data;
    }

    Result<CanonicalBlock> build_material_block(const MaterialData& data,
                                                const MaterialPayloadLimits& limits) noexcept
    {
        const Result<void> validated = validate_material_data(data, limits);
        if (!validated)
        {
            return validated.error();
        }

        const std::uint64_t texture_count = data.textures.size();
        const std::uint64_t path_pool_bytes = data.string_pool.size();
        const std::uint64_t name_offset = path_pool_bytes;
        const std::uint64_t name_length = data.name.size();
        const std::uint64_t pool_bytes = path_pool_bytes + name_length;
        const MaterialLayout layout = compute_cpu_layout(texture_count, pool_bytes);
        if (layout.total_bytes > limits.max_total_bytes
            || layout.total_bytes > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()))
        {
            set_error_text("Material 规范块构建：块字节数超过配额或 32 位上限");
            return AssetError::OutOfBudget;
        }

        Result<CanonicalBlock> allocated = allocate_canonical_block(static_cast<std::size_t>(layout.total_bytes));
        if (!allocated)
        {
            set_error_text("Material 规范块构建：对齐存储分配失败");
            return allocated.error();
        }
        const CanonicalBlock block = allocated.value();
        std::byte* const base = const_cast<std::byte*>(static_cast<const std::byte*>(block.data));
        std::memset(base, 0, block.size);

        const MaterialCpuHeader header{
            kMaterialCpuMagic, kMaterialCpuVersion,
            static_cast<std::uint32_t>(texture_count), static_cast<std::uint32_t>(pool_bytes),
            static_cast<std::uint32_t>(name_offset), static_cast<std::uint32_t>(name_length),
            static_cast<std::uint32_t>(layout.textures_offset), static_cast<std::uint32_t>(layout.pool_offset),
            static_cast<std::uint32_t>(layout.total_bytes), data.illum,
            data.base_color, data.emissive, data.ambient, data.specular,
            data.metallic, data.roughness, data.shininess, data.opacity,
            data.double_sided ? kCpuFlagDoubleSided : 0u,
            static_cast<std::uint32_t>(to_material_alpha_mode_uint(data.alpha_mode)),
            { 0u, 0u } };
        std::construct_at(reinterpret_cast<MaterialCpuHeader*>(base), header);

        if (layout.textures_offset != 0)
        {
            MaterialTextureRef* const objects = reinterpret_cast<MaterialTextureRef*>(base + layout.textures_offset);
            for (std::size_t i = 0; i < data.textures.size(); ++i)
            {
                std::construct_at(objects + i, data.textures[i]);
            }
        }
        if (layout.pool_offset != 0)
        {
            char* const characters = reinterpret_cast<char*>(base + layout.pool_offset);
            for (std::size_t i = 0; i < data.string_pool.size(); ++i)
            {
                std::construct_at(characters + i, data.string_pool[i]);
            }
            for (std::size_t i = 0; i < data.name.size(); ++i)
            {
                std::construct_at(characters + name_offset + i, data.name[i]);
            }
        }
        return block;
    }

    Result<MaterialData> unpack_material_block(const void* data, std::size_t size)
    {
        if (data == nullptr || size < sizeof(MaterialCpuHeader))
        {
            set_error_text("Material 规范块解包：块为空或小于私有头");
            return AssetError::InvalidData;
        }
        if ((reinterpret_cast<std::uintptr_t>(data) % alignof(MaterialCpuHeader)) != 0)
        {
            set_error_text("Material 规范块解包：块起址未按 4 字节对齐");
            return AssetError::InvalidData;
        }
        const MaterialCpuHeader* const header = reinterpret_cast<const MaterialCpuHeader*>(data);
        if (header->magic != kMaterialCpuMagic || header->version != kMaterialCpuVersion
            || header->reserved[0] != 0u || header->reserved[1] != 0u)
        {
            set_error_text("Material 规范块解包：私有头魔数、版本或保留字段非法");
            return AssetError::InvalidData;
        }
        if (static_cast<std::uint64_t>(header->total_bytes) != static_cast<std::uint64_t>(size))
        {
            set_error_text("Material 规范块解包：total_bytes 与块字节数不一致");
            return AssetError::InvalidData;
        }
        if ((header->flags & ~kCpuFlagDoubleSided) != 0u
            || header->alpha_mode >= to_material_alpha_mode_uint(MaterialAlphaMode::Count))
        {
            set_error_text("Material 规范块解包：flags 或透明模式非法");
            return AssetError::InvalidData;
        }
        if (static_cast<std::uint64_t>(header->name_offset) + static_cast<std::uint64_t>(header->name_length)
            > static_cast<std::uint64_t>(header->pool_bytes))
        {
            set_error_text("Material 规范块解包：材质名范围越出字符串池");
            return AssetError::InvalidData;
        }

        const std::uint64_t texture_count = header->texture_count;
        const std::uint64_t pool_bytes = header->pool_bytes;
        const MaterialLayout layout = compute_cpu_layout(texture_count, pool_bytes);
        if (layout.textures_offset != header->textures_offset || layout.pool_offset != header->pool_offset
            || layout.total_bytes != header->total_bytes)
        {
            set_error_text("Material 规范块解包：节偏移或总长不符合 CPU 布局");
            return AssetError::InvalidData;
        }

        const std::byte* const base = static_cast<const std::byte*>(data);
        MaterialData out{};
        out.base_color = header->base_color;
        out.emissive = header->emissive;
        out.ambient = header->ambient;
        out.specular = header->specular;
        out.metallic = header->metallic;
        out.roughness = header->roughness;
        out.shininess = header->shininess;
        out.opacity = header->opacity;
        out.illum = header->illum;
        out.alpha_mode = to_material_alpha_mode(static_cast<MaterialAlphaModeUINT>(header->alpha_mode));
        out.double_sided = (header->flags & kCpuFlagDoubleSided) != 0;
        if (pool_bytes > 0)
        {
            const char* const pool = reinterpret_cast<const char*>(base + layout.pool_offset);
            out.string_pool.assign(pool, header->name_offset);
            out.name.assign(pool + header->name_offset, header->name_length);
        }
        if (texture_count > 0)
        {
            if ((layout.textures_offset % alignof(MaterialTextureRef)) != 0)
            {
                set_error_text("Material 规范块解包：纹理节未按对象自然对齐");
                return AssetError::InvalidData;
            }
            const MaterialTextureRef* const objects = reinterpret_cast<const MaterialTextureRef*>(
                base + layout.textures_offset);
            out.textures.resize(static_cast<std::size_t>(texture_count));
            for (std::size_t i = 0; i < texture_count; ++i)
            {
                out.textures[i] = objects[i];
            }
        }

        const Result<void> validated = validate_material_data(out, {});
        if (!validated)
        {
            return validated.error();
        }
        return out;
    }

    MaterialView build_material_view(const void* data, std::size_t size) noexcept
    {
        MaterialView view{};
        if (data == nullptr || size < sizeof(MaterialCpuHeader))
        {
            return view;
        }
        if ((reinterpret_cast<std::uintptr_t>(data) % alignof(MaterialCpuHeader)) != 0)
        {
            return view;
        }
        const MaterialCpuHeader* const header = reinterpret_cast<const MaterialCpuHeader*>(data);
        if (header->magic != kMaterialCpuMagic || header->version != kMaterialCpuVersion)
        {
            return view;
        }
        if (header->reserved[0] != 0u || header->reserved[1] != 0u)
        {
            return view;
        }
        if (static_cast<std::uint64_t>(header->total_bytes) != static_cast<std::uint64_t>(size))
        {
            return view;
        }
        if ((header->flags & ~kCpuFlagDoubleSided) != 0u)
        {
            return view;
        }
        if (header->alpha_mode >= to_material_alpha_mode_uint(MaterialAlphaMode::Count))
        {
            return view;
        }
        if (static_cast<std::uint64_t>(header->name_offset) + static_cast<std::uint64_t>(header->name_length)
            > static_cast<std::uint64_t>(header->pool_bytes))
        {
            return view;
        }

        const std::uint64_t texture_count = header->texture_count;
        const std::uint64_t pool_bytes = header->pool_bytes;
        const MaterialLayout layout = compute_cpu_layout(texture_count, pool_bytes);
        if (layout.textures_offset != header->textures_offset || layout.pool_offset != header->pool_offset
            || layout.total_bytes != header->total_bytes)
        {
            return view;
        }

        const std::byte* const base = static_cast<const std::byte*>(data);
        if (header->texture_count > 0
            && ((layout.textures_offset % alignof(MaterialTextureRef)) != 0
                || reinterpret_cast<std::uintptr_t>(base + layout.textures_offset) % alignof(MaterialTextureRef) != 0))
        {
            return view;
        }

        view.base_color = header->base_color;
        view.emissive = header->emissive;
        view.ambient = header->ambient;
        view.specular = header->specular;
        view.metallic = header->metallic;
        view.roughness = header->roughness;
        view.shininess = header->shininess;
        view.opacity = header->opacity;
        view.illum = header->illum;
        view.alpha_mode = to_material_alpha_mode(static_cast<MaterialAlphaModeUINT>(header->alpha_mode));
        view.double_sided = (header->flags & kCpuFlagDoubleSided) != 0;
        if (pool_bytes > 0)
        {
            view.string_pool = std::string_view(reinterpret_cast<const char*>(base + layout.pool_offset),
                                                static_cast<std::size_t>(pool_bytes));
        }
        if (header->name_length > 0)
        {
            view.name = view.string_pool.substr(header->name_offset, header->name_length);
        }
        if (texture_count > 0)
        {
            view.textures = std::span<const MaterialTextureRef>(
                reinterpret_cast<const MaterialTextureRef*>(base + layout.textures_offset),
                static_cast<std::size_t>(texture_count));
        }
        return view;
    }
} // namespace ID::Asset::Detail

namespace ID::Asset
{
    MaterialView make_material_view(const void* data, std::size_t size) noexcept
    {
        return Detail::build_material_view(data, size);
    }
} // namespace ID::Asset
