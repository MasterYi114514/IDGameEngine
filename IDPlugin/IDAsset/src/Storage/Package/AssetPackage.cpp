#include "IDAsset/Storage/AssetPackage.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Storage/AssetFormat.hpp"
#include "Storage/FileWriter.hpp"
#include "Storage/PathPolicy.hpp"
#include "Storage/Package/Idpak.hpp"
#include "Storage/Package/PackageImpl.hpp"
#include "Storage/Package/SourceAccess.hpp"
#include "Storage/Package/SourceNode.hpp"

/**
 *  IDAsset 内部：`.idpak` v1 打开、按区间读取、CRC 校验与确定性写出实现。
 *
 *  不变量：
 *  1. 打开时一次校验全部结构：头/表/字符串表/数据区的边界、乘加溢出、对齐、路径规范与严格升序、
 *     区间互不重叠、索引区 CRC；任一项不符整包拒绝，不做部分接受、不留半成品快照；
 *  2. 读取单个条目只读其字节区间：经包文件源的定位读，不解压、不预读其它条目；
 *     `verify` 只对该条目顺序读一次并核对 CRC；
 *  3. 所有失败路径经 RAII 守卫释放已分配的快照、索引字节与临时数组；
 *  4. 快照引用计数由 `AssetPackage` 与已打开的范围源各持一份，最后一个引用释放时才关闭文件源。
 */

namespace ID::Asset
{
    namespace
    {
        // CRC-32/ISO-HDLC 表（与 AssetFormat.hpp 的 idas_crc32 同一多项式）；用于流式校验条目字节
        constexpr std::array<std::uint32_t, 256> make_crc_table() noexcept
        {
            std::array<std::uint32_t, 256> table{};
            for (std::uint32_t index = 0; index < 256; ++index)
            {
                std::uint32_t value = index;
                for (std::uint32_t bit = 0; bit < 8; ++bit)
                {
                    value = ((value & 1u) != 0) ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
                }
                table[index] = value;
            }
            return table;
        }

        constexpr std::array<std::uint32_t, 256> kIdpakCrcTable = make_crc_table();

        std::uint32_t crc32_update(std::uint32_t state, const std::byte* data, std::size_t size) noexcept
        {
            for (std::size_t index = 0; index < size; ++index)
            {
                const std::uint32_t byte_value = std::to_integer<std::uint32_t>(data[index]);
                state = kIdpakCrcTable[(state ^ byte_value) & 0xFFu] ^ (state >> 8);
            }
            return state;
        }

        bool add_overflow_u64(std::uint64_t base, std::uint64_t offset, std::uint64_t& out) noexcept
        {
            if (base > static_cast<std::uint64_t>(-1) - offset)
            {
                return true;
            }
            out = base + offset;
            return false;
        }

        bool align_up_u64(std::uint64_t value, std::uint64_t alignment, std::uint64_t& out) noexcept
        {
            if (alignment == 0 || (alignment & (alignment - 1)) != 0)
            {
                return false;
            }
            const std::uint64_t mask = alignment - 1;
            if (value > static_cast<std::uint64_t>(-1) - mask)
            {
                return false;
            }
            out = (value + mask) & ~mask;
            return true;
        }

        // 快照守卫：未提交时释放 PackageImpl（含索引字节、条目数组与包文件源）
        struct PackageGuard
        {
            Detail::PackageImpl*    pointer = nullptr;

            ~PackageGuard() noexcept
            {
                if (pointer != nullptr)
                {
                    Detail::release_package(pointer);
                }
            }

            Detail::PackageImpl* release() noexcept
            {
                Detail::PackageImpl* const result = pointer;
                pointer = nullptr;
                return result;
            }
        };

        // 数组守卫：delete[] 一个 new[] 缓冲（`std::byte` 或 `std::size_t` 等平凡类型）
        template <typename T>
        struct ArrayGuard
        {
            T*  pointer = nullptr;

