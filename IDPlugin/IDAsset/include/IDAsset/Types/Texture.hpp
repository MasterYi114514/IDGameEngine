#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "Core/Core.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Core/AssetType.hpp"

/**
 *  Texture：图像纹理资源的默认 CPU 数据契约（专项设计 4.2 的 TypeCode 8）。
 *
 *  - 类型键 `id.texture`、内置类型编号 8；默认布局 `default`（布局索引 0、视图版本 1、载荷对齐 8）；
 *  - 规范载荷（Schema v1）为 64 字节小端头 + 连续像素区，头字段顺序固定：
 *      magic "TEXA" | schema_version u16=1 | header_bytes u16=64 | flags u32=0 | width u32 | height u32 |
 *      pixel_format u32 | color_space u32 | data_offset u32=64 | data_bytes u32 | 28 字节零保留
 *    像素区行主序、第 0 行在最前、列从左到右（UV 原点左上，专项设计 4.1）；总长严格等于
 *    `64 + data_bytes`，`data_bytes = width * height * 每像素字节数`，没有任何节间填充；
 *  - 像素格式：`Rgba8` 为普通图（每像素 4 字节，R,G,B,A 顺序）；`Rgba16f` 为 HDR（每像素 8 字节，
 *    4 个 IEEE 754 binary16 半精度浮点，按 R,G,B,A 顺序小端存放，全部必须有限）；
 *  - 色彩空间：`Srgb`（8 位普通图默认）或 `Linear`（HDR 恒为 Linear；8 位源可用 variant `linear`
 *    标记为数据图）。色彩空间写进规范载荷，不靠调用方记忆，也不在同一来源上重复翻转；
 *  - 只支持单层 2D、单 mip 图像：Cube / Array / 3D 与压缩纹理块属于后续阶段，本契约不为它们保留
 *    假字段，遇到这类源文件由导入器显式拒绝（`UnsupportedOperation`）；
 *  - `TextureView::texels` 是 `AssetTraits<Texture>::make_view` 在规范载荷上切出的借用视图：指向
 *    `AssetLease<Texture>` 持有的不可变修订，超出租约寿命即失效。规范载荷以 `std::byte` 缓冲持有、
 *    基址按 8 字节对齐；视图只做偏移与边界核对，不复制、不改写，也绝不把压缩源文件字节当作像素；
 *  - 源格式支持清单与读写方向（可直接解析 / 可导出源格式）由注册钩子与 `MediaBuiltins.hpp` 的能力表
 *    给出；当前分辨率与像素数上限见该能力表所属的媒体配额。
 */

namespace ID::Asset
{
    using TextureFormatUINT = std::uint32_t;

    /**
     *  像素格式；`Count` 是哨兵与表长，不是合法取值。
     */
    enum class TexturePixelFormat : TextureFormatUINT
    {
        Rgba8   = 0,
        Rgba16f = 1,

        Count   = 2,
    };

    static_assert(sizeof(TexturePixelFormat) == sizeof(TextureFormatUINT),
                  "TexturePixelFormat 的底层类型必须与转换函数返回类型同宽");

    ID_FORCEINLINE constexpr TextureFormatUINT to_texture_pixel_format_uint(TexturePixelFormat format) noexcept
    {
        return static_cast<TextureFormatUINT>(format);
    }

    ID_FORCEINLINE constexpr TexturePixelFormat to_texture_pixel_format(TextureFormatUINT value) noexcept
    {
        return static_cast<TexturePixelFormat>(value);
    }

    /**
     *  色彩空间；`Count` 是哨兵与表长，不是合法取值。
     */
    enum class TextureColorSpace : TextureFormatUINT
    {
        Srgb    = 0,
        Linear  = 1,

        Count   = 2,
    };

    static_assert(sizeof(TextureColorSpace) == sizeof(TextureFormatUINT),
                  "TextureColorSpace 的底层类型必须与转换函数返回类型同宽");

    ID_FORCEINLINE constexpr TextureFormatUINT to_texture_color_space_uint(TextureColorSpace color_space) noexcept
    {
        return static_cast<TextureFormatUINT>(color_space);
    }

    ID_FORCEINLINE constexpr TextureColorSpace to_texture_color_space(TextureFormatUINT value) noexcept
    {
        return static_cast<TextureColorSpace>(value);
    }

    inline constexpr std::string_view   kTypeKeyTexture                 = "id.texture";
    inline constexpr AssetTypeUINT      kTextureTypeCode                = 8;
    inline constexpr std::uint32_t      kTexturePayloadSchemaVersion    = 1;
    inline constexpr std::size_t        kTexturePayloadHeaderBytes      = 64;

    // 源格式键：传给 `SelectOptions::format_key` / `SaveOptions::format_key` 显式选路
    inline constexpr std::string_view   kTextureFormatKeyBmpV1          = "bmp.v1";
    inline constexpr std::string_view   kTextureFormatKeyTgaV1          = "tga.v1";
    inline constexpr std::string_view   kTextureFormatKeyPngV1          = "png.v1";
    inline constexpr std::string_view   kTextureFormatKeyJpgV1          = "jpg.v1";
    inline constexpr std::string_view   kTextureFormatKeyJpegV1         = "jpeg.v1";
    inline constexpr std::string_view   kTextureFormatKeyHdrV1          = "hdr.v1";

