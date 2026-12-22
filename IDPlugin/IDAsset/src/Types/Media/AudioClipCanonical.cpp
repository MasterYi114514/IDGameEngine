#include "Types/Media/AudioClipCanonical.hpp"

#include <bit>
#include <cmath>
#include <cstring>

#include "Types/Media/MediaCommon.hpp"

/**
 *  IDAsset 内部：AudioClip 规范载荷的编码与严格校验。
 *
 *  不变量：
 *  1. 头字段逐字节小端写出，保留字段与未用循环点写 0；解码要求全部字段与重算值精确相等；
 *  2. `frame_count * channel_count` 与 `samples * 4` 用 u64 计算并与配额比较，超限返回 `OutOfBudget`，
 *     不进入任何分配；
 *  3. 全部样本必须有限（拒绝 NaN / Inf）；未置循环位时 `loop_start_frame` 与 `loop_end_frame` 必须为 0，
 *     置位时要求 `loop_start_frame < loop_end_frame <= frame_count`。
 */

namespace ID::Asset::Detail
{
    static_assert(std::endian::native == std::endian::little,
                  "AudioClip 规范载荷按小端 Schema v1 布局直接映射为 f32 视图，当前实现要求小端目标");

    namespace
    {
        constexpr std::size_t   kMagicOffset            = 0;
        constexpr std::size_t   kSchemaOffset           = 4;
        constexpr std::size_t   kHeaderBytesOffset      = 6;
        constexpr std::size_t   kFlagsOffset            = 8;
        constexpr std::size_t   kSampleRateOffset       = 12;
        constexpr std::size_t   kChannelCountOffset     = 16;
        constexpr std::size_t   kFrameCountOffset       = 20;
        constexpr std::size_t   kLoopStartOffset        = 24;
        constexpr std::size_t   kLoopEndOffset          = 28;
        constexpr std::size_t   kDataOffset             = 32;
        constexpr std::size_t   kDataBytesOffset        = 40;
        constexpr std::size_t   kSampleFormatOffset     = 48;
        constexpr std::size_t   kReservedOffset         = 52;
        constexpr std::size_t   kReservedBytes          = 12;
        constexpr std::uint32_t kMagicLe                = 0x43445541u;      // "AUDC"

        bool is_zero_block(const std::byte* data, std::size_t size) noexcept
        {
            for (std::size_t index = 0; index < size; ++index)
            {
                if (data[index] != std::byte{ 0 })
                {
                    return false;
                }
            }
            return true;
        }

        bool are_samples_finite(const float* samples, std::size_t count) noexcept
        {
            for (std::size_t index = 0; index < count; ++index)
            {
                if (!std::isfinite(samples[index]))
                {
                    return false;
                }
            }
            return true;
        }

        AssetError check_header_fields(std::uint32_t sample_rate, std::uint32_t channel_count,
            std::uint32_t frame_count, bool looped, std::uint32_t loop_start, std::uint32_t loop_end) noexcept
        {
            if (sample_rate == 0 || sample_rate > kMediaMaxAudioSampleRate)
            {
                return AssetError::InvalidData;
            }
            if (channel_count == 0 || channel_count > kMediaMaxAudioChannels)
            {
                return AssetError::InvalidData;
            }
            if (looped)
            {
                if (loop_start >= loop_end || loop_end > frame_count)
                {
                    return AssetError::InvalidData;
                }
            }
            else if (loop_start != 0 || loop_end != 0)
            {
                return AssetError::InvalidData;
            }
            const std::uint64_t samples = static_cast<std::uint64_t>(frame_count)
                * static_cast<std::uint64_t>(channel_count);
            if (samples > kMediaMaxAudioSamples)
            {
                return AssetError::OutOfBudget;
            }
            return AssetError::None;
        }
    } // namespace

