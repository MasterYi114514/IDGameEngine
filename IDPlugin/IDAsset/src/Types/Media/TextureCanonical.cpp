#include "Types/Media/TextureCanonical.hpp"

#include <cstring>

#include "Types/Media/MediaCommon.hpp"

/**
 *  IDAsset 内部：Texture 规范载荷的编码与严格校验。
 *
 *  不变量：
 *  1. 头的每个字段按小端逐字节写出，保留字节写 0；解码要求保留字节、`data_offset`、`data_bytes`、
 *     文件总长与重算值逐项精确相等，因此同一图像只有唯一字节编码；
 *  2. 所有乘加先检查上限再计算：`width * height` 与 `pixels * 每像素字节` 用 u64 计算后与配额比较，
 *     超限返回 `OutOfBudget`，不进入任何分配；
 *  3. `Rgba16f` 的每个半精度分量必须有限（指数位不全 1），用于拒绝损坏或非法的浮点像素。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        // 头内字段偏移（与 Types/Texture.hpp 的契约一致）
        constexpr std::size_t kMagicOffset        = 0;
        constexpr std::size_t kSchemaOffset       = 4;
        constexpr std::size_t kHeaderBytesOffset  = 6;
        constexpr std::size_t kFlagsOffset        = 8;
        constexpr std::size_t kWidthOffset        = 12;
        constexpr std::size_t kHeightOffset       = 16;
        constexpr std::size_t kPixelFormatOffset  = 20;
        constexpr std::size_t kColorSpaceOffset   = 24;
        constexpr std::size_t kDataOffset         = 28;
        constexpr std::size_t kDataBytesOffset    = 32;
        constexpr std::size_t kReservedOffset     = 36;
        constexpr std::size_t kReservedBytes      = 28;
        constexpr std::uint32_t kMagicLe          = 0x41584554u;       // "TEXA"

        bool is_zero_block(const std::byte* data, std::size_t size) noexcept
        {
            for (std::size_t index = 0; index < size; ++index)
            {
                if (data[index] != std::byte{ 0 })
                {
                    return false;
                }
            }
            return true;
        }

        bool are_half_values_finite(const std::byte* data, std::size_t half_count) noexcept
        {
            for (std::size_t index = 0; index < half_count; ++index)
            {
                if (!is_finite_half_bits(read_u16_le(data + index * 2)))
                {
                    return false;
                }
            }
            return true;
        }
    } // namespace

    AssetError encode_texture_payload(const TextureData& data, std::vector<std::byte>& out) noexcept
    {
        if (data.width == 0 || data.height == 0
            || data.width > kMediaMaxTextureDimension || data.height > kMediaMaxTextureDimension)
        {
            return AssetError::InvalidData;
        }
        if (data.pixel_format != TexturePixelFormat::Rgba8 && data.pixel_format != TexturePixelFormat::Rgba16f)
        {
            return AssetError::InvalidData;
        }
        if (to_texture_color_space_uint(data.color_space) >= to_texture_color_space_uint(TextureColorSpace::Count))
        {
            return AssetError::InvalidData;
        }

        const std::uint64_t pixels = static_cast<std::uint64_t>(data.width) * static_cast<std::uint64_t>(data.height);
        if (pixels > kMediaMaxTexturePixels)
        {
            return AssetError::OutOfBudget;
        }
        const std::size_t pixel_bytes = texture_pixel_bytes(data.pixel_format);
        const std::uint64_t data_bytes = pixels * static_cast<std::uint64_t>(pixel_bytes);
        if (data_bytes != static_cast<std::uint64_t>(data.texels.size()))
        {
            return AssetError::InvalidData;
        }
        if (data_bytes > static_cast<std::uint64_t>(static_cast<std::size_t>(-1) - kTexturePayloadHeaderBytes))
        {
            return AssetError::OutOfBudget;
        }
        if (data.pixel_format == TexturePixelFormat::Rgba16f && !are_half_values_finite(data.texels.data(), pixels * 4u))
        {
            return AssetError::InvalidData;
        }

        const std::size_t total_bytes = kTexturePayloadHeaderBytes + static_cast<std::size_t>(data_bytes);
        out.assign(total_bytes, std::byte{ 0 });

        write_u32_le(out.data() + kMagicOffset, kMagicLe);
        write_u16_le(out.data() + kSchemaOffset, static_cast<std::uint16_t>(kTexturePayloadSchemaVersion));
        write_u16_le(out.data() + kHeaderBytesOffset, static_cast<std::uint16_t>(kTexturePayloadHeaderBytes));
        write_u32_le(out.data() + kFlagsOffset, 0);
        write_u32_le(out.data() + kWidthOffset, data.width);
        write_u32_le(out.data() + kHeightOffset, data.height);
        write_u32_le(out.data() + kPixelFormatOffset, to_texture_pixel_format_uint(data.pixel_format));
        write_u32_le(out.data() + kColorSpaceOffset, to_texture_color_space_uint(data.color_space));
        write_u32_le(out.data() + kDataOffset, static_cast<std::uint32_t>(kTexturePayloadHeaderBytes));
        write_u32_le(out.data() + kDataBytesOffset, static_cast<std::uint32_t>(data_bytes));
        if (data_bytes > 0)
        {
            std::memcpy(out.data() + kTexturePayloadHeaderBytes, data.texels.data(), static_cast<std::size_t>(data_bytes));
        }
        return AssetError::None;
    }

    AssetError validate_texture_payload(ByteView payload) noexcept
    {
        if (payload.data == nullptr || payload.size < kTexturePayloadHeaderBytes)
        {
            return AssetError::InvalidData;
        }
        const std::byte* bytes = payload.data;
        if (read_u32_le(bytes + kMagicOffset) != kMagicLe
            || read_u16_le(bytes + kSchemaOffset) != static_cast<std::uint16_t>(kTexturePayloadSchemaVersion)
            || read_u16_le(bytes + kHeaderBytesOffset) != static_cast<std::uint16_t>(kTexturePayloadHeaderBytes)
            || read_u32_le(bytes + kFlagsOffset) != 0)
        {
            return AssetError::InvalidData;
        }
        if (!is_zero_block(bytes + kReservedOffset, kReservedBytes))
        {
            return AssetError::InvalidData;
        }

        const std::uint32_t width = read_u32_le(bytes + kWidthOffset);
        const std::uint32_t height = read_u32_le(bytes + kHeightOffset);
        const std::uint32_t pixel_format = read_u32_le(bytes + kPixelFormatOffset);
        const std::uint32_t color_space = read_u32_le(bytes + kColorSpaceOffset);
        if (width == 0 || height == 0
            || width > kMediaMaxTextureDimension || height > kMediaMaxTextureDimension)
        {
            return AssetError::InvalidData;
        }
        if (pixel_format >= to_texture_pixel_format_uint(TexturePixelFormat::Count)
            || color_space >= to_texture_color_space_uint(TextureColorSpace::Count))
        {
            return AssetError::InvalidData;
        }

        const std::uint64_t pixels = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
        if (pixels > kMediaMaxTexturePixels)
        {
            return AssetError::OutOfBudget;
        }
        const TexturePixelFormat format = to_texture_pixel_format(pixel_format);
        const std::uint64_t data_bytes = pixels * static_cast<std::uint64_t>(texture_pixel_bytes(format));
        if (read_u32_le(bytes + kDataOffset) != static_cast<std::uint32_t>(kTexturePayloadHeaderBytes)
            || read_u32_le(bytes + kDataBytesOffset) != static_cast<std::uint32_t>(data_bytes)
            || static_cast<std::uint64_t>(payload.size)
                != static_cast<std::uint64_t>(kTexturePayloadHeaderBytes) + data_bytes)
        {
            return AssetError::InvalidData;
        }
        if (format == TexturePixelFormat::Rgba16f
            && !are_half_values_finite(bytes + kTexturePayloadHeaderBytes, static_cast<std::size_t>(pixels) * 4u))
        {
            return AssetError::InvalidData;
        }
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
