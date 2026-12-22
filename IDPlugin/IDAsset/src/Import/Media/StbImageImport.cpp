#include "Import/Media/StbImageImport.hpp"

#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "Types/Media/MediaCommon.hpp"

// stb_image 单头实现只在本私有翻译单元编译；关闭文件 I/O（只从内存解码），维度上限与媒体配额一致。
// 来源与版本见 vendor/stb_image/VENDOR.md；路径相对本文件指向插件自带 vendor，不依赖系统或全局 include 根。
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 16384
#define STB_IMAGE_IMPLEMENTATION
#include "../../../vendor/stb_image/stb_image.h"

/**
 *  IDAsset 内部：PNG / JPEG / HDR 解析（经 vendor/stb_image 解码到 canonical 中间数据）。
 *
 *  不变量：
 *  1. 先自行解析源尺寸并与配额比较（含像素数乘加溢出检查），通过后才调用解码库，库内分配尺寸已被限制；
 *  2. 解码结果尺寸必须与预解析的尺寸一致，像素数必须与配额一致，否则拒绝并释放库缓冲；
 *  3. 解码缓冲由库分配、由 `stbi_image_free` 在同一 TU 内释放；canonical 中间数据拷贝到本模块自己的
 *     `std::vector<std::byte>`，不把压缩源字节或库缓冲直接当像素视图；
 *  4. 返回错误路径不泄漏库缓冲。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        std::uint32_t read_be32(const std::byte* data) noexcept
        {
            return (static_cast<std::uint32_t>(static_cast<unsigned>(data[0])) << 24)
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[1])) << 16)
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[2])) << 8)
                | static_cast<std::uint32_t>(static_cast<unsigned>(data[3]));
        }

        AssetError check_dimensions(std::uint64_t width, std::uint64_t height) noexcept
        {
            if (width == 0 || height == 0
                || width > kMediaMaxTextureDimension || height > kMediaMaxTextureDimension)
            {
                return AssetError::InvalidData;
            }
            if (width * height > kMediaMaxTexturePixels)
            {
                return AssetError::OutOfBudget;
            }
            return AssetError::None;
        }

        bool parse_png_dimensions(ByteView input, std::uint32_t& width, std::uint32_t& height) noexcept
        {
            static constexpr unsigned char kMagic[8] = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
            if (input.data == nullptr || input.size < 24)
            {
                return false;
            }
            for (std::size_t index = 0; index < sizeof(kMagic); ++index)
            {
                if (static_cast<unsigned char>(input.data[index]) != kMagic[index])
                {
                    return false;
                }
            }
            const unsigned length = read_be32(input.data + 8);
            if (length != 13u || input.data[12] != std::byte{ 'I' } || input.data[13] != std::byte{ 'H' }
                || input.data[14] != std::byte{ 'D' } || input.data[15] != std::byte{ 'R' })
            {
                return false;
            }
            width = read_be32(input.data + 16);
            height = read_be32(input.data + 20);
            return true;
        }

        bool is_jpeg_sof_marker(unsigned marker) noexcept
        {
            switch (marker)
            {
            case 0xC0: case 0xC1: case 0xC2: case 0xC3:
            case 0xC5: case 0xC6: case 0xC7:
            case 0xC9: case 0xCA: case 0xCB:
            case 0xCD: case 0xCE: case 0xCF:
                return true;
            default:
                return false;
            }
        }

        bool parse_jpeg_dimensions(ByteView input, std::uint32_t& width, std::uint32_t& height) noexcept
        {
            if (input.data == nullptr || input.size < 4)
            {
                return false;
            }
            if (input.data[0] != std::byte{ 0xFF } || input.data[1] != std::byte{ 0xD8 })
            {
                return false;
            }
            std::size_t index = 2;
            while (index + 4 <= input.size)
            {
                if (input.data[index] != std::byte{ 0xFF })
                {
                    return false;
                }
                while (index < input.size && input.data[index] == std::byte{ 0xFF })
                {
                    ++index;
                }
                if (index >= input.size)
                {
                    return false;
                }
                const unsigned marker = static_cast<unsigned char>(input.data[index]);
                ++index;
                if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8))
                {
                    continue;                               // 无长度字段的独立标记
                }
                if (marker == 0xD9 || marker == 0xDA)
                {
                    return false;                           // 在 SOF 之前遇到图像结束或扫描开始
                }
                if (index + 2 > input.size)
                {
                    return false;
                }
                const unsigned length = (static_cast<unsigned>(static_cast<unsigned char>(input.data[index])) << 8)
                    | static_cast<unsigned>(static_cast<unsigned char>(input.data[index + 1]));
                if (length < 2 || length > input.size - index)
                {
                    return false;
                }
                if (is_jpeg_sof_marker(marker))
                {
                    if (length < 7)
                    {
                        return false;
                    }
                    height = (static_cast<std::uint32_t>(static_cast<unsigned char>(input.data[index + 3])) << 8)
                        | static_cast<std::uint32_t>(static_cast<unsigned char>(input.data[index + 4]));
                    width = (static_cast<std::uint32_t>(static_cast<unsigned char>(input.data[index + 5])) << 8)
                        | static_cast<std::uint32_t>(static_cast<unsigned char>(input.data[index + 6]));
                    return width != 0 && height != 0;
                }
                index += length;
            }
            return false;
        }

        bool is_hdr_magic(ByteView input) noexcept
        {
            constexpr std::string_view kRadiance = "#?RADIANCE";
            constexpr std::string_view kRgbe = "#?RGBE";
            if (input.data == nullptr || input.size < 2
                || input.data[0] != std::byte{ '#' } || input.data[1] != std::byte{ '?' })
            {
                return false;
            }
            const bool radiance = input.size >= kRadiance.size()
                && std::memcmp(input.data, kRadiance.data(), kRadiance.size()) == 0;
            const bool rgbe = input.size >= kRgbe.size()
                && std::memcmp(input.data, kRgbe.data(), kRgbe.size()) == 0;
            return radiance || rgbe;
        }

        // 解析 "-Y 512 +X 1024" 一类解析度行；返回是否成功
        bool parse_hdr_dimensions(ByteView input, std::uint32_t& width, std::uint32_t& height) noexcept
        {
            std::size_t cursor = 0;
            std::size_t line_start = 0;
            bool first_line = true;
            bool found_resolution = false;
            while (cursor < input.size && cursor < 4096u)
            {
                if (input.data[cursor] == std::byte{ '\n' })
                {
                    const std::size_t line_end = cursor;
                    if (first_line)
                    {
                        if (line_end - line_start < 6
                            || input.data[line_start] != std::byte{ '#' } || input.data[line_start + 1] != std::byte{ '?' })
                        {
                            return false;
                        }
                        first_line = false;
                    }
                    else if (line_end == line_start)
                    {
                        found_resolution = true;            // 空行结束头部，下一行是解析度行
                        line_start = cursor + 1;
                        break;
                    }
                    line_start = cursor + 1;
                }
                ++cursor;
            }
            if (!found_resolution || line_start >= input.size)
            {
                return false;
            }
            std::size_t end = line_start;
            while (end < input.size && (end - line_start) < 128u && input.data[end] != std::byte{ '\n' }
                && input.data[end] != std::byte{ '\r' })
            {
                ++end;
            }
            const std::string_view line(reinterpret_cast<const char*>(input.data + line_start), end - line_start);
            auto parse_token = [&width, &height](std::string_view text, std::size_t& position) noexcept
            {
                while (position < text.size() && text[position] == ' ')
                {
                    ++position;
                }
                if (position + 1 >= text.size())
                {
                    return false;
                }
                if (text[position] != '-' && text[position] != '+')
                {
                    return false;
                }
                const char axis = text[position + 1];
                if (axis != 'X' && axis != 'x' && axis != 'Y' && axis != 'y')
                {
                    return false;
                }
                position += 2;
                while (position < text.size() && text[position] == ' ')
                {
                    ++position;
                }
                std::uint64_t number = 0;
                std::size_t digits = 0;
                while (position < text.size() && text[position] >= '0' && text[position] <= '9')
                {
                    if (digits >= 10)
                    {
                        return false;
                    }
                    number = number * 10u + static_cast<std::uint64_t>(text[position] - '0');
                    ++position;
                    ++digits;
                }
                if (digits == 0 || number > 0xFFFF'FFFFull)
                {
                    return false;
                }
                if (axis == 'X' || axis == 'x')
                {
                    width = static_cast<std::uint32_t>(number);
                    return true;
                }
                height = static_cast<std::uint32_t>(number);
                return true;
            };
            std::size_t position = 0;
            width = 0;
            height = 0;
            if (!parse_token(line, position))
            {
                return false;
            }
            if (!parse_token(line, position))
            {
                return false;
            }
            return width != 0 && height != 0;
        }
    } // namespace

    ProbeResult probe_png(ByteView prefix) noexcept
    {
        static constexpr unsigned char kMagic[8] = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
        if (prefix.data == nullptr || prefix.size < sizeof(kMagic))
        {
            return ProbeResult::NoMatch;
        }
        for (std::size_t index = 0; index < sizeof(kMagic); ++index)
        {
            if (static_cast<unsigned char>(prefix.data[index]) != kMagic[index])
            {
                return ProbeResult::NoMatch;
            }
        }
        return ProbeResult::Match;
    }

    ProbeResult probe_jpeg(ByteView prefix) noexcept
    {
        if (prefix.data == nullptr || prefix.size < 3)
        {
            return ProbeResult::NoMatch;
        }
        return prefix.data[0] == std::byte{ 0xFF } && prefix.data[1] == std::byte{ 0xD8 }
            && prefix.data[2] == std::byte{ 0xFF } ? ProbeResult::Match : ProbeResult::NoMatch;
    }

    ProbeResult probe_hdr(ByteView prefix) noexcept
    {
        if (prefix.data == nullptr || prefix.size < 6)
        {
            return ProbeResult::NoMatch;
        }
        return is_hdr_magic(prefix) ? ProbeResult::Match : ProbeResult::NoMatch;
    }

    AssetError import_png(ByteView input, TextureColorSpace color_space, TextureData& out) noexcept
    {
        out = TextureData{};
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        if (!parse_png_dimensions(input, width, height))
        {
            return AssetError::InvalidData;
        }
        const AssetError dimension_error = check_dimensions(width, height);
        if (dimension_error != AssetError::None)
        {
            return dimension_error;
        }
        if (input.size > static_cast<std::size_t>(INT_MAX))
        {
            return AssetError::InvalidData;
        }
        int decoded_width = 0;
        int decoded_height = 0;
        int channels = 0;
        stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(input.data),
            static_cast<int>(input.size), &decoded_width, &decoded_height, &channels, 4);
        if (pixels == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (decoded_width != static_cast<int>(width) || decoded_height != static_cast<int>(height))
        {
            stbi_image_free(pixels);
            return AssetError::InvalidData;
        }
        const std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
        out.width = width;
        out.height = height;
        out.pixel_format = TexturePixelFormat::Rgba8;
        out.color_space = color_space;
        out.texels.resize(bytes);
        std::memcpy(out.texels.data(), pixels, bytes);
        stbi_image_free(pixels);
        return AssetError::None;
    }

    AssetError import_jpeg(ByteView input, TextureColorSpace color_space, TextureData& out) noexcept
    {
        out = TextureData{};
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        if (!parse_jpeg_dimensions(input, width, height))
        {
            return AssetError::InvalidData;
        }
        const AssetError dimension_error = check_dimensions(width, height);
        if (dimension_error != AssetError::None)
        {
            return dimension_error;
        }
        if (input.size > static_cast<std::size_t>(INT_MAX))
        {
            return AssetError::InvalidData;
        }
        int decoded_width = 0;
        int decoded_height = 0;
        int channels = 0;
        stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(input.data),
            static_cast<int>(input.size), &decoded_width, &decoded_height, &channels, 4);
        if (pixels == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (decoded_width != static_cast<int>(width) || decoded_height != static_cast<int>(height))
        {
            stbi_image_free(pixels);
            return AssetError::InvalidData;
        }
        const std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
        out.width = width;
        out.height = height;
        out.pixel_format = TexturePixelFormat::Rgba8;
        out.color_space = color_space;
        out.texels.resize(bytes);
        std::memcpy(out.texels.data(), pixels, bytes);
        stbi_image_free(pixels);
        return AssetError::None;
    }

    AssetError import_hdr(ByteView input, TextureData& out) noexcept
    {
        out = TextureData{};
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        if (!parse_hdr_dimensions(input, width, height))
        {
            return AssetError::InvalidData;
        }
        const AssetError dimension_error = check_dimensions(width, height);
        if (dimension_error != AssetError::None)
        {
            return dimension_error;
        }
        if (input.size > static_cast<std::size_t>(INT_MAX))
        {
            return AssetError::InvalidData;
        }
        int decoded_width = 0;
        int decoded_height = 0;
        int channels = 0;
        float* pixels = stbi_loadf_from_memory(reinterpret_cast<const stbi_uc*>(input.data),
            static_cast<int>(input.size), &decoded_width, &decoded_height, &channels, 4);
        if (pixels == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (decoded_width != static_cast<int>(width) || decoded_height != static_cast<int>(height))
        {
            stbi_image_free(pixels);
            return AssetError::InvalidData;
        }
        const std::size_t pixel_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        out.width = width;
        out.height = height;
        out.pixel_format = TexturePixelFormat::Rgba16f;
        out.color_space = TextureColorSpace::Linear;
        out.texels.resize(pixel_count * 8u);
        for (std::size_t index = 0; index < pixel_count * 4u; ++index)
        {
            write_u16_le(out.texels.data() + index * 2u, float_to_half_bits(pixels[index]));
        }
        stbi_image_free(pixels);
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
