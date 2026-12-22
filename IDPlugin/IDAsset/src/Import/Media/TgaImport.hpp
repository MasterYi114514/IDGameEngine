#pragma once

#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/Texture.hpp"
#include "Types/Media/TextureCanonical.hpp"

/**
 *  IDAsset 内部：TGA 源格式的解析与导出（不进公开 include 路径）。
 *
 *  - 读取：未压缩真彩（类型 2，24/32 位）、未压缩灰度（类型 3，8 位）、RLE 真彩（类型 10，24/32 位）与
 *    RLE 灰度（类型 11，8 位）；带颜色表的类型（1/9）与 15/16 位深显式返回 `UnsupportedOperation`；
 *    描述符位 4（原点在右）与位 5（原点在上）都按语义翻转解码，保留位非 0 视为非法；
 *  - TGA 没有稳定文件签名，不提供前缀探测（只能按扩展名或显式格式键选路）；
 *  - 写出：只支持 `Rgba8`，写未压缩 32 位类型 2、原点在左上（描述符 0x28）、BGRA 行序，与读取路径互相往返；
 *    `Rgba16f` 返回 `UnsupportedOperation`。
 */

namespace ID::Asset::Detail
{
    /**
     *  @brief 解析 TGA 文件为 Texture 中间数据（RGBA8）
     *  @param input 完整文件字节
     *  @param color_space 目标色彩空间（由调用方的 variant 选项决定）
     *  @param out 成功时写入解码后的像素
     *  @return 成功 None；结构/内容非法 InvalidData；不支持的编码 UnsupportedOperation；超配额 OutOfBudget
     */
    AssetError import_tga(ByteView input, TextureColorSpace color_space, TextureData& out) noexcept;

    /**
     *  @brief 把 Texture 视图导出为未压缩 32 位 TGA 字节
     *  @param view 已校验的 Texture 视图
     *  @param writer 输出写出器
     *  @return 成功 None；`Rgba16f` 返回 UnsupportedOperation；写出失败返回所写错误
     */
    AssetError export_tga(const TextureView& view, AssetWriter& writer) noexcept;
} // namespace ID::Asset::Detail
