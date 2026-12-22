#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "Core/Core.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetPayload.hpp"

/**
 *  IDAsset 内部：媒体类型（Texture / AudioClip / Document / DataTable）共用的媒体配额与小端读写原语
 *  （不进公开 include 路径）。
 *
 *  - 配额在执行任何分配、乘加之前生效：尺寸、像素数、采样数、行列数、字符串池与总字节数都先与上限比较，
 *    再做 `count * stride` 这类受检乘加；超限统一返回 `OutOfBudget`，字段非法返回 `InvalidData`；
 *  - 全部多字节整数按小端逐字节搬运，不依赖主机端序、对齐或结构体内存转储；
 *  - half 转换只用于 HDR → RGBA16F：非有限输入由转换函数收敛为 0，读取端用 `is_finite_half_bits`
 *    拒绝指数全 1 的非法半精浮点。
 */

namespace ID::Asset::Detail
{
    inline constexpr std::uint32_t  kMediaSchemaVersion             = 1;
    inline constexpr std::uint32_t  kMediaMaxTextureDimension       = 16384;
    inline constexpr std::uint64_t  kMediaMaxTexturePixels          = 1ull << 24;           // 16,777,216 像素
    inline constexpr std::uint32_t  kMediaMaxAudioChannels          = 32;
    inline constexpr std::uint32_t  kMediaMaxAudioSampleRate        = 768000;
    inline constexpr std::uint64_t  kMediaMaxAudioSamples           = 1ull << 25;           // 33,554,432 个交错样本
    inline constexpr std::size_t    kMediaMaxDocumentBytes          = 16u * 1024u * 1024u;
    inline constexpr std::uint32_t  kMediaMaxDataTableRows          = 1'000'000;
    inline constexpr std::uint32_t  kMediaMaxDataTableColumns       = 256;
    inline constexpr std::uint32_t  kMediaMaxDataTableNameBytes     = 1024;
    inline constexpr std::uint64_t  kMediaMaxDataTableStringPoolBytes = 16ull * 1024ull * 1024ull;
    inline constexpr std::uint64_t  kMediaMaxDataTableTotalBytes    = 64ull * 1024ull * 1024ull;

    static_assert(kMediaSchemaVersion == kBuiltinSchemaVersion,
                  "媒体类型的规范载荷 Schema 版本与内置 IDAS schema_version 必须一致（IDAS 头只接受 1）");

    ID_FORCEINLINE std::uint16_t read_u16_le(const std::byte* data) noexcept
    {
        return static_cast<std::uint16_t>(static_cast<unsigned>(data[0])
            | (static_cast<unsigned>(data[1]) << 8));
    }

    ID_FORCEINLINE std::uint32_t read_u32_le(const std::byte* data) noexcept
    {
        return static_cast<std::uint32_t>(static_cast<unsigned>(data[0]))
            | (static_cast<std::uint32_t>(static_cast<unsigned>(data[1])) << 8)
            | (static_cast<std::uint32_t>(static_cast<unsigned>(data[2])) << 16)
            | (static_cast<std::uint32_t>(static_cast<unsigned>(data[3])) << 24);
    }

    ID_FORCEINLINE std::uint64_t read_u64_le(const std::byte* data) noexcept
    {
        return static_cast<std::uint64_t>(read_u32_le(data))
            | (static_cast<std::uint64_t>(read_u32_le(data + 4)) << 32);
    }

    ID_FORCEINLINE void write_u16_le(std::byte* data, std::uint16_t value) noexcept
    {
        data[0] = static_cast<std::byte>(static_cast<unsigned>(value & 0xFFu));
        data[1] = static_cast<std::byte>(static_cast<unsigned>((value >> 8) & 0xFFu));
    }

    ID_FORCEINLINE void write_u32_le(std::byte* data, std::uint32_t value) noexcept
    {
        data[0] = static_cast<std::byte>(value & 0xFFu);
        data[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
        data[2] = static_cast<std::byte>((value >> 16) & 0xFFu);
        data[3] = static_cast<std::byte>((value >> 24) & 0xFFu);
    }

    ID_FORCEINLINE void write_u64_le(std::byte* data, std::uint64_t value) noexcept
    {
        write_u32_le(data, static_cast<std::uint32_t>(value & 0xFFFF'FFFFull));
        write_u32_le(data + 4, static_cast<std::uint32_t>(value >> 32));
    }

    ID_FORCEINLINE float read_f32_le(const std::byte* data) noexcept
    {
        const std::uint32_t bits = read_u32_le(data);
        return std::bit_cast<float>(bits);
    }

    ID_FORCEINLINE double read_f64_le(const std::byte* data) noexcept
    {
        const std::uint64_t bits = read_u64_le(data);
        return std::bit_cast<double>(bits);
    }

    ID_FORCEINLINE void write_f32_le(std::byte* data, float value) noexcept
    {
        write_u32_le(data, std::bit_cast<std::uint32_t>(value));
    }

    ID_FORCEINLINE void write_f64_le(std::byte* data, double value) noexcept
    {
        write_u64_le(data, std::bit_cast<std::uint64_t>(value));
    }

    /**
     *  @brief 把 f32 按 IEEE 754 binary16 最近偶数舍入成半精度位模式
     *  @param value 输入值
     *  @return 半精度位模式；NaN / Inf 与超出最大有限值的输入收敛为 0
     */
    std::uint16_t float_to_half_bits(float value) noexcept;

    /**
     *  @brief 检查半精度位模式是否为有限值（指数位不全 1）
     */
    ID_FORCEINLINE constexpr bool is_finite_half_bits(std::uint16_t bits) noexcept
    {
        return (bits & 0x7C00u) != 0x7C00u;
    }
} // namespace ID::Asset::Detail