    AssetError encode_audio_clip_payload(const AudioClipData& data, std::vector<std::byte>& out) noexcept
    {
        const AssetError field_error = check_header_fields(data.sample_rate, data.channel_count, data.frame_count,
            data.looped, data.loop_start_frame, data.loop_end_frame);
        if (field_error != AssetError::None)
        {
            return field_error;
        }
        const std::size_t sample_count = static_cast<std::size_t>(data.frame_count)
            * static_cast<std::size_t>(data.channel_count);
        if (sample_count != data.samples.size())
        {
            return AssetError::InvalidData;
        }
        if (!are_samples_finite(data.samples.data(), sample_count))
        {
            return AssetError::InvalidData;
        }
        const std::uint64_t data_bytes = static_cast<std::uint64_t>(sample_count) * 4u;
        if (data_bytes > static_cast<std::uint64_t>(static_cast<std::size_t>(-1) - kAudioClipPayloadHeaderBytes))
        {
            return AssetError::OutOfBudget;
        }

        const std::size_t total_bytes = kAudioClipPayloadHeaderBytes + static_cast<std::size_t>(data_bytes);
        out.assign(total_bytes, std::byte{ 0 });

        write_u32_le(out.data() + kMagicOffset, kMagicLe);
        write_u16_le(out.data() + kSchemaOffset, static_cast<std::uint16_t>(kAudioClipPayloadSchemaVersion));
        write_u16_le(out.data() + kHeaderBytesOffset, static_cast<std::uint16_t>(kAudioClipPayloadHeaderBytes));
        write_u32_le(out.data() + kFlagsOffset, data.looped ? kAudioClipPayloadFlagLoop : 0u);
        write_u32_le(out.data() + kSampleRateOffset, data.sample_rate);
        write_u32_le(out.data() + kChannelCountOffset, data.channel_count);
        write_u32_le(out.data() + kFrameCountOffset, data.frame_count);
        write_u32_le(out.data() + kLoopStartOffset, data.looped ? data.loop_start_frame : 0u);
        write_u32_le(out.data() + kLoopEndOffset, data.looped ? data.loop_end_frame : 0u);
        write_u64_le(out.data() + kDataOffset, static_cast<std::uint64_t>(kAudioClipPayloadHeaderBytes));
        write_u64_le(out.data() + kDataBytesOffset, data_bytes);
        write_u32_le(out.data() + kSampleFormatOffset,
            to_audio_sample_format_uint(AudioSampleFormat::PcmF32Interleaved));
        for (std::size_t index = 0; index < sample_count; ++index)
        {
            write_f32_le(out.data() + kAudioClipPayloadHeaderBytes + index * 4u, data.samples[index]);
        }
        return AssetError::None;
    }

    AssetError validate_audio_clip_payload(ByteView payload) noexcept
    {
        if (payload.data == nullptr || payload.size < kAudioClipPayloadHeaderBytes)
        {
            return AssetError::InvalidData;
        }
        const std::byte* bytes = payload.data;
        if (read_u32_le(bytes + kMagicOffset) != kMagicLe
            || read_u16_le(bytes + kSchemaOffset) != static_cast<std::uint16_t>(kAudioClipPayloadSchemaVersion)
            || read_u16_le(bytes + kHeaderBytesOffset) != static_cast<std::uint16_t>(kAudioClipPayloadHeaderBytes))
        {
            return AssetError::InvalidData;
        }
        if (!is_zero_block(bytes + kReservedOffset, kReservedBytes))
        {
            return AssetError::InvalidData;
        }
        const std::uint32_t flags = read_u32_le(bytes + kFlagsOffset);
        if ((flags & ~kAudioClipPayloadFlagLoop) != 0)
        {
            return AssetError::InvalidData;
        }
        const std::uint32_t sample_format = read_u32_le(bytes + kSampleFormatOffset);
        if (sample_format != to_audio_sample_format_uint(AudioSampleFormat::PcmF32Interleaved))
        {
            return AssetError::InvalidData;
        }

        const std::uint32_t sample_rate = read_u32_le(bytes + kSampleRateOffset);
        const std::uint32_t channel_count = read_u32_le(bytes + kChannelCountOffset);
        const std::uint32_t frame_count = read_u32_le(bytes + kFrameCountOffset);
        const std::uint32_t loop_start = read_u32_le(bytes + kLoopStartOffset);
        const std::uint32_t loop_end = read_u32_le(bytes + kLoopEndOffset);
        const bool looped = (flags & kAudioClipPayloadFlagLoop) != 0;
        const AssetError field_error = check_header_fields(sample_rate, channel_count, frame_count, looped,
            loop_start, loop_end);
        if (field_error != AssetError::None)
        {
            return field_error;
        }

        const std::uint64_t samples = static_cast<std::uint64_t>(frame_count)
            * static_cast<std::uint64_t>(channel_count);
        const std::uint64_t data_bytes = samples * 4u;
        if (read_u64_le(bytes + kDataOffset) != static_cast<std::uint64_t>(kAudioClipPayloadHeaderBytes)
            || read_u64_le(bytes + kDataBytesOffset) != data_bytes
            || static_cast<std::uint64_t>(payload.size)
                != static_cast<std::uint64_t>(kAudioClipPayloadHeaderBytes) + data_bytes)
        {
            return AssetError::InvalidData;
        }
        for (std::size_t index = 0; index < static_cast<std::size_t>(samples); ++index)
        {
            if (!std::isfinite(read_f32_le(bytes + kAudioClipPayloadHeaderBytes + index * 4u)))
            {
                return AssetError::InvalidData;
            }
        }
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
