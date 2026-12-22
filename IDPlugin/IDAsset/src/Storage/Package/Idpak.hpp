#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "IDAsset/Core/AssetId.hpp"

/**
 *  IDAsset 内部：`.idpak` v1 头与条目表项的小端字节编解码（不进公开 include 路径）。
 *
 *  只做字段字节编解码与结构检查（长度、magic、版本、保留位）；区间、重叠、路径与 CRC 的语义校验
 *  在 AssetPackage.cpp 中完成。协议字段与偏移见公开头 `IDAsset/Storage/AssetPackage.hpp`。
 */

namespace ID::Asset::Detail
{
    inline constexpr std::size_t kIdpakHeaderFieldBytes = 48;
    inline constexpr std::size_t kIdpakEntryFieldBytes  = 64;

    struct IdpakHeader
    {
        std::uint16_t   index_version   = 0;
        std::uint16_t   header_bytes    = 0;
        std::uint32_t   flags           = 0;
        std::uint32_t   entry_count     = 0;
        std::uint64_t   index_offset    = 0;
        std::uint64_t   index_bytes     = 0;
        std::uint64_t   data_offset     = 0;
        std::uint32_t   index_checksum  = 0;
        std::uint32_t   reserved        = 0;
    };

    struct IdpakEntry
    {
        std::uint32_t   path_offset     = 0;
        std::uint32_t   path_length     = 0;
        std::uint64_t   data_offset     = 0;
        std::uint64_t   stored_bytes    = 0;
        std::uint64_t   decoded_bytes   = 0;
        std::uint32_t   checksum        = 0;
        std::uint16_t   compression     = 0;
        std::uint16_t   flags           = 0;
        std::uint16_t   alignment       = 1;
        std::uint16_t   reserved        = 0;
        AssetId         asset_id{};
        std::uint32_t   reserved2       = 0;
    };

    enum class IdpakDecodeStatus : std::uint8_t
    {
        Ok = 0,
        Truncated,              // 字节不足一个完整头或表项
        BadMagic,               // magic 不是 "IDPK"
        UnsupportedVersion,     // index_version 不是 1
        InvalidField,           // header_bytes 不符或保留字段非零
    };

    /**
     *  @brief 解码 48 字节头部
     *  @param bytes 至少 48 字节的输入
     *  @return 成功返回 Ok 并写入字段；magic 不符返回 BadMagic，版本不符返回 UnsupportedVersion，
     *          header_bytes 不符或保留字段非零返回 InvalidField
     */
    IdpakDecodeStatus decode_idpak_header(std::span<const std::byte> bytes, IdpakHeader& out) noexcept;

    /**
     *  @brief 解码 64 字节条目表项（保留字段非零返回 InvalidField）
     */
    IdpakDecodeStatus decode_idpak_entry(std::span<const std::byte> bytes, IdpakEntry& out) noexcept;

    /**
     *  @brief 按协议字段顺序写出 48 字节头部（调用方保证 out 可写 48 字节）
     */
    void encode_idpak_header(const IdpakHeader& header, std::byte* out) noexcept;

    /**
     *  @brief 按协议字段顺序写出 64 字节条目表项（调用方保证 out 可写 64 字节）
     */
    void encode_idpak_entry(const IdpakEntry& entry, std::byte* out) noexcept;

    // 小端读写与路径字节序比较（AssetPackage.cpp 与包头 CRC 校验共用）
    std::uint16_t idpak_read_u16(const std::byte* bytes) noexcept;
    std::uint32_t idpak_read_u32(const std::byte* bytes) noexcept;
    std::uint64_t idpak_read_u64(const std::byte* bytes) noexcept;
    void idpak_write_u16(std::byte* bytes, std::uint16_t value) noexcept;
    void idpak_write_u32(std::byte* bytes, std::uint32_t value) noexcept;
    void idpak_write_u64(std::byte* bytes, std::uint64_t value) noexcept;

    /**
     *  @brief 按无符号字节序比较两个路径（与 `std::memcmp` 同口径）
     *  @return lhs 小于 rhs 返回负值，相等返回 0，大于返回正值
     */
    int idpak_compare_paths(const char* lhs, std::size_t lhs_length, const char* rhs, std::size_t rhs_length) noexcept;
} // namespace ID::Asset::Detail
