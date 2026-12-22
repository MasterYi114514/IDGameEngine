#pragma once

#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/AudioClip.hpp"
#include "Types/Media/AudioClipCanonical.hpp"

/**
 *  IDAsset 内部：WAV（RIFF）源格式的解析与导出（不进公开 include 路径）。
 *
 *  - 读取按 RIFF 块遍历，不假定 44 字节固定头：`fmt ` 与 `data` 块各出现一次，未知块（LIST / fact / cue /
 *    smpl 等）按块长与偶数字节对齐跳过；`fmt ` 支持 PCM 整数（8/16/24/32 位）与 IEEE float（32/64 位），
 *    以及 `WAVE_FORMAT_EXTENSIBLE`（子格式为 PCM 或 float）；其它编码返回 `UnsupportedOperation`；
 *  - 整数 PCM 的归一化规则固定：8 位无符号 `(v - 128) / 128`，16/24/32 位有符号 `v / 2^(bits-1)`；
 *    float 源必须有限；解码结果为交错 f32；
 *  - 本导入器不解析 `smpl` 循环块（循环点保持未设置），也不做重采样或声道变换；
 *  - 写出：把规范交错 f32 写成 IEEE float 32 位 WAV（format tag 3），不写循环点信息。
 */

namespace ID::Asset::Detail
{
    /**
     *  @brief 有界前缀探测：`RIFF` + 偏移 8..11 的 `WAVE`
     */
    ProbeResult probe_wav(ByteView prefix) noexcept;

    /**
     *  @brief 解析 WAV 文件为 AudioClip 中间数据
     *  @param input 完整文件字节
     *  @param out 成功时写入交错 f32 采样
     *  @return 成功 None；结构/对齐/样本非法 InvalidData；不支持的编码 UnsupportedOperation；
     *          超出采样配额 OutOfBudget
     */
    AssetError import_wav(ByteView input, AudioClipData& out) noexcept;

    /**
     *  @brief 把 AudioClip 视图导出为 IEEE float 32 位 WAV 字节
     *  @param view 已校验的 AudioClip 视图
     *  @param writer 输出写出器
     *  @return 成功 None；视图不自洽 InvalidData；写出失败返回所写错误
     */
    AssetError export_wav(const AudioClipView& view, AssetWriter& writer) noexcept;
} // namespace ID::Asset::Detail
