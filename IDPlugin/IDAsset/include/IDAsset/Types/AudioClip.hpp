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
 *  AudioClip：音频片段资源的默认 CPU 数据契约（专项设计 4.2 的 TypeCode 26）。
 *
 *  - 类型键 `id.audio_clip`、内置类型编号 26；默认布局 `default`（布局索引 0、视图版本 1、载荷对齐 8）；
 *  - 规范载荷（Schema v1）为 64 字节小端头 + 连续采样区，头字段顺序固定：
 *      magic "AUDC" | schema_version u16=1 | header_bytes u16=64 | flags u32 | sample_rate u32 |
 *      channel_count u32 | frame_count u32 | loop_start_frame u32 | loop_end_frame u32 |
 *      data_offset u64=64 | data_bytes u64 | sample_format u32=0 | reserved u32=0 | reserved2 u64=0
 *    `flags` 位 0 = 循环区间有效，其它位必须为 0；总长严格等于 `64 + data_bytes`，无节间填充；
 *  - 采样格式只有一种：`PcmF32Interleaved`（交错 32 位 IEEE 754 浮点，帧主序：帧 0 的 0..N-1 声道在
 *    最前），全部样本必须有限（拒绝 NaN / Inf）；整数 PCM 源按固定归一化规则转为 f32（见 WAV 导入器
 *    契约），`data_bytes = frame_count * channel_count * 4`；
 *  - 循环点：`flags` 位 0 置位时要求 `loop_start_frame < loop_end_frame <= frame_count`，整段循环为
 *    `[0, frame_count)`；未置位时两个字段必须为 0。WAV 导入当前不解析 `smpl` 循环块，因此新建片段
 *    恒为未循环；
 *  - 只表示为完整解码后的 CPU 交错 f32 数据；压缩音频（FLAC / MP3 / Ogg Vorbis / Opus）与“流模式存
 *    编码帧”属于后续阶段，本契约不为它们保留假字段，遇到这类源文件由导入器显式拒绝；
 *  - `AudioClipView::samples` 是 `AssetTraits<AudioClip>::make_view` 在规范载荷上切出的借用视图：
 *    指向租约持有的不可变修订，载荷基址 8 字节对齐、采样区从偏移 64 开始（满足 `float` 的对齐）。
 *    规范载荷由库内 `std::byte` 缓冲承载，按 C++20 隐式对象创建规则以对齐的 f32 视图读取；
 *    视图不复制、不改写，也不把编码源字节当作采样数据。
 */

namespace ID::Asset
{
    using AudioSampleFormatUINT = std::uint32_t;

    /**
     *  采样格式；`Count` 是哨兵与表长。当前只实现交错 PCM f32（规范内存布局）。
     */
    enum class AudioSampleFormat : AudioSampleFormatUINT
    {
        PcmF32Interleaved   = 0,

        Count               = 1,
    };

    static_assert(sizeof(AudioSampleFormat) == sizeof(AudioSampleFormatUINT),
                  "AudioSampleFormat 的底层类型必须与转换函数返回类型同宽");

    ID_FORCEINLINE constexpr AudioSampleFormatUINT to_audio_sample_format_uint(AudioSampleFormat format) noexcept
    {
        return static_cast<AudioSampleFormatUINT>(format);
    }

    ID_FORCEINLINE constexpr AudioSampleFormat to_audio_sample_format(AudioSampleFormatUINT value) noexcept
    {
        return static_cast<AudioSampleFormat>(value);
    }

    inline constexpr std::string_view   kTypeKeyAudioClip                  = "id.audio_clip";
    inline constexpr AssetTypeUINT      kAudioClipTypeCode                 = 26;
    inline constexpr std::uint32_t      kAudioClipPayloadSchemaVersion     = 1;
    inline constexpr std::size_t        kAudioClipPayloadHeaderBytes       = 64;
    inline constexpr std::uint32_t      kAudioClipPayloadFlagLoop          = 1u << 0;

    // 源格式键
    inline constexpr std::string_view   kAudioClipFormatKeyWavV1           = "wav.v1";

    /**
     *  AudioClip 的只读 CPU 视图：采样数据借用自底层不可变修订，本视图不拥有内存。
     *  @note 借用自 `AssetLease<AudioClip>::view()`，不得超过租约寿命；默认视图为空
     *  @note 不变量：samples.size() == frame_count * channel_count
     */
    struct AudioClipView
    {
        std::uint32_t           sample_rate         = 0;
        std::uint32_t           channel_count       = 0;
        std::uint32_t           frame_count         = 0;
        std::uint32_t           loop_start_frame    = 0;
        std::uint32_t           loop_end_frame      = 0;
        AudioSampleFormat       sample_format       = AudioSampleFormat::PcmF32Interleaved;
        std::span<const float>  samples{};              // 交错 PCM f32，长度见不变量
    };

