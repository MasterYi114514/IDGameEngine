#include "Import/Media/TgaImport.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Types/Media/MediaCommon.hpp"

/**
 *  IDAsset 内部：TGA 源格式解析与导出。
 *
 *  不变量：
 *  1. 头 18 字节、图像 ID 区、像素区与 RLE 包都先与输入长度做受检比较；RLE 解码按包推进，
 *     解码像素数超过 `width * height` 立即失败，不预分配超出配额的内存；
 *  2. 位深与图像类型的合法组合是白名单：颜色表类型、15/16 位深与未知类型显式失败；
 *  3. 导出写未压缩 32 位真彩（原点左上），与读取路径互相往返。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::size_t   kHeaderBytes            = 18;
        constexpr std::uint8_t  kTypeTrueColor          = 2;
        constexpr std::uint8_t  kTypeGrayscale          = 3;
        constexpr std::uint8_t  kTypeRleTrueColor       = 10;
        constexpr std::uint8_t  kTypeRleGrayscale       = 11;
        constexpr std::uint8_t  kFlagOriginRight        = 1u << 4;
        constexpr std::uint8_t  kFlagOriginTop          = 1u << 5;

        // 把一个源像素写成 RGBA 四个字节
        void convert_pixel(const std::byte* source, std::uint8_t depth, bool is_grayscale, std::byte* out) noexcept
        {
            if (is_grayscale)
            {
                out[0] = source[0];
                out[1] = source[0];
                out[2] = source[0];
                out[3] = std::byte{ 0xFF };
                return;
            }
            out[0] = source[2];
            out[1] = source[1];
            out[2] = source[0];
            out[3] = depth == 32 ? source[3] : std::byte{ 0xFF };
        }

        void store_pixel(std::byte* texels, std::uint32_t width, std::uint32_t height, std::uint32_t x,
            std::uint32_t y, bool flip_x, bool flip_y, const std::byte* rgba) noexcept
        {
            const std::uint32_t dest_x = flip_x ? (width - 1u - x) : x;
            const std::uint32_t dest_y = flip_y ? (height - 1u - y) : y;
            std::byte* texel = texels + (static_cast<std::size_t>(dest_y) * width + dest_x) * 4u;
            texel[0] = rgba[0];
            texel[1] = rgba[1];
            texel[2] = rgba[2];
            texel[3] = rgba[3];
        }
    } // namespace

    AssetError import_tga(ByteView input, TextureColorSpace color_space, TextureData& out) noexcept
    {
        out = TextureData{};
        if (input.data == nullptr || input.size < kHeaderBytes)
        {
            return AssetError::InvalidData;
        }
        const std::byte* bytes = input.data;
        const std::uint8_t id_length = static_cast<std::uint8_t>(bytes[0]);
        const std::uint8_t color_map_type = static_cast<std::uint8_t>(bytes[1]);
        const std::uint8_t image_type = static_cast<std::uint8_t>(bytes[2]);
        if (color_map_type != 0)
        {
            return AssetError::UnsupportedOperation;        // 颜色表 TGA 不在实现范围
        }
        const std::uint32_t width = read_u16_le(bytes + 12);
        const std::uint32_t height = read_u16_le(bytes + 14);
        const std::uint8_t depth = static_cast<std::uint8_t>(bytes[16]);
        const std::uint8_t descriptor = static_cast<std::uint8_t>(bytes[17]);
        if ((descriptor & 0xC0u) != 0)
        {
            return AssetError::InvalidData;                 // 保留位必须为 0
        }

        bool is_rle = false;
        bool is_grayscale = false;
        switch (image_type)
        {
        case kTypeTrueColor:
            is_grayscale = false;
            break;
        case kTypeGrayscale:
            is_grayscale = true;
            break;
        case kTypeRleTrueColor:
            is_grayscale = false;
            is_rle = true;
            break;
        case kTypeRleGrayscale:
            is_grayscale = true;
            is_rle = true;
            break;
        case 0:
            return AssetError::InvalidData;
        default:
            return AssetError::UnsupportedOperation;        // 颜色表类型、压缩或无图像类型
        }
        if (is_grayscale)
        {
            if (depth != 8)
            {
                return depth == 16 ? AssetError::UnsupportedOperation : AssetError::InvalidData;
            }
        }
        else if (depth != 24 && depth != 32)
        {
            return (depth == 15 || depth == 16) ? AssetError::UnsupportedOperation : AssetError::InvalidData;
        }
        if (width == 0 || height == 0 || width > kMediaMaxTextureDimension || height > kMediaMaxTextureDimension)
        {
            return AssetError::InvalidData;
        }
        const std::uint64_t pixels = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
        if (pixels > kMediaMaxTexturePixels)
        {
            return AssetError::OutOfBudget;
        }
        const std::size_t pixel_bytes = depth / 8u;
        const std::size_t data_offset = kHeaderBytes + static_cast<std::size_t>(id_length);
        if (data_offset > input.size)
        {
            return AssetError::InvalidData;
        }
        const bool flip_x = (descriptor & kFlagOriginRight) != 0;
        const bool flip_y = (descriptor & kFlagOriginTop) == 0;    // 未置位 = 原点在左下（自底向上）

        out.width = width;
        out.height = height;
        out.pixel_format = TexturePixelFormat::Rgba8;
        out.color_space = color_space;
        out.texels.assign(static_cast<std::size_t>(pixels) * 4u, std::byte{ 0 });

        if (!is_rle)
        {
            const std::uint64_t needed = pixels * static_cast<std::uint64_t>(pixel_bytes);
            if (needed > static_cast<std::uint64_t>(input.size - data_offset))
            {
                return AssetError::InvalidData;
            }
            for (std::uint32_t y = 0; y < height; ++y)
            {
                for (std::uint32_t x = 0; x < width; ++x)
                {
                    const std::size_t index = static_cast<std::size_t>(y) * width + x;
                    const std::byte* source = bytes + data_offset + index * pixel_bytes;
                    std::byte rgba[4] = {};
                    convert_pixel(source, depth, is_grayscale, rgba);
                    store_pixel(out.texels.data(), width, height, x, y, flip_x, flip_y, rgba);
                }
            }
            return AssetError::None;
        }

        std::size_t cursor = data_offset;
        std::uint64_t decoded = 0;
        while (decoded < pixels)
        {
            if (cursor >= input.size)
            {
                return AssetError::InvalidData;             // RLE 流提前结束
            }
            const std::uint8_t packet = static_cast<std::uint8_t>(bytes[cursor]);
            ++cursor;
            const std::uint64_t count = static_cast<std::uint64_t>(packet & 0x7Fu) + 1u;
            if (decoded + count > pixels)
            {
                return AssetError::InvalidData;             // 解压像素数超过声明尺寸
            }
            if ((packet & 0x80u) != 0)
            {
                if (pixel_bytes > input.size - cursor)
                {
                    return AssetError::InvalidData;
                }
                std::byte rgba[4] = {};
                convert_pixel(bytes + cursor, depth, is_grayscale, rgba);
                cursor += pixel_bytes;
                for (std::uint64_t repeat = 0; repeat < count; ++repeat)
                {
                    const std::uint32_t index = static_cast<std::uint32_t>(decoded + repeat);
                    const std::uint32_t x = index % width;
                    const std::uint32_t y = index / width;
                    store_pixel(out.texels.data(), width, height, x, y, flip_x, flip_y, rgba);
                }
            }
            else
            {
                if (count * pixel_bytes > static_cast<std::uint64_t>(input.size - cursor))
                {
                    return AssetError::InvalidData;
                }
                for (std::uint64_t item = 0; item < count; ++item)
                {
                    const std::uint32_t index = static_cast<std::uint32_t>(decoded + item);
                    const std::uint32_t x = index % width;
                    const std::uint32_t y = index / width;
                    std::byte rgba[4] = {};
                    convert_pixel(bytes + cursor + static_cast<std::size_t>(item) * pixel_bytes, depth, is_grayscale, rgba);
                    store_pixel(out.texels.data(), width, height, x, y, flip_x, flip_y, rgba);
                }
                cursor += static_cast<std::size_t>(count * pixel_bytes);
            }
            decoded += count;
        }
        return AssetError::None;
    }

    AssetError export_tga(const TextureView& view, AssetWriter& writer) noexcept
    {
        if (view.pixel_format != TexturePixelFormat::Rgba8 || view.width == 0 || view.height == 0)
        {
            return AssetError::UnsupportedOperation;
        }
        const std::size_t pixels = static_cast<std::size_t>(view.width) * static_cast<std::size_t>(view.height);
        if (view.texels.size() != pixels * 4u)
        {
            return AssetError::InvalidData;
        }

        std::byte header[kHeaderBytes] = {};
        header[2] = static_cast<std::byte>(kTypeTrueColor);
        write_u16_le(header + 12, static_cast<std::uint16_t>(view.width));
        write_u16_le(header + 14, static_cast<std::uint16_t>(view.height));
        header[16] = static_cast<std::byte>(32);
        header[17] = static_cast<std::byte>(kFlagOriginTop | 8u);     // 8 个 alpha 位 + 原点左上

        AssetError error = writer.write(header, sizeof(header));
        if (error != AssetError::None)
        {
            return error;
        }
        std::vector<std::byte> line(static_cast<std::size_t>(view.width) * 4u, std::byte{ 0 });
        for (std::uint32_t y = 0; y < view.height; ++y)
        {
            const std::byte* source = view.texels.data() + static_cast<std::size_t>(y) * line.size();
            for (std::uint32_t x = 0; x < view.width; ++x)
            {
                line[x * 4u + 0u] = source[x * 4u + 2u];
                line[x * 4u + 1u] = source[x * 4u + 1u];
                line[x * 4u + 2u] = source[x * 4u + 0u];
                line[x * 4u + 3u] = source[x * 4u + 3u];
            }
            error = writer.write(line.data(), line.size());
            if (error != AssetError::None)
            {
                return error;
            }
        }
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
