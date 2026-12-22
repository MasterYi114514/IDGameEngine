#pragma once

#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/Texture.hpp"
#include "Types/Media/TextureCanonical.hpp"

/**
 *  IDAsset 内部：BMP 源格式的解析与导出（不进公开 include 路径）。
 *
 *  - 读取：`BM` 文件头 + `BITMAPCOREHEADER`(12) / `BITMAPINFOHEADER` 族(40/52/56/108/124)；
 *    支持 1/4/8 位索引色（BI_RGB + 调色板）、24 位、32 位 BI_RGB（第 4 字节忽略，alpha 置 255）与
 *    32 位 BI_BITFIELDS（仅接受 RGBA 掩码 0x00FF0000/0x0000FF00/0x000000FF/0xFF000000 或 alpha 掩码 0）；
 *    RLE/位域压缩的其它取值显式返回 `UnsupportedOperation`；负高度表示自顶向下；
 *  - 解码后统一为自上而下、行主序 RGBA8（BMP 的 BGR 顺序已转换）；尺寸、像素数与行距先按配额检查；
 *  - 写出：只支持 `Rgba8`，写 32 位 BI_BITFIELDS（`BITMAPV3INFOHEADER` 含 RGBA 掩码）自底向上，
 *    与本模块的读取互相往返；`Rgba16f` 返回 `UnsupportedOperation`（BMP 不表示半精度 HDR）。
 */

namespace ID::Asset::Detail
{
    /**
     *  @brief 有界前缀探测：`BM` 文件标识（仅检查前 2 字节）
     */
    ProbeResult probe_bmp(ByteView prefix) noexcept;

    /**
     *  @brief 解析 BMP 文件为 Texture 中间数据（RGBA8）
     *  @param input 完整文件字节
     *  @param color_space 目标色彩空间（由调用方的 variant 选项决定）
     *  @param out 成功时写入解码后的像素
     *  @return 成功 None；结构/内容非法 InvalidData；不支持的编码 UnsupportedOperation；
     *          超出尺寸/像素配额 OutOfBudget
     */
    AssetError import_bmp(ByteView input, TextureColorSpace color_space, TextureData& out) noexcept;

    /**
     *  @brief 把 Texture 视图导出为 32 位 BI_BITFIELDS BMP 字节
     *  @param view 已校验的 Texture 视图
     *  @param writer 输出写出器
     *  @return 成功 None；`Rgba16f` 返回 UnsupportedOperation；写出失败返回所写错误
     */
    AssetError export_bmp(const TextureView& view, AssetWriter& writer) noexcept;
} // namespace ID::Asset::Detail
