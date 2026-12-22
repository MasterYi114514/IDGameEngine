#include "Storage/Package/Idpak.hpp"

#include <cstring>

#include "IDAsset/Storage/AssetPackage.hpp"

/**
 *  IDAsset 内部：`.idpak` v1 字节编解码实现（纯函数，不访问文件系统）。
 *
 *  所有多字节整数按小端读写；读用 `std::memcpy` 取字段，不依赖结构体布局与对齐。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        bool has_idpak_magic(std::span<const std::byte> bytes) noexcept
        {
            if (bytes.size() < sizeof(kIdpakMagic) || bytes.data() == nullptr)
            {
                return false;
            }
            for (std::size_t index = 0; index < sizeof(kIdpakMagic); ++index)
            {
                if (bytes[index] != static_cast<std::byte>(kIdpakMagic[index]))
                {
                    return false;
                }
            }
            return true;
        }
    } // namespace

    std::uint16_t idpak_read_u16(const std::byte* bytes) noexcept
    {
        const auto low = static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(bytes[0]));
        const auto high = static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(bytes[1]));
        return static_cast<std::uint16_t>(low | static_cast<std::uint16_t>(high << 8));
    }

    std::uint32_t idpak_read_u32(const std::byte* bytes) noexcept
    {
        std::uint32_t value = 0;
        value |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[0]));
        value |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[1])) << 8;
        value |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[2])) << 16;
        value |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[3])) << 24;
        return value;
    }

    std::uint64_t idpak_read_u64(const std::byte* bytes) noexcept
    {
        std::uint64_t value = 0;
        for (std::size_t index = 0; index < 8; ++index)
        {
            value |= static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(bytes[index])) << (index * 8u);
        }
        return value;
    }

    void idpak_write_u16(std::byte* bytes, std::uint16_t value) noexcept
    {
        bytes[0] = static_cast<std::byte>(value & 0xFFu);
        bytes[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
    }

    void idpak_write_u32(std::byte* bytes, std::uint32_t value) noexcept
    {
        for (std::size_t index = 0; index < 4; ++index)
        {
            bytes[index] = static_cast<std::byte>((value >> (index * 8u)) & 0xFFu);
        }
    }

    void idpak_write_u64(std::byte* bytes, std::uint64_t value) noexcept
    {
        for (std::size_t index = 0; index < 8; ++index)
        {
            bytes[index] = static_cast<std::byte>((value >> (index * 8u)) & 0xFFu);
        }
    }

    int idpak_compare_paths(const char* lhs, std::size_t lhs_length, const char* rhs, std::size_t rhs_length) noexcept
    {
        const std::size_t common = lhs_length < rhs_length ? lhs_length : rhs_length;
        if (common > 0)
        {
            const int result = std::memcmp(lhs, rhs, common);
            if (result != 0)
            {
                return result;
            }
        }
        if (lhs_length == rhs_length)
        {
            return 0;
        }
        return lhs_length < rhs_length ? -1 : 1;
    }

    IdpakDecodeStatus decode_idpak_header(std::span<const std::byte> bytes, IdpakHeader& out) noexcept
    {
        if (bytes.data() == nullptr || bytes.size() < kIdpakHeaderFieldBytes)
        {
            return IdpakDecodeStatus::Truncated;
        }
        if (!has_idpak_magic(bytes))
        {
            return IdpakDecodeStatus::BadMagic;
        }

        IdpakHeader header{};
        header.index_version = idpak_read_u16(bytes.data() + 4);
        header.header_bytes = idpak_read_u16(bytes.data() + 6);
        header.flags = idpak_read_u32(bytes.data() + 8);
        header.entry_count = idpak_read_u32(bytes.data() + 12);
        header.index_offset = idpak_read_u64(bytes.data() + 16);
        header.index_bytes = idpak_read_u64(bytes.data() + 24);
        header.data_offset = idpak_read_u64(bytes.data() + 32);
        header.index_checksum = idpak_read_u32(bytes.data() + 40);
        header.reserved = idpak_read_u32(bytes.data() + 44);

        if (header.index_version != kIdpakIndexVersion)
        {
            return IdpakDecodeStatus::UnsupportedVersion;
        }
        if (header.header_bytes != kIdpakHeaderFieldBytes || header.flags != 0 || header.reserved != 0)
        {
            return IdpakDecodeStatus::InvalidField;
        }
        out = header;
        return IdpakDecodeStatus::Ok;
    }

    IdpakDecodeStatus decode_idpak_entry(std::span<const std::byte> bytes, IdpakEntry& out) noexcept
    {
        if (bytes.data() == nullptr || bytes.size() < kIdpakEntryFieldBytes)
        {
            return IdpakDecodeStatus::Truncated;
        }

        IdpakEntry entry{};
        entry.path_offset = idpak_read_u32(bytes.data() + 0);
        entry.path_length = idpak_read_u32(bytes.data() + 4);
        entry.data_offset = idpak_read_u64(bytes.data() + 8);
        entry.stored_bytes = idpak_read_u64(bytes.data() + 16);
        entry.decoded_bytes = idpak_read_u64(bytes.data() + 24);
        entry.checksum = idpak_read_u32(bytes.data() + 32);
        entry.compression = idpak_read_u16(bytes.data() + 36);
        entry.flags = idpak_read_u16(bytes.data() + 38);
        entry.alignment = idpak_read_u16(bytes.data() + 40);
        entry.reserved = idpak_read_u16(bytes.data() + 42);
        for (std::size_t index = 0; index < kAssetIdBytes; ++index)
        {
            entry.asset_id.bytes[index] = std::to_integer<std::uint8_t>(bytes.data()[44 + index]);
        }
        entry.reserved2 = idpak_read_u32(bytes.data() + 60);

        if (entry.reserved != 0 || entry.reserved2 != 0)
        {
            return IdpakDecodeStatus::InvalidField;
        }
        out = entry;
        return IdpakDecodeStatus::Ok;
    }

    void encode_idpak_header(const IdpakHeader& header, std::byte* out) noexcept
    {
        for (std::size_t index = 0; index < sizeof(kIdpakMagic); ++index)
        {
            out[index] = static_cast<std::byte>(kIdpakMagic[index]);
        }
        idpak_write_u16(out + 4, header.index_version);
        idpak_write_u16(out + 6, header.header_bytes);
        idpak_write_u32(out + 8, header.flags);
        idpak_write_u32(out + 12, header.entry_count);
        idpak_write_u64(out + 16, header.index_offset);
        idpak_write_u64(out + 24, header.index_bytes);
        idpak_write_u64(out + 32, header.data_offset);
        idpak_write_u32(out + 40, header.index_checksum);
        idpak_write_u32(out + 44, header.reserved);
    }

    void encode_idpak_entry(const IdpakEntry& entry, std::byte* out) noexcept
    {
        idpak_write_u32(out + 0, entry.path_offset);
        idpak_write_u32(out + 4, entry.path_length);
        idpak_write_u64(out + 8, entry.data_offset);
        idpak_write_u64(out + 16, entry.stored_bytes);
        idpak_write_u64(out + 24, entry.decoded_bytes);
        idpak_write_u32(out + 32, entry.checksum);
        idpak_write_u16(out + 36, entry.compression);
        idpak_write_u16(out + 38, entry.flags);
        idpak_write_u16(out + 40, entry.alignment);
        idpak_write_u16(out + 42, entry.reserved);
        for (std::size_t index = 0; index < kAssetIdBytes; ++index)
        {
            out[44 + index] = static_cast<std::byte>(entry.asset_id.bytes[index]);
        }
        idpak_write_u32(out + 60, entry.reserved2);
    }
} // namespace ID::Asset::Detail