            ~ArrayGuard() noexcept
            {
                delete[] pointer;
            }
        };

        struct OffsetRange
        {
            std::uint64_t   begin   = 0;
            std::uint64_t   end     = 0;
        };

        // 写出用的路径排序视图（指向调用方输入的 NUL 结尾路径）
        struct WriteOrderEntry
        {
            const char*     text    = nullptr;
            std::uint32_t   length  = 0;
            std::size_t     index   = 0;
        };

        std::size_t text_length_bounded(const char* text, std::size_t capacity) noexcept
        {
            if (text == nullptr)
            {
                return capacity;
            }
            std::size_t length = 0;
            while (length < capacity && text[length] != '\0')
            {
                ++length;
            }
            return length;
        }
    } // namespace

    namespace Detail
    {
        void retain_package(PackageImpl* package) noexcept
        {
            if (package != nullptr)
            {
                (void)package->ref_count.fetch_add(1, std::memory_order_relaxed);
            }
        }

        void release_package(PackageImpl* package) noexcept
        {
            if (package == nullptr)
            {
                return;
            }
            const std::uint32_t previous = package->ref_count.fetch_sub(1, std::memory_order_acq_rel);
            if (previous != 1)
            {
                return;
            }
            delete[] package->index_bytes;
            package->index_bytes = nullptr;
            delete[] package->entries;
            package->entries = nullptr;
            package->file_source.close();
            delete package;
        }

        AssetError read_package_bytes(PackageImpl* package, std::uint64_t offset, std::span<std::byte> out) noexcept
        {
            if (package == nullptr)
            {
                return AssetError::InvalidData;
            }
            if (out.empty())
            {
                return offset <= package->package_bytes ? AssetError::None : AssetError::InvalidData;
            }
            if (offset > package->package_bytes
                || static_cast<std::uint64_t>(out.size()) > package->package_bytes - offset)
            {
                return AssetError::InvalidData;
            }
            const Result<std::size_t> read = package->file_source.read_at(offset, out);
            if (!read)
            {
                return read.error();
            }
            return AssetError::None;
        }

        void release_package_ref(PackageImpl* package) noexcept
        {
            release_package(package);
        }

        AssetError read_package_range(PackageImpl* package, std::uint64_t offset, std::span<std::byte> out) noexcept
        {
            if (package == nullptr)
            {
                return AssetError::InvalidData;
            }
            return read_package_bytes(package, offset, out);
        }
    } // namespace Detail

    AssetPackage::~AssetPackage() noexcept
    {
        close();
    }

    AssetPackage::AssetPackage(AssetPackage&& other) noexcept
        : m_impl(other.m_impl)
    {
        other.m_impl = nullptr;
    }

    AssetPackage& AssetPackage::operator=(AssetPackage&& other) noexcept
    {
        if (this != &other)
        {
            close();
            m_impl = other.m_impl;
            other.m_impl = nullptr;
        }
        return *this;
    }

