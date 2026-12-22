#pragma once

#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/Texture.hpp"
#include "Types/Media/TextureCanonical.hpp"

/**
 *  IDAsset 内部：PNG / JPEG / Radiance HDR 的解析（不进公开 include 路径）。
 *
 *  - 三者都由 `vendor/stb_image` 的固定版本单头实现解码，该库只在 `StbImageImport.cpp` 一个私有 TU
 *    里以 `STB_IMAGE_IMPLEMENTATION` 编译，宏 `STBI_NO_STDIO` 关闭文件 I/O（只从内存解码），
 *    `STBI_MAX_DIMENSIONS` 限制为 16384 与媒体配额一致；
 *  - 在调用库之前先由本模块自己解析尺寸（PNG 的 IHDR、JPEG 的 SOF 段、HDR 的 `-Y/-X` 解析度行），
 *    与配额比较通过后才让库分配解码缓冲，超限直接返回 `OutOfBudget`，不把尺寸限制寄托在库内；
 *  - PNG / JPEG 解码为 RGBA8（色彩空间由调用方 variant 选项决定）；HDR 解码为 RGBA16F（线性色，
 *    半精度有限性在写规范载荷前逐个检查）；不提供任何编码器（PNG/JPEG/HDR 只读）。
 */

namespace ID::Asset::Detail
{
    ProbeResult probe_png(ByteView prefix) noexcept;
    ProbeResult probe_jpeg(ByteView prefix) noexcept;
    ProbeResult probe_hdr(ByteView prefix) noexcept;

    /**
     *  @brief 解析 PNG 为 RGBA8 Texture 中间数据
     *  @return 成功 None；非法/截断 InvalidData；非 PNG UnsupportedOperation（探测已排除时不会发生）；
     *          超配额 OutOfBudget；解码库报告数据损坏 InvalidData
     */
    AssetError import_png(ByteView input, TextureColorSpace color_space, TextureData& out) noexcept;

    /**
     *  @brief 解析 JPEG 为 RGBA8 Texture 中间数据
     */
    AssetError import_jpeg(ByteView input, TextureColorSpace color_space, TextureData& out) noexcept;

    /**
     *  @brief 解析 Radiance HDR 为 RGBA16F 线性 Texture 中间数据
     */
    AssetError import_hdr(ByteView input, TextureData& out) noexcept;
} // namespace ID::Asset::Detail