    static_assert(std::is_trivially_copyable_v<AudioClipView>, "AudioClipView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<AudioClipView>, "AudioClipView 必须标准布局");

    /**
     *  @brief 片段是否带循环区间（`loop_start_frame < loop_end_frame`）
     */
    ID_FORCEINLINE constexpr bool audio_clip_has_loop(const AudioClipView& view) noexcept
    {
        return view.loop_start_frame < view.loop_end_frame;
    }

    /**
     *  @brief 交错样本总数（`frame_count * channel_count`）
     */
    ID_FORCEINLINE constexpr std::size_t audio_clip_sample_count(const AudioClipView& view) noexcept
    {
        return static_cast<std::size_t>(view.frame_count) * static_cast<std::size_t>(view.channel_count);
    }

    /**
     *  AudioClip 类型标签；只用于模板参数与 traits 接线，不承载数据。
     */
    struct AudioClip
    {
    };

    namespace Detail
    {
        ID_FORCEINLINE constexpr std::uint16_t audio_read_u16(const std::byte* data) noexcept
        {
            return static_cast<std::uint16_t>(static_cast<unsigned>(data[0])
                | (static_cast<unsigned>(data[1]) << 8));
        }

        ID_FORCEINLINE constexpr std::uint32_t audio_read_u32(const std::byte* data) noexcept
        {
            return static_cast<std::uint32_t>(static_cast<unsigned>(data[0]))
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[1])) << 8)
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[2])) << 16)
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[3])) << 24);
        }

        ID_FORCEINLINE constexpr std::uint64_t audio_read_u64(const std::byte* data) noexcept
        {
            return static_cast<std::uint64_t>(audio_read_u32(data))
                | (static_cast<std::uint64_t>(audio_read_u32(data + 4)) << 32);
        }
    } // namespace Detail

    template <>
    struct AssetTraits<AudioClip>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = static_cast<AssetType>(kAudioClipTypeCode);
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = AudioClipView;

        /**
         *  @brief 在已校验的规范载荷上切出只读视图
         *  @param data 规范载荷起址；必须按 8 字节对齐
         *  @param size 载荷字节数
         *  @return 头部、长度或枚举非法时返回空视图；不做样本内容语义校验
         *  @note 采样区位于偏移 64，基址 8 字节对齐保证 `float` 读取的对齐前提
         */
        static constexpr View make_view(const void* data, std::size_t size) noexcept
        {
            if (data == nullptr || size < kAudioClipPayloadHeaderBytes)
            {
                return View{};
            }
            const std::byte* bytes = static_cast<const std::byte*>(data);
            // 'A' 'U' 'D' 'C' 按小端 u32 拼出的常量
            if (Detail::audio_read_u32(bytes + 0) != 0x43445541u)
            {
                return View{};
            }
            if (Detail::audio_read_u16(bytes + 4) != static_cast<std::uint16_t>(kAudioClipPayloadSchemaVersion)
                || Detail::audio_read_u16(bytes + 6) != static_cast<std::uint16_t>(kAudioClipPayloadHeaderBytes))
            {
                return View{};
            }
            const std::uint32_t flags = Detail::audio_read_u32(bytes + 8);
            const std::uint32_t sample_rate = Detail::audio_read_u32(bytes + 12);
            const std::uint32_t channel_count = Detail::audio_read_u32(bytes + 16);
            const std::uint32_t frame_count = Detail::audio_read_u32(bytes + 20);
            const std::uint32_t loop_start = Detail::audio_read_u32(bytes + 24);
            const std::uint32_t loop_end = Detail::audio_read_u32(bytes + 28);
            const std::uint64_t data_offset = Detail::audio_read_u64(bytes + 32);
            const std::uint64_t data_bytes = Detail::audio_read_u64(bytes + 40);
            const std::uint32_t sample_format = Detail::audio_read_u32(bytes + 48);
            if ((flags & ~kAudioClipPayloadFlagLoop) != 0 || sample_rate == 0 || channel_count == 0
                || sample_format >= to_audio_sample_format_uint(AudioSampleFormat::Count)
                || data_offset != kAudioClipPayloadHeaderBytes
                || data_bytes != static_cast<std::uint64_t>(size - kAudioClipPayloadHeaderBytes))
            {
                return View{};
            }
            const std::uint64_t expected = static_cast<std::uint64_t>(frame_count)
                * static_cast<std::uint64_t>(channel_count) * 4u;
            if (expected != data_bytes)
            {
                return View{};
            }
            if ((flags & kAudioClipPayloadFlagLoop) != 0)
            {
                if (loop_start >= loop_end || loop_end > frame_count)
                {
                    return View{};
                }
            }
            else if (loop_start != 0 || loop_end != 0)
            {
                return View{};
            }
            View view{};
            view.sample_rate = sample_rate;
            view.channel_count = channel_count;
            view.frame_count = frame_count;
            view.loop_start_frame = loop_start;
            view.loop_end_frame = loop_end;
            view.sample_format = to_audio_sample_format(sample_format);
            view.samples = std::span<const float>(reinterpret_cast<const float*>(bytes + kAudioClipPayloadHeaderBytes),
                static_cast<std::size_t>(frame_count) * static_cast<std::size_t>(channel_count));
            return view;
        }
    };

    static_assert(IsAssetType<AudioClip>, "AssetTraits<AudioClip> 接线不完整");
    static_assert(to_asset_type_uint(AssetTraits<AudioClip>::kType) == kAudioClipTypeCode
                  && kAudioClipTypeCode >= kBuiltinTypeCodeFirst && kAudioClipTypeCode <= kBuiltinTypeCodeLast,
                  "AudioClip 的类型编号必须是内置编号 26");
} // namespace ID::Asset