    Result<AssetPackage> AssetPackage::open_file(std::string_view absolute_path,
        std::size_t max_package_bytes, std::size_t max_index_bytes) noexcept
    {
        const std::size_t index_budget =
            (max_index_bytes == 0 || max_index_bytes > kIdpakMaxIndexBytes) ? kIdpakMaxIndexBytes : max_index_bytes;

        Result<AssetSource> opened = AssetSource::open_file(absolute_path, max_package_bytes);
        if (!opened)
        {
            return opened.error();
        }

        Detail::PackageImpl* const raw_impl = new (std::nothrow) Detail::PackageImpl{};
        if (raw_impl == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        PackageGuard guard{ raw_impl };
        raw_impl->file_source = std::move(opened).value();
        raw_impl->package_bytes = raw_impl->file_source.size();

        const std::uint64_t file_bytes = raw_impl->package_bytes;
        if (file_bytes < kIdpakHeaderBytes)
        {
            return AssetError::InvalidData;
        }

        std::byte header_raw[kIdpakHeaderBytes] = {};
        const Result<std::size_t> header_read = raw_impl->file_source.read_at(0,
            std::span<std::byte>(header_raw, kIdpakHeaderBytes));
        if (!header_read)
        {
            return header_read.error();
        }

        Detail::IdpakHeader header{};
        const Detail::IdpakDecodeStatus header_status = Detail::decode_idpak_header(
            std::span<const std::byte>(header_raw, kIdpakHeaderBytes), header);
        if (header_status != Detail::IdpakDecodeStatus::Ok)
        {
            return header_status == Detail::IdpakDecodeStatus::UnsupportedVersion
                ? AssetError::UnsupportedVersion
                : AssetError::InvalidData;
        }

        if (header.entry_count == 0 || header.entry_count > kIdpakMaxEntries)
        {
            return AssetError::InvalidData;
        }
        const std::uint64_t table_bytes =
            static_cast<std::uint64_t>(header.entry_count) * static_cast<std::uint64_t>(kIdpakEntryBytes);
        if (header.index_offset < kIdpakHeaderBytes || header.index_bytes < table_bytes)
        {
            return AssetError::InvalidData;
        }
        std::uint64_t index_end = 0;
        if (add_overflow_u64(header.index_offset, header.index_bytes, index_end) || index_end > file_bytes)
        {
            return AssetError::InvalidData;
        }
        if (header.data_offset < index_end || header.data_offset > file_bytes)
        {
            return AssetError::InvalidData;
        }
        if (header.index_bytes > static_cast<std::uint64_t>(index_budget))
        {
            return AssetError::OutOfBudget;
        }

        const std::size_t index_size = static_cast<std::size_t>(header.index_bytes);
        raw_impl->index_bytes = new (std::nothrow) std::byte[index_size];
        if (raw_impl->index_bytes == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        raw_impl->index_size = index_size;

        const AssetError index_error = Detail::read_package_bytes(raw_impl, header.index_offset,
            std::span<std::byte>(raw_impl->index_bytes, index_size));
        if (index_error != AssetError::None)
        {
            return index_error;
        }
        const std::uint32_t index_crc = idas_crc32(raw_impl->index_bytes, index_size);
        if (index_crc != header.index_checksum)
        {
            return AssetError::InvalidData;
        }

        raw_impl->entries = new (std::nothrow) AssetPackageEntry[header.entry_count];
        if (raw_impl->entries == nullptr)
        {
            raw_impl->entries = nullptr;
            return AssetError::OutOfBudget;
        }
        raw_impl->entry_count = header.entry_count;

        const std::size_t string_table_offset = static_cast<std::size_t>(table_bytes);
        const std::size_t string_table_size = index_size - string_table_offset;
        for (std::uint32_t index = 0; index < header.entry_count; ++index)
        {
            const std::span<const std::byte> raw_entry(
                raw_impl->index_bytes + static_cast<std::size_t>(index) * kIdpakEntryBytes, kIdpakEntryBytes);
            Detail::IdpakEntry parsed{};
            if (Detail::decode_idpak_entry(raw_entry, parsed) != Detail::IdpakDecodeStatus::Ok)
            {
                return AssetError::InvalidData;
            }
            if (parsed.compression != kIdpakCompressionNone)
            {
                return parsed.compression == kIdpakCompressionZstd
                    ? AssetError::UnsupportedOperation
                    : AssetError::InvalidData;
            }
            if (parsed.decoded_bytes != parsed.stored_bytes)
            {
                return AssetError::InvalidData;
            }
            if ((parsed.flags & ~static_cast<std::uint16_t>(kIdpakEntryFlagRequired)) != 0)
            {
                return AssetError::InvalidData;
            }
            if (!is_valid_payload_alignment(static_cast<std::size_t>(parsed.alignment)))
            {
                return AssetError::InvalidData;
            }
            if (parsed.path_length == 0 || parsed.path_length > kAssetRelativePathMaxBytes)
            {
                return AssetError::InvalidData;
            }
            const std::uint64_t path_begin = static_cast<std::uint64_t>(parsed.path_offset);
            if (path_begin > static_cast<std::uint64_t>(string_table_size)
                || static_cast<std::uint64_t>(parsed.path_length) > static_cast<std::uint64_t>(string_table_size) - path_begin)
            {
                return AssetError::InvalidData;
            }
            const char* const path_text = reinterpret_cast<const char*>(
                raw_impl->index_bytes + string_table_offset + static_cast<std::size_t>(path_begin));
            const std::string_view path(path_text, parsed.path_length);
            if (!is_valid_asset_relative_path(path))
            {
                return AssetError::InvalidData;
            }
            if (index > 0)
            {
                const AssetPackageEntry& previous_entry = raw_impl->entries[index - 1];
                if (Detail::idpak_compare_paths(previous_entry.path.data(), previous_entry.path.size(),
                        path_text, parsed.path_length) >= 0)
                {
                    return AssetError::InvalidData;     // 未按路径严格升序（含重复路径）
                }
            }
            if (parsed.data_offset < header.data_offset || parsed.data_offset > file_bytes)
            {
                return AssetError::InvalidData;
            }
            std::uint64_t data_end = 0;
            if (add_overflow_u64(parsed.data_offset, parsed.stored_bytes, data_end) || data_end > file_bytes)
            {
                return AssetError::InvalidData;
            }
            if (parsed.data_offset % static_cast<std::uint64_t>(parsed.alignment) != 0)
            {
                return AssetError::InvalidData;
            }

            AssetPackageEntry& target = raw_impl->entries[index];
            target.path = path;
            target.asset_id = parsed.asset_id;
            target.data_offset = parsed.data_offset;
            target.stored_bytes = parsed.stored_bytes;
            target.checksum = parsed.checksum;
            target.alignment = parsed.alignment;
            target.is_required = (parsed.flags & kIdpakEntryFlagRequired) != 0;
        }

        ArrayGuard<OffsetRange> overlap_check{ new (std::nothrow) OffsetRange[header.entry_count] };
        if (overlap_check.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        for (std::uint32_t index = 0; index < header.entry_count; ++index)
        {
            const AssetPackageEntry& entry = raw_impl->entries[index];
            overlap_check.pointer[index].begin = entry.data_offset;
            overlap_check.pointer[index].end = entry.data_offset + entry.stored_bytes;
        }
        std::sort(overlap_check.pointer, overlap_check.pointer + header.entry_count,
            [](const OffsetRange& lhs, const OffsetRange& rhs) noexcept
            {
                if (lhs.begin != rhs.begin)
                {
                    return lhs.begin < rhs.begin;
                }
                return lhs.end < rhs.end;
            });
        for (std::uint32_t index = 1; index < header.entry_count; ++index)
        {
            if (overlap_check.pointer[index - 1].end > overlap_check.pointer[index].begin)
            {
                return AssetError::InvalidData;     // 条目区间互相重叠
            }
        }

        return AssetPackage(guard.release());
    }

    std::uint64_t AssetPackage::package_bytes() const noexcept
    {
        if (m_impl == nullptr)
        {
            return 0;
        }
        return static_cast<const Detail::PackageImpl*>(m_impl)->package_bytes;
    }

    bool AssetPackage::is_open() const noexcept
    {
        return m_impl != nullptr;
    }

    std::size_t AssetPackage::entry_count() const noexcept
    {
        if (m_impl == nullptr)
        {
            return 0;
        }
        return static_cast<const Detail::PackageImpl*>(m_impl)->entry_count;
    }

    std::span<const AssetPackageEntry> AssetPackage::entries() const noexcept
    {
        if (m_impl == nullptr)
        {
            return {};
        }
        const Detail::PackageImpl* const impl = static_cast<const Detail::PackageImpl*>(m_impl);
        if (impl->entries == nullptr || impl->entry_count == 0)
        {
            return {};
        }
        return std::span<const AssetPackageEntry>(impl->entries, impl->entry_count);
    }

    const AssetPackageEntry* AssetPackage::find(std::string_view path) const noexcept
    {
        if (m_impl == nullptr)
        {
            return nullptr;
        }
        const Detail::PackageImpl* const impl = static_cast<const Detail::PackageImpl*>(m_impl);
        if (impl->entries == nullptr || impl->entry_count == 0)
        {
            return nullptr;
        }

        std::size_t low = 0;
        std::size_t high = impl->entry_count;
        while (low < high)
        {
            const std::size_t middle = low + (high - low) / 2;
            const std::string_view candidate = impl->entries[middle].path;
            const int order = Detail::idpak_compare_paths(candidate.data(), candidate.size(), path.data(), path.size());
            if (order == 0)
            {
                return &impl->entries[middle];
            }
            if (order < 0)
            {
                low = middle + 1;
            }
            else
            {
                high = middle;
            }
        }
        return nullptr;
    }

    Result<AssetSource> AssetPackage::open_source(std::string_view path) const noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        const AssetPackageEntry* const entry = find(path);
        if (entry == nullptr)
        {
            return AssetError::IoError;
        }

        Detail::PackageImpl* const impl = static_cast<Detail::PackageImpl*>(m_impl);
        Detail::SourceNode* const node = Detail::create_range_node(impl, entry->data_offset, entry->stored_bytes);
        if (node == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        return Detail::SourceAccess::wrap(node);
    }

    Result<std::size_t> AssetPackage::read_at(std::string_view path, std::uint64_t offset,
        std::span<std::byte> out) const noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::IoError;
        }
        const AssetPackageEntry* const entry = find(path);
        if (entry == nullptr)
        {
            return AssetError::IoError;
        }
        if (offset > entry->stored_bytes || static_cast<std::uint64_t>(out.size()) > entry->stored_bytes - offset)
        {
            return AssetError::InvalidData;
        }
        if (out.empty())
        {
            return std::size_t{ 0 };
        }
        if (out.data() == nullptr)
        {
            return AssetError::InvalidData;
        }

        Detail::PackageImpl* const impl = static_cast<Detail::PackageImpl*>(m_impl);
        const AssetError error = Detail::read_package_bytes(impl, entry->data_offset + offset, out);
        if (error != AssetError::None)
        {
            return error;
        }
        return out.size();
    }

    Result<void> AssetPackage::verify(std::string_view path, std::size_t chunk_bytes) const noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::IoError;
        }
        const AssetPackageEntry* const entry = find(path);
        if (entry == nullptr)
        {
            return AssetError::IoError;
        }

