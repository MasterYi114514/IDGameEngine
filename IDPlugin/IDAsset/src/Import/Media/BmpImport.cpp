#include "Import/Media/BmpImport.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Types/Media/MediaCommon.hpp"

/**
 *  IDAsset 内部：BMP 源格式解析与导出。
 *
 *  不变量：
 *  1. 所有偏移与长度先与输入长度、像素数据区做受检比较，再取字节；`width * bit_count`、行距与
 *     `stride * rows` 都用 u64 计算，超配额返回 `OutOfBudget`；
 *  2. 调色板索引越界、行距与声明尺寸不符、压缩方式不支持、掩码非本模块认可的组合都显式失败，
 *     不静默猜测；
 *  3. 导出写 `BITMAPV3INFOHEADER`(56 字节) + RGBA 掩码的 32 位 BI_BITFIELDS，自底向上，
 *     与读取路径互相往返（alpha 保留）。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::size_t   kFileHeaderBytes        = 14;
        constexpr std::size_t   kRowAlignBytes          = 4;
        constexpr std::uint32_t kCompressionRgb         = 0;
        constexpr std::uint32_t kCompressionBitfields   = 3;
        constexpr std::uint32_t kMaskRed                = 0x00FF0000u;
        constexpr std::uint32_t kMaskGreen              = 0x0000FF00u;
        constexpr std::uint32_t kMaskBlue               = 0x000000FFu;
        constexpr std::uint32_t kMaskAlpha              = 0xFF000000u;

        bool in_range(std::size_t offset, std::size_t length, std::size_t total) noexcept
        {
            return offset <= total && length <= total - offset;
        }

        bool is_supported_dib_size(std::uint32_t size) noexcept
        {
            return size == 12 || size == 40 || size == 52 || size == 56 || size == 108 || size == 124;
        }

        struct Palette
        {
            const std::byte*    data        = nullptr;
            std::size_t         entry_bytes = 0;
            std::uint32_t       count       = 0;
        };

        bool decode_indexed_row(const std::byte* source, std::byte* destination, std::uint32_t width,
            std::uint16_t bit_count, const Palette& palette) noexcept
        {
            for (std::uint32_t x = 0; x < width; ++x)
            {
                std::uint32_t index = 0;
                if (bit_count == 8)
                {
                    index = static_cast<unsigned>(source[x]);
                }
                else if (bit_count == 4)
                {
                    const unsigned packed = static_cast<unsigned>(source[x >> 1]);
                    index = (x & 1u) != 0 ? (packed & 0x0Fu) : (packed >> 4);
                }
                else
                {
                    const unsigned packed = static_cast<unsigned>(source[x >> 3]);
                    index = (packed >> (7u - (x & 7u))) & 1u;
                }
                if (index >= palette.count)
                {
                    return false;               // 调色板索引越界：调用方拒绝整个文件
                }
                const std::byte* entry = palette.data + static_cast<std::size_t>(index) * palette.entry_bytes;
                destination[x * 4u + 0] = entry[2];     // R
                destination[x * 4u + 1] = entry[1];     // G
                destination[x * 4u + 2] = entry[0];     // B
                destination[x * 4u + 3] = std::byte{ 0xFF };
            }
            return true;
        }
    } // namespace

    ProbeResult probe_bmp(ByteView prefix) noexcept
    {
        if (prefix.data == nullptr || prefix.size < 2)
        {
            return ProbeResult::NoMatch;
        }
        return prefix.data[0] == std::byte{ 'B' } && prefix.data[1] == std::byte{ 'M' }
            ? ProbeResult::Match : ProbeResult::NoMatch;
    }

    AssetError import_bmp(ByteView input, TextureColorSpace color_space, TextureData& out) noexcept
    {
        out = TextureData{};
        if (input.data == nullptr || input.size < kFileHeaderBytes + 12)
        {
            return AssetError::InvalidData;
        }
        const std::byte* bytes = input.data;
        if (bytes[0] != std::byte{ 'B' } || bytes[1] != std::byte{ 'M' })
        {
            return AssetError::InvalidData;
        }
        const std::uint32_t file_size = read_u32_le(bytes + 2);
        const std::uint32_t pixel_offset = read_u32_le(bytes + 10);
        const std::uint32_t dib_size = read_u32_le(bytes + 14);
        if (!is_supported_dib_size(dib_size) || !in_range(kFileHeaderBytes, dib_size, input.size))
        {
            return AssetError::InvalidData;
        }
        if (file_size > input.size || file_size < pixel_offset || pixel_offset > input.size)
        {
            return AssetError::InvalidData;
        }

        std::int64_t width = 0;
        std::int64_t height = 0;
        std::uint16_t planes = 0;
        std::uint16_t bit_count = 0;
        std::uint32_t compression = kCompressionRgb;
        std::size_t palette_offset = kFileHeaderBytes + dib_size;
        std::uint32_t mask_red = kMaskRed;
        std::uint32_t mask_green = kMaskGreen;
        std::uint32_t mask_blue = kMaskBlue;
        std::uint32_t mask_alpha = 0;
        bool has_alpha_mask = false;
        std::size_t pixel_offset_floor = palette_offset;

        if (dib_size == 12)
        {
            width = read_u16_le(bytes + 18);
            height = read_u16_le(bytes + 20);
            planes = read_u16_le(bytes + 22);
            bit_count = read_u16_le(bytes + 24);
        }
        else
        {
            width = static_cast<std::int32_t>(read_u32_le(bytes + 18));
            height = static_cast<std::int32_t>(read_u32_le(bytes + 22));
            planes = read_u16_le(bytes + 26);
            bit_count = read_u16_le(bytes + 28);
            compression = read_u32_le(bytes + 30);
        }
        if (planes != 1 || width <= 0 || height == 0 || width > static_cast<std::int64_t>(kMediaMaxTextureDimension))
        {
            return AssetError::InvalidData;
        }
        const bool is_top_down = height < 0;
        const std::int64_t rows64 = is_top_down ? -height : height;
        if (rows64 <= 0 || rows64 > static_cast<std::int64_t>(kMediaMaxTextureDimension))
        {
            return AssetError::InvalidData;
        }

        const bool is_indexed = bit_count == 1 || bit_count == 4 || bit_count == 8;
        const bool is_true_color = bit_count == 24 || bit_count == 32;
        if (!is_indexed && !is_true_color)
        {
            return AssetError::UnsupportedOperation;
        }
        if (is_indexed && compression != kCompressionRgb)
        {
            return AssetError::UnsupportedOperation;        // RLE 压缩不在实现范围
        }
        if (bit_count == 24 && compression != kCompressionRgb)
        {
            return AssetError::UnsupportedOperation;
        }
        if (bit_count == 32 && compression != kCompressionRgb && compression != kCompressionBitfields)
        {
            return AssetError::UnsupportedOperation;
        }
        if (compression == kCompressionBitfields)
        {
            if (bit_count != 32)
            {
                return AssetError::UnsupportedOperation;
            }
            if (dib_size == 40)
            {
                if (!in_range(kFileHeaderBytes + dib_size, 12, input.size))
                {
                    return AssetError::InvalidData;
                }
                mask_red = read_u32_le(bytes + kFileHeaderBytes + dib_size + 0);
                mask_green = read_u32_le(bytes + kFileHeaderBytes + dib_size + 4);
                mask_blue = read_u32_le(bytes + kFileHeaderBytes + dib_size + 8);
                mask_alpha = 0;
                palette_offset = kFileHeaderBytes + dib_size + 12;
                pixel_offset_floor = palette_offset;
            }
            else
            {
                mask_red = read_u32_le(bytes + 14 + 40);
                mask_green = read_u32_le(bytes + 14 + 44);
                mask_blue = read_u32_le(bytes + 14 + 48);
                if (dib_size >= 56)
                {
                    mask_alpha = read_u32_le(bytes + 14 + 52);
                    has_alpha_mask = true;
                }
            }
            if (mask_red != kMaskRed || mask_green != kMaskGreen || mask_blue != kMaskBlue
                || (mask_alpha != 0 && mask_alpha != kMaskAlpha))
            {
                return AssetError::UnsupportedOperation;    // 只认可标准 RGBA 掩码组合
            }
        }

        Palette palette{};
        if (is_indexed)
        {
            const std::uint32_t palette_count = 1u << bit_count;
            const std::size_t entry_bytes = dib_size == 12 ? 3u : 4u;
            const std::size_t palette_bytes = static_cast<std::size_t>(palette_count) * entry_bytes;
            if (!in_range(palette_offset, palette_bytes, input.size) || palette_offset + palette_bytes > pixel_offset)
            {
                return AssetError::InvalidData;
            }
            palette.data = bytes + palette_offset;
            palette.entry_bytes = entry_bytes;
            palette.count = palette_count;
            pixel_offset_floor = palette_offset + palette_bytes;
        }
        if (pixel_offset < pixel_offset_floor || pixel_offset > file_size)
        {
            return AssetError::InvalidData;
        }

        const std::uint64_t pixels = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(rows64);
        if (pixels > kMediaMaxTexturePixels)
        {
            return AssetError::OutOfBudget;
        }
        const std::uint64_t bits_per_row = static_cast<std::uint64_t>(width) * bit_count;
        const std::uint64_t row_bits_aligned = ((bits_per_row + 31u) / 32u) * 32u;
        const std::uint64_t stride = row_bits_aligned / 8u;
        const std::uint64_t data_bytes = stride * static_cast<std::uint64_t>(rows64);
        if (data_bytes > file_size - pixel_offset || data_bytes == 0)
        {
            return AssetError::InvalidData;
        }

        out.width = static_cast<std::uint32_t>(width);
        out.height = static_cast<std::uint32_t>(rows64);
        out.pixel_format = TexturePixelFormat::Rgba8;
        out.color_space = color_space;
        out.texels.assign(static_cast<std::size_t>(pixels) * 4u, std::byte{ 0 });

        const std::uint32_t rows = static_cast<std::uint32_t>(rows64);
        for (std::uint32_t row = 0; row < rows; ++row)
        {
            const std::uint32_t source_row = is_top_down ? row : (rows - 1u - row);
            const std::byte* source = bytes + pixel_offset + static_cast<std::size_t>(source_row) * static_cast<std::size_t>(stride);
            std::byte* destination = out.texels.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(width) * 4u;
            if (is_indexed)
            {
                if (!decode_indexed_row(source, destination, out.width, bit_count, palette))
                {
                    return AssetError::InvalidData;
                }
                continue;
            }
            for (std::uint32_t x = 0; x < out.width; ++x)
            {
                std::byte* texel = destination + static_cast<std::size_t>(x) * 4u;
                if (bit_count == 24)
                {
                    texel[0] = source[x * 3u + 2u];
                    texel[1] = source[x * 3u + 1u];
                    texel[2] = source[x * 3u + 0u];
                    texel[3] = std::byte{ 0xFF };
                }
                else if (compression == kCompressionBitfields)
                {
                    const std::uint32_t value = read_u32_le(source + static_cast<std::size_t>(x) * 4u);
                    texel[0] = static_cast<std::byte>((value & mask_red) >> 16);
                    texel[1] = static_cast<std::byte>((value & mask_green) >> 8);
                    texel[2] = static_cast<std::byte>(value & mask_blue);
                    texel[3] = static_cast<std::byte>(has_alpha_mask && mask_alpha != 0
                        ? ((value & mask_alpha) >> 24) : 0xFFu);
                }
                else
                {
                    texel[0] = source[x * 4u + 2u];
                    texel[1] = source[x * 4u + 1u];
                    texel[2] = source[x * 4u + 0u];
                    texel[3] = std::byte{ 0xFF };
                }
            }
        }
        return AssetError::None;
    }

    AssetError export_bmp(const TextureView& view, AssetWriter& writer) noexcept
    {
        if (view.pixel_format != TexturePixelFormat::Rgba8 || view.width == 0 || view.height == 0)
        {
            return AssetError::UnsupportedOperation;
        }
        const std::size_t pixel_count = static_cast<std::size_t>(view.width) * static_cast<std::size_t>(view.height);
        if (view.texels.size() != pixel_count * 4u)
        {
            return AssetError::InvalidData;
        }
        const std::size_t dib_bytes = 56;
        const std::size_t pixel_offset = kFileHeaderBytes + dib_bytes;
        const std::size_t data_bytes = pixel_count * 4u;
        const std::size_t file_bytes = pixel_offset + data_bytes;

        std::byte header[kFileHeaderBytes + 56] = {};
        header[0] = std::byte{ 'B' };
        header[1] = std::byte{ 'M' };
        write_u32_le(header + 2, static_cast<std::uint32_t>(file_bytes));
        write_u32_le(header + 10, static_cast<std::uint32_t>(pixel_offset));
        write_u32_le(header + 14, static_cast<std::uint32_t>(dib_bytes));
        write_u32_le(header + 18, view.width);
        write_u32_le(header + 22, view.height);             // 正高度 = 自底向上，与读取路径约定一致
        write_u16_le(header + 26, 1);
        write_u16_le(header + 28, 32);
        write_u32_le(header + 30, kCompressionBitfields);
        write_u32_le(header + 34, static_cast<std::uint32_t>(data_bytes));
        write_u32_le(header + 38, 2835);                    // 72 DPI 水平
        write_u32_le(header + 42, 2835);                    // 72 DPI 垂直
        write_u32_le(header + 54, kMaskRed);
        write_u32_le(header + 58, kMaskGreen);
        write_u32_le(header + 62, kMaskBlue);
        write_u32_le(header + 66, kMaskAlpha);

        AssetError error = writer.write(header, sizeof(header));
        if (error != AssetError::None)
        {
            return error;
        }
        // 自底向上写出：先写最后一行，逐行按 BGRA 顺序重排后一次写出
        const std::size_t row_bytes = static_cast<std::size_t>(view.width) * 4u;
        std::vector<std::byte> line(row_bytes, std::byte{ 0 });
        for (std::uint32_t row = 0; row < view.height; ++row)
        {
            const std::uint32_t source_row = view.height - 1u - row;
            const std::byte* source = view.texels.data()
                + static_cast<std::size_t>(source_row) * row_bytes;
            for (std::uint32_t x = 0; x < view.width; ++x)
            {
                line[x * 4u + 0u] = source[x * 4u + 2u];
                line[x * 4u + 1u] = source[x * 4u + 1u];
                line[x * 4u + 2u] = source[x * 4u + 0u];
                line[x * 4u + 3u] = source[x * 4u + 3u];
            }
            error = writer.write(line.data(), row_bytes);
            if (error != AssetError::None)
            {
                return error;
            }
        }
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
