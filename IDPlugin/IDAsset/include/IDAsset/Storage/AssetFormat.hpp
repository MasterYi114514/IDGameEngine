#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetPayload.hpp"

/**
 *  IDAS v1（`.idasset`）磁盘字节协议常量与只读辅助。
 *
 *  协议是磁盘字节协议，不是 C++ 结构体布局：所有多字节整数按小端读写，字段偏移固定。
 *  头 64 字节、块表项 48 字节；`kind` 为 ASCII FourCC 按小端 u32 写出（写入 `make_ias_fourcc('M','E','T','A')`
 *  的字节序列恰好为 "META"）。
 *
 *  v1 约束：
 *  - 头 flags = 0；块 flags 位 0 表示必需，其它位保留（写入清零，读取遇到保留位即拒绝）；
 *  - 压缩 0 = 原样；1 = Zstd 为保留值，当前未编入时读取返回 UnsupportedOperation；
 *  - `checksum` 是存储字节的 CRC-32/ISO-HDLC，仅用于误损检测，不构成可信来源证明；
 *  - 默认 16 字节块对齐；块 `alignment` 为 1..4096 的二次幂。
 */

namespace ID::Asset
{
    inline constexpr std::uint8_t   kIdasMagic[4]               = { 'I', 'D', 'A', 'S' };
    inline constexpr std::uint16_t  kIdasContainerVersion       = 1;
    inline constexpr std::size_t    kIdasHeaderBytes            = 64;
    inline constexpr std::size_t    kIdasChunkEntryBytes        = 48;
    inline constexpr std::size_t    kIdasDefaultAlignment       = 16;
    inline constexpr std::size_t    kIdasMaxChunks              = 256;
    inline constexpr std::size_t    kIdasMaxMetaBytes           = 64u * 1024u;
    inline constexpr std::size_t    kIdasMaxDescBytes           = 16u * 1024u;
    inline constexpr std::uint16_t  kIdasChunkFlagRequired      = 1u;
    inline constexpr std::uint16_t  kIdasCompressionNone        = 0;
    inline constexpr std::uint16_t  kIdasCompressionZstd        = 1;
    inline constexpr std::uint32_t  kMaxDependencies            = 64;
    inline constexpr std::size_t    kMaxDependencyFieldBytes    = 63;

    /**
     *  @brief 按小端 u32 语义组合 ASCII FourCC（'a' 为最低字节，文件中按字节顺序写出 "abcd"）
     */
    inline constexpr std::uint32_t make_ias_fourcc(char a, char b, char c, char d) noexcept
    {
        return static_cast<std::uint32_t>(static_cast<std::uint8_t>(a))
            | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(b)) << 8)
            | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(c)) << 16)
            | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(d)) << 24);
    }

    inline constexpr std::uint32_t kChunkKindMeta = make_ias_fourcc('M', 'E', 'T', 'A');
    inline constexpr std::uint32_t kChunkKindDesc = make_ias_fourcc('D', 'E', 'S', 'C');
    inline constexpr std::uint32_t kChunkKindData = make_ias_fourcc('D', 'A', 'T', 'A');

    /**
     *  META 的依赖项描述（只用于写出与读入校验，不持有内存）。
     */
    struct DependencyDesc
    {
        std::string_view    id          = {};       // 目标资产 ID 文本（不透明稳定字符串，1..kMaxDependencyFieldBytes）
        std::string_view    type_key    = {};       // 目标类型键
        bool                is_hard     = true;     // 硬依赖 = true；软依赖 = false
    };

    static_assert(std::is_trivially_copyable_v<DependencyDesc>, "DependencyDesc 必须可平凡复制");
    static_assert(std::is_standard_layout_v<DependencyDesc>, "DependencyDesc 必须标准布局");

    /**
     *  @brief 计算 CRC-32/ISO-HDLC（反射多项式 0xEDB88320，初值与异或输出为 0xFFFFFFFF）
     *  @param data 字节起址；空长度时允许为 nullptr
     *  @param size 字节数
     *  @return CRC-32 值；空输入返回 0
     *  @note 仅用于 IDAS 块误损检测，不用于安全校验或哈希表键
     */
    ID_ASSET_API std::uint32_t idas_crc32(const std::byte* data, std::size_t size) noexcept;

    inline std::uint32_t idas_crc32(ByteView view) noexcept
    {
        return idas_crc32(view.data, view.size);
    }
} // namespace ID::Asset