        std::size_t chunk = chunk_bytes == 0 ? kIdpakVerifyChunkBytes : chunk_bytes;
        if (chunk > kIdpakMaxVerifyChunkBytes)
        {
            chunk = kIdpakMaxVerifyChunkBytes;
        }

        Detail::PackageImpl* const impl = static_cast<Detail::PackageImpl*>(m_impl);
        ArrayGuard<std::byte> buffer{ new (std::nothrow) std::byte[chunk] };
        if (buffer.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }

        std::uint32_t crc_state = 0xFFFFFFFFu;
        std::uint64_t consumed = 0;
        while (consumed < entry->stored_bytes)
        {
            const std::uint64_t remaining = entry->stored_bytes - consumed;
            const std::size_t want = remaining < static_cast<std::uint64_t>(chunk)
                ? static_cast<std::size_t>(remaining)
                : chunk;
            const AssetError read_error = Detail::read_package_bytes(impl, entry->data_offset + consumed,
                std::span<std::byte>(buffer.pointer, want));
            if (read_error != AssetError::None)
            {
                return read_error;
            }
            crc_state = crc32_update(crc_state, buffer.pointer, want);
            consumed += static_cast<std::uint64_t>(want);
        }

        const std::uint32_t actual = ~crc_state;
        if (actual != entry->checksum)
        {
            return AssetError::InvalidData;
        }
        return Result<void>::success();
    }

    void AssetPackage::close() noexcept
    {
        if (m_impl != nullptr)
        {
            Detail::PackageImpl* const impl = static_cast<Detail::PackageImpl*>(m_impl);
            m_impl = nullptr;
            Detail::release_package(impl);
        }
    }

    Result<void> write_package_file(std::string_view absolute_path,
        std::span<const AssetPackageWriteEntry> entries) noexcept
    {
        if (!Storage::is_valid_write_path(absolute_path))
        {
            return AssetError::InvalidData;
        }
        if (entries.empty() || entries.size() > kIdpakMaxEntries)
        {
            return AssetError::InvalidData;
        }

        const std::size_t count = entries.size();
        ArrayGuard<WriteOrderEntry> order{ new (std::nothrow) WriteOrderEntry[count] };
        if (order.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        for (std::size_t index = 0; index < count; ++index)
        {
            const AssetPackageWriteEntry& entry = entries[index];
            const std::size_t path_length = text_length_bounded(entry.path, sizeof(entry.path));
            if (path_length == 0 || path_length >= sizeof(entry.path))
            {
                return AssetError::InvalidData;     // 空路径或缺少结尾 NUL
            }
            const std::string_view path(entry.path, path_length);
            if (!is_valid_asset_relative_path(path))
            {
                return AssetError::InvalidData;
            }
            if (!is_valid_payload_alignment(static_cast<std::size_t>(entry.alignment)))
            {
                return AssetError::InvalidData;
            }
            if (entry.size > 0 && entry.bytes == nullptr)
            {
                return AssetError::InvalidData;
            }
            if (entry.size > static_cast<std::uint64_t>(static_cast<std::size_t>(-1)))
            {
                return AssetError::InvalidData;
            }
            order.pointer[index].text = entry.path;
            order.pointer[index].length = static_cast<std::uint32_t>(path_length);
            order.pointer[index].index = index;
        }

        std::sort(order.pointer, order.pointer + count,
            [](const WriteOrderEntry& lhs, const WriteOrderEntry& rhs) noexcept
            {
                return Detail::idpak_compare_paths(lhs.text, lhs.length, rhs.text, rhs.length) < 0;
            });
        for (std::size_t index = 1; index < count; ++index)
        {
            if (Detail::idpak_compare_paths(order.pointer[index - 1].text, order.pointer[index - 1].length,
                    order.pointer[index].text, order.pointer[index].length) == 0)
            {
                return AssetError::InvalidData;     // 重复路径
            }
        }

        // 索引区：头 48 字节 | 条目表 count*64 | 字符串表（按路径升序拼接）
        std::uint64_t string_bytes = 0;
        for (std::size_t index = 0; index < count; ++index)
        {
            std::uint64_t next = 0;
            if (add_overflow_u64(string_bytes, order.pointer[index].length, next))
            {
                return AssetError::InvalidData;
            }
            string_bytes = next;
        }
        const std::uint64_t table_bytes = static_cast<std::uint64_t>(count) * kIdpakEntryBytes;
        std::uint64_t index_bytes = 0;
        if (add_overflow_u64(table_bytes, string_bytes, index_bytes))
        {
            return AssetError::InvalidData;
        }
        std::uint64_t index_end = 0;
        if (add_overflow_u64(kIdpakHeaderBytes, index_bytes, index_end))
        {
            return AssetError::InvalidData;
        }
        std::uint64_t data_cursor = 0;
        if (!align_up_u64(index_end, kIdpakDataStartAlignment, data_cursor))
        {
            return AssetError::InvalidData;
        }
        const std::uint64_t data_region_offset = data_cursor;

        ArrayGuard<std::uint64_t> data_offsets{ new (std::nothrow) std::uint64_t[count] };
        if (data_offsets.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        for (std::size_t index = 0; index < count; ++index)
        {
            const AssetPackageWriteEntry& entry = entries[order.pointer[index].index];
            std::uint64_t aligned = 0;
            if (!align_up_u64(data_cursor, static_cast<std::uint64_t>(entry.alignment), aligned))
            {
                return AssetError::InvalidData;
            }
            std::uint64_t next = 0;
            if (add_overflow_u64(aligned, entry.size, next))
            {
                return AssetError::InvalidData;
            }
            data_offsets.pointer[index] = aligned;
            data_cursor = next;
        }
        const std::uint64_t total_bytes = data_cursor;
        if (total_bytes > static_cast<std::uint64_t>(static_cast<std::size_t>(-1)))
        {
            return AssetError::OutOfBudget;
        }

        ArrayGuard<std::byte> file_bytes{ new (std::nothrow) std::byte[static_cast<std::size_t>(total_bytes)] };
        if (file_bytes.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        std::memset(file_bytes.pointer, 0, static_cast<std::size_t>(total_bytes));

        std::uint64_t string_cursor = 0;
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::size_t source_index = order.pointer[index].index;
            const AssetPackageWriteEntry& entry = entries[source_index];

            Detail::IdpakEntry encoded{};
            encoded.path_offset = static_cast<std::uint32_t>(string_cursor);
            encoded.path_length = order.pointer[index].length;
            encoded.data_offset = data_offsets.pointer[index];
            encoded.stored_bytes = entry.size;
            encoded.decoded_bytes = entry.size;
            encoded.checksum = entry.size == 0
                ? 0u
                : idas_crc32(entry.bytes, static_cast<std::size_t>(entry.size));
            encoded.compression = kIdpakCompressionNone;
            encoded.flags = entry.is_required ? kIdpakEntryFlagRequired : static_cast<std::uint16_t>(0);
            encoded.alignment = entry.alignment;
            encoded.reserved = 0;
            encoded.asset_id = entry.asset_id;
            encoded.reserved2 = 0;
            Detail::encode_idpak_entry(encoded,
                file_bytes.pointer + kIdpakHeaderBytes + index * kIdpakEntryBytes);

            std::memcpy(file_bytes.pointer + kIdpakHeaderBytes + static_cast<std::size_t>(table_bytes)
                + static_cast<std::size_t>(string_cursor), entry.path, order.pointer[index].length);
            string_cursor += order.pointer[index].length;

            if (entry.size > 0)
            {
                std::memcpy(file_bytes.pointer + static_cast<std::size_t>(data_offsets.pointer[index]),
                    entry.bytes, static_cast<std::size_t>(entry.size));
            }
        }

        Detail::IdpakHeader header{};
        header.index_version = kIdpakIndexVersion;
        header.header_bytes = static_cast<std::uint16_t>(kIdpakHeaderBytes);
        header.flags = 0;
        header.entry_count = static_cast<std::uint32_t>(count);
        header.index_offset = kIdpakHeaderBytes;
        header.index_bytes = index_bytes;
        header.data_offset = data_region_offset;
        header.index_checksum = idas_crc32(file_bytes.pointer + kIdpakHeaderBytes,
            static_cast<std::size_t>(index_bytes));
        header.reserved = 0;
        Detail::encode_idpak_header(header, file_bytes.pointer);

        const Storage::FileWriteStatus status = Storage::write_file_atomic(absolute_path,
            ByteView{ file_bytes.pointer, static_cast<std::size_t>(total_bytes) });
        if (status == Storage::FileWriteStatus::Ok)
        {
            return Result<void>::success();
        }
        return status == Storage::FileWriteStatus::InvalidPath ? AssetError::InvalidData : AssetError::IoError;
    }
} // namespace ID::Asset
