#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/Texture.hpp"

/**
 *  IDAsset 内部：Texture canonical 数据块（Schema v1）的编码与严格校验（不进公开 include 路径）。
 *
 *  字节布局见 `Types/Texture.hpp` 的契约说明：64 字节小端头 + 连续像素区，`data_offset = 64`，
 *  总长严格等于 `64 + data_bytes`，保留字节全为 0；`Rgba16f` 的每个半精度值必须有限。
 *
 *  - `encode_texture_payload` 先校验中间数据（尺寸、配额、像素字节数）再产出确定性的唯一字节序列；
 *  - `validate_texture_payload` 独立重算全部偏移与长度并校验像素格式语义，用于 IDAS 读路径与 codec
 *    的 `validate` 回调；不依赖调用方对载荷由谁生成的信任。
 */

namespace ID::Asset::Detail
{
    /**
     *  Texture 的 canonical 中间数据（拥有内存；导入器产出、编码器消费）。
     */
    struct TextureData
    {
        std::uint32_t           width       = 0;
        std::uint32_t           height      = 0;
        TexturePixelFormat      pixel_format = TexturePixelFormat::Rgba8;
        TextureColorSpace       color_space = TextureColorSpace::Srgb;
        std::vector<std::byte>  texels{};           // width * height * 每像素字节，行主序、左上起
    };

    /**
     *  @brief 校验中间数据并编码为 Texture 规范载荷
     *  @param data 中间数据；尺寸、像素格式与像素字节数必须自洽
     *  @param out 成功时写入规范载荷（覆盖原有内容）
     *  @return 成功 None；字段非法或像素字节数不符 InvalidData；超出尺寸/像素配额 OutOfBudget
     */
    AssetError encode_texture_payload(const TextureData& data, std::vector<std::byte>& out) noexcept;

    /**
     *  @brief 严格校验一段 Texture 规范载荷
     *  @param payload 完整规范载荷字节
     *  @return 结构/长度/枚举/保留字节/半精度有限性非法 InvalidData；超出配额 OutOfBudget
     */
    AssetError validate_texture_payload(ByteView payload) noexcept;
} // namespace ID::Asset::Detail
