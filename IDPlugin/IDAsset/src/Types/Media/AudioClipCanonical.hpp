#pragma once

#include <cstdint>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/AudioClip.hpp"

/**
 *  IDAsset 内部：AudioClip canonical 数据块（Schema v1）的编码与严格校验（不进公开 include 路径）。
 *
 *  字节布局见 `Types/AudioClip.hpp`：64 字节小端头 + 连续交错 f32 采样区；`data_offset = 64`、
 *  `data_bytes = frame_count * channel_count * 4`、总长严格等于 `64 + data_bytes`，无节间填充。
 *
 *  - `encode_audio_clip_payload` 先校验中间数据与配额再写出唯一字节序列；
 *  - `validate_audio_clip_payload` 独立重算全部字段、循环区间与样本有限性，用于 IDAS 读路径与
 *    codec 的 `validate` 回调。
 */

namespace ID::Asset::Detail
{
    /**
     *  AudioClip 的 canonical 中间数据（拥有内存；导入器产出、编码器消费）。
     */
    struct AudioClipData
    {
        std::uint32_t           sample_rate         = 0;
        std::uint32_t           channel_count       = 0;
        std::uint32_t           frame_count         = 0;
        std::uint32_t           loop_start_frame    = 0;        // 仅 looped 为 true 时有效
        std::uint32_t           loop_end_frame      = 0;
        bool                    looped              = false;
        std::vector<float>      samples{};          // 交错 PCM f32，长度 == frame_count * channel_count
    };

    /**
     *  @brief 校验中间数据并编码为 AudioClip 规范载荷
     *  @param data 中间数据
     *  @param out 成功时写入规范载荷（覆盖原有内容）
     *  @return 成功 None；字段/循环区间/样本有限性非法 InvalidData；超出采样配额 OutOfBudget
     */
    AssetError encode_audio_clip_payload(const AudioClipData& data, std::vector<std::byte>& out) noexcept;

    /**
     *  @brief 严格校验一段 AudioClip 规范载荷
     *  @param payload 完整规范载荷字节
     *  @return 结构/长度/枚举/循环区间/保留字节/样本有限性非法 InvalidData；超出配额 OutOfBudget
     */
    AssetError validate_audio_clip_payload(ByteView payload) noexcept;
} // namespace ID::Asset::Detail