    /**
     *  Texture 的只读 CPU 视图：像素数据借用自底层不可变修订，本视图不拥有内存。
     *  @note 借用自 `AssetLease<Texture>::view()`，不得超过租约寿命；默认视图为空（width 与 height 为 0）
     *  @note 不变量：texels.size() == width * height * texture_pixel_bytes(pixel_format)
     */
    struct TextureView
    {
        std::uint32_t               width       = 0;
        std::uint32_t               height      = 0;
        TexturePixelFormat          pixel_format = TexturePixelFormat::Rgba8;
        TextureColorSpace           color_space = TextureColorSpace::Srgb;
        std::span<const std::byte>  texels{};       // 行主序、左上起；长度见不变量
    };

    static_assert(std::is_trivially_copyable_v<TextureView>, "TextureView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<TextureView>, "TextureView 必须标准布局");

    /**
     *  @brief 取单个像素的字节数
     *  @param format 像素格式
     *  @return `Rgba8` 返回 4，`Rgba16f` 返回 8；非法取值返回 0
     */
    ID_FORCEINLINE constexpr std::size_t texture_pixel_bytes(TexturePixelFormat format) noexcept
    {
        switch (format)
        {
        case TexturePixelFormat::Rgba8:     return 4;
        case TexturePixelFormat::Rgba16f:   return 8;
        default:                            return 0;
        }
    }

    /**
     *  @brief 取一行的字节数（`width * texture_pixel_bytes(pixel_format)`）
     */
    ID_FORCEINLINE constexpr std::size_t texture_row_bytes(const TextureView& view) noexcept
    {
        return static_cast<std::size_t>(view.width) * texture_pixel_bytes(view.pixel_format);
    }

    /**
     *  @brief 取像素总数（`width * height`）
     */
    ID_FORCEINLINE constexpr std::size_t texture_pixel_count(const TextureView& view) noexcept
    {
        return static_cast<std::size_t>(view.width) * static_cast<std::size_t>(view.height);
    }

    /**
     *  Texture 类型标签；只用于模板参数与 traits 接线，不承载数据。
     */
    struct Texture
    {
    };

    namespace Detail
    {
        ID_FORCEINLINE constexpr std::uint16_t texture_read_u16(const std::byte* data) noexcept
        {
            return static_cast<std::uint16_t>(static_cast<unsigned>(data[0])
                | (static_cast<unsigned>(data[1]) << 8));
        }

        ID_FORCEINLINE constexpr std::uint32_t texture_read_u32(const std::byte* data) noexcept
        {
            return static_cast<std::uint32_t>(static_cast<unsigned>(data[0]))
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[1])) << 8)
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[2])) << 16)
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[3])) << 24);
        }
    } // namespace Detail

    template <>
    struct AssetTraits<Texture>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = static_cast<AssetType>(kTextureTypeCode);
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = TextureView;

        /**
         *  @brief 在已校验的规范载荷上切出只读视图
         *  @param data 规范载荷起址；必须按 8 字节对齐
         *  @param size 载荷字节数
         *  @return 头部、长度或枚举非法时返回空视图；不做像素内容语义校验
         */
        static constexpr View make_view(const void* data, std::size_t size) noexcept
        {
            if (data == nullptr || size < kTexturePayloadHeaderBytes)
            {
                return View{};
            }
            const std::byte* bytes = static_cast<const std::byte*>(data);
            // 'T' 'E' 'X' 'A' 按小端 u32 拼出的常量
            if (Detail::texture_read_u32(bytes + 0) != 0x41584554u)
            {
                return View{};
            }
            if (Detail::texture_read_u16(bytes + 4) != static_cast<std::uint16_t>(kTexturePayloadSchemaVersion)
                || Detail::texture_read_u16(bytes + 6) != static_cast<std::uint16_t>(kTexturePayloadHeaderBytes)
                || Detail::texture_read_u32(bytes + 8) != 0)
            {
                return View{};
            }
            const std::uint32_t width = Detail::texture_read_u32(bytes + 12);
            const std::uint32_t height = Detail::texture_read_u32(bytes + 16);
            const std::uint32_t format = Detail::texture_read_u32(bytes + 20);
            const std::uint32_t space = Detail::texture_read_u32(bytes + 24);
            const std::uint32_t data_offset = Detail::texture_read_u32(bytes + 28);
            const std::uint32_t data_bytes = Detail::texture_read_u32(bytes + 32);
            if (width == 0 || height == 0 || format >= to_texture_pixel_format_uint(TexturePixelFormat::Count)
                || space >= to_texture_color_space_uint(TextureColorSpace::Count)
                || data_offset != kTexturePayloadHeaderBytes || data_bytes != size - kTexturePayloadHeaderBytes)
            {
                return View{};
            }
            const TexturePixelFormat pixel_format = to_texture_pixel_format(format);
            const std::uint64_t expected = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height)
                * static_cast<std::uint64_t>(texture_pixel_bytes(pixel_format));
            if (expected != static_cast<std::uint64_t>(data_bytes))
            {
                return View{};
            }
            View view{};
            view.width = width;
            view.height = height;
            view.pixel_format = pixel_format;
            view.color_space = to_texture_color_space(space);
            view.texels = std::span<const std::byte>(bytes + kTexturePayloadHeaderBytes, data_bytes);
            return view;
        }
    };

    static_assert(IsAssetType<Texture>, "AssetTraits<Texture> 接线不完整");
    static_assert(to_asset_type_uint(AssetTraits<Texture>::kType) == kTextureTypeCode
                  && kTextureTypeCode >= kBuiltinTypeCodeFirst && kTextureTypeCode <= kBuiltinTypeCodeLast,
                  "Texture 的类型编号必须是内置编号 8");
} // namespace ID::Asset
