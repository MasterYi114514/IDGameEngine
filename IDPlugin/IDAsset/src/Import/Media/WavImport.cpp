#include "Import/Media/WavImport.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "Types/Media/MediaCommon.hpp"

/**
 *  IDAsset 内部：WAV（RIFF）解析与导出。
 *
 *  不变量：
 *  1. 每个块的 `offset + size` 与 RIFF 声明长度、输入长度逐项做受检比较；块长奇数时按规范跳过 1 字节填充；
 *  2. `fmt ` 校验块对齐与位深一致、声道数/采样率在配额内；`data` 长度必须是块对齐的整数倍，
 *     帧数与样本总数在分配前与配额比较；
 *  3. 解码结果统一为交错 f32；float 源与转换后的 f32 都必须有限，否则拒绝整段数据。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::size_t   kRiffHeaderBytes    = 12;
        constexpr std::uint32_t kChunkFmt           = 0x20746D66u;      // "fmt "
        constexpr std::uint32_t kChunkData          = 0x61746164u;      // "data"
        constexpr std::uint16_t kFormatPcm          = 1;
        constexpr std::uint16_t kFormatFloat        = 3;
        constexpr std::uint16_t kFormatExtensible   = 0xFFFE;

        std::uint32_t fourcc_at(const std::byte* data) noexcept
        {
            return read_u32_le(data);
        }

        // KSDATAFORMAT_SUBTYPE 基准 GUID 的 data2/data3/data4 部分
        bool is_standard_subformat_guid(const std::byte* guid) noexcept
        {
            static constexpr unsigned char kTail[14] = {
                0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00,
                0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };
            for (std::size_t index = 0; index < sizeof(kTail); ++index)
            {
                if (static_cast<unsigned char>(guid[2u + index]) != kTail[index])
                {
                    return false;
                }
            }
            return true;
        }

        struct WavFormat
        {
            std::uint16_t   format_tag      = 0;
            std::uint16_t   channels        = 0;
            std::uint32_t   sample_rate     = 0;
            std::uint16_t   block_align     = 0;
            std::uint16_t   bits_per_sample = 0;
        };

        AssetError parse_fmt_chunk(const std::byte* payload, std::size_t size, WavFormat& out) noexcept
        {
            if (size < 16)
            {
                return AssetError::InvalidData;
            }
            out.format_tag = read_u16_le(payload + 0);
            out.channels = read_u16_le(payload + 2);
            out.sample_rate = read_u32_le(payload + 4);
            out.block_align = read_u16_le(payload + 12);
            out.bits_per_sample = read_u16_le(payload + 14);
            if (out.format_tag == kFormatExtensible)
            {
                if (size < 40)
                {
                    return AssetError::InvalidData;
                }
                const std::uint16_t extension_size = read_u16_le(payload + 16);
                if (extension_size < 22 || !is_standard_subformat_guid(payload + 24))
                {
                    return AssetError::UnsupportedOperation;
                }
                out.format_tag = read_u16_le(payload + 24);
            }
            if (out.format_tag != kFormatPcm && out.format_tag != kFormatFloat)
            {
                return AssetError::UnsupportedOperation;
            }
            const bool is_supported_bits = out.format_tag == kFormatPcm
                ? (out.bits_per_sample == 8 || out.bits_per_sample == 16 || out.bits_per_sample == 24
                   || out.bits_per_sample == 32)
                : (out.bits_per_sample == 32 || out.bits_per_sample == 64);
            if (!is_supported_bits)
            {
                return AssetError::UnsupportedOperation;
            }
            if (out.channels == 0 || out.channels > kMediaMaxAudioChannels)
            {
                return AssetError::InvalidData;
            }
            if (out.sample_rate == 0 || out.sample_rate > kMediaMaxAudioSampleRate)
            {
                return AssetError::InvalidData;
            }
            const std::uint32_t expected_align = static_cast<std::uint32_t>(out.channels)
                * (out.bits_per_sample / 8u);
            if (out.block_align != expected_align)
            {
                return AssetError::InvalidData;
            }
            return AssetError::None;
        }

        float decode_pcm_sample(const std::byte* source, std::uint16_t bits) noexcept
        {
            switch (bits)
            {
            case 8:
                return (static_cast<float>(static_cast<unsigned>(source[0])) - 128.0f) / 128.0f;
            case 16:
                return static_cast<float>(static_cast<std::int16_t>(read_u16_le(source))) / 32768.0f;
            case 24:
            {
                const std::uint32_t raw = static_cast<std::uint32_t>(static_cast<unsigned>(source[0]))
                    | (static_cast<std::uint32_t>(static_cast<unsigned>(source[1])) << 8)
                    | (static_cast<std::uint32_t>(static_cast<unsigned>(source[2])) << 16);
                const std::int32_t sign_extended = (raw & 0x0080'0000u) != 0
                    ? static_cast<std::int32_t>(raw | 0xFF00'0000u) : static_cast<std::int32_t>(raw);
                return static_cast<float>(sign_extended) / 8388608.0f;
            }
            default:
                return static_cast<float>(static_cast<std::int32_t>(read_u32_le(source))) / 2147483648.0f;
            }
        }
    } // namespace

    ProbeResult probe_wav(ByteView prefix) noexcept
    {
        if (prefix.data == nullptr || prefix.size < 12)
        {
            return ProbeResult::NoMatch;
        }
        if (fourcc_at(prefix.data + 0) != 0x46464952u || fourcc_at(prefix.data + 8) != 0x45564157u)
        {
            return ProbeResult::NoMatch;
        }
        return ProbeResult::Match;
    }

    AssetError import_wav(ByteView input, AudioClipData& out) noexcept
    {
        out = AudioClipData{};
        if (input.data == nullptr || input.size < kRiffHeaderBytes)
        {
            return AssetError::InvalidData;
        }
        const std::byte* bytes = input.data;
        if (fourcc_at(bytes + 0) != 0x46464952u || fourcc_at(bytes + 8) != 0x45564157u)
        {
            return AssetError::InvalidData;
        }
        const std::uint32_t riff_size = read_u32_le(bytes + 4);
        if (riff_size < 4 || riff_size > input.size - 8u)
        {
            return AssetError::InvalidData;
        }
        const std::size_t riff_end = 8u + static_cast<std::size_t>(riff_size);

        bool has_format = false;
        bool has_data = false;
        WavFormat format{};
        const std::byte* data_payload = nullptr;
        std::size_t data_size = 0;

        std::size_t cursor = kRiffHeaderBytes;
        while (cursor + 8u <= riff_end)
        {
            const std::uint32_t chunk_id = fourcc_at(bytes + cursor);
            const std::uint32_t chunk_size = read_u32_le(bytes + cursor + 4);
            const std::size_t payload_offset = cursor + 8u;
            if (chunk_size > riff_end - payload_offset)
            {
                return AssetError::InvalidData;
            }
            if (chunk_id == kChunkFmt)
            {
                if (has_format)
                {
                    return AssetError::InvalidData;
                }
                const AssetError error = parse_fmt_chunk(bytes + payload_offset, chunk_size, format);
                if (error != AssetError::None)
                {
                    return error;
                }
                has_format = true;
            }
            else if (chunk_id == kChunkData)
            {
                if (has_data)
                {
                    return AssetError::InvalidData;
                }
                data_payload = bytes + payload_offset;
                data_size = chunk_size;
                has_data = true;
            }
            cursor = payload_offset + chunk_size;
            if ((chunk_size & 1u) != 0 && cursor < riff_end)
            {
                ++cursor;
            }
        }
        if (cursor != riff_end)
        {
            return AssetError::InvalidData;
        }
        if (!has_format || !has_data)
        {
            return AssetError::InvalidData;
        }

        if (data_size % format.block_align != 0)
        {
            return AssetError::InvalidData;
        }
        const std::uint64_t frames = data_size / format.block_align;
        const std::uint64_t sample_count = frames * format.channels;
        if (sample_count > kMediaMaxAudioSamples)
        {
            return AssetError::OutOfBudget;
        }

        out.sample_rate = format.sample_rate;
        out.channel_count = format.channels;
        out.frame_count = static_cast<std::uint32_t>(frames);
        out.loop_start_frame = 0;
        out.loop_end_frame = 0;
        out.looped = false;
        out.samples.resize(static_cast<std::size_t>(sample_count));

        const std::size_t bytes_per_sample = format.bits_per_sample / 8u;
        for (std::size_t index = 0; index < static_cast<std::size_t>(sample_count); ++index)
        {
            const std::byte* source = data_payload + index * bytes_per_sample;
            float value = 0.0f;
            if (format.format_tag == kFormatPcm)
            {
                value = decode_pcm_sample(source, format.bits_per_sample);
            }
            else if (format.bits_per_sample == 32)
            {
                value = read_f32_le(source);
                if (!std::isfinite(value))
                {
                    return AssetError::InvalidData;
                }
            }
            else
            {
                const double wide = read_f64_le(source);
                if (!std::isfinite(wide))
                {
                    return AssetError::InvalidData;
                }
                value = static_cast<float>(wide);
                if (!std::isfinite(value))
                {
                    return AssetError::InvalidData;         // 超出 f32 表示范围的 double 样本
                }
            }
            out.samples[index] = value;
        }
        return AssetError::None;
    }

    AssetError export_wav(const AudioClipView& view, AssetWriter& writer) noexcept
    {
        if (view.sample_format != AudioSampleFormat::PcmF32Interleaved || view.channel_count == 0
            || view.channel_count > kMediaMaxAudioChannels || view.sample_rate == 0
            || view.sample_rate > kMediaMaxAudioSampleRate)
        {
            return AssetError::InvalidData;
        }
        const std::size_t sample_count = static_cast<std::size_t>(view.frame_count)
            * static_cast<std::size_t>(view.channel_count);
        if (view.samples.size() != sample_count)
        {
            return AssetError::InvalidData;
        }
        const std::uint64_t data_bytes = static_cast<std::uint64_t>(sample_count) * 4u;
        if (data_bytes > 0xFFFF'FFF0ull)
        {
            return AssetError::OutOfBudget;
        }
        const std::uint32_t block_align = static_cast<std::uint32_t>(view.channel_count) * 4u;

        std::byte header[44] = {};
        const std::uint32_t riff_size = static_cast<std::uint32_t>(36u + data_bytes);
        const std::uint32_t data_size = static_cast<std::uint32_t>(data_bytes);
        write_u32_le(header + 0, 0x46464952u);              // "RIFF"
        write_u32_le(header + 4, riff_size);
        write_u32_le(header + 8, 0x45564157u);              // "WAVE"
        write_u32_le(header + 12, kChunkFmt);
        write_u32_le(header + 16, 16);                      // fmt 块长度
        write_u16_le(header + 20, kFormatFloat);
        write_u16_le(header + 22, static_cast<std::uint16_t>(view.channel_count));
        write_u32_le(header + 24, view.sample_rate);
        write_u32_le(header + 28, view.sample_rate * block_align);
        write_u16_le(header + 32, static_cast<std::uint16_t>(block_align));
        write_u16_le(header + 34, 32);
        write_u32_le(header + 36, kChunkData);
        write_u32_le(header + 40, data_size);

        AssetError error = writer.write(header, sizeof(header));
        if (error != AssetError::None)
        {
            return error;
        }
        if (sample_count == 0)
        {
            return AssetError::None;
        }
        std::vector<std::byte> payload(static_cast<std::size_t>(data_bytes), std::byte{ 0 });
        for (std::size_t index = 0; index < sample_count; ++index)
        {
            write_f32_le(payload.data() + index * 4u, view.samples[index]);
        }
        return writer.write(payload.data(), payload.size());
    }
} // namespace ID::Asset::Detail
