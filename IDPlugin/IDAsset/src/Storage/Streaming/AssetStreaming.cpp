#include "IDAsset/Storage/AssetStreaming.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "IDAsset/Storage/AssetFormat.hpp"
#include "IDAssetLifeCycle.hpp"
#include "Storage/Idas.hpp"
#include "Storage/Streaming/StreamingImpl.hpp"

/**
 *  IDAsset 内部：分块流送快照实现（打开校验、按需 pin、预算回收、基础/完整驻留与更新入口）。
 *
 *  不变量：
 *  1. 打开只读取头与块表（有界读取），结构校验规则与 `decode_idas_default_file` 一致，但不读取块体；
 *  2. 每个块按需读取自身区间并核对 CRC-32/ISO-HDLC；CRC 不符不进入缓存；
 *  3. 驻留字节不超过预算；回收只选没有活动租约的块，按最近使用序号最旧优先；
 *  4. 基础就绪只要求头、块表与 META 块校验通过并解析 META JSON；完整驻留要求全部块当前驻留；
 *  5. 所有分配走 `new (std::nothrow)`，失败返回 OutOfBudget。
 */

namespace ID::Asset
{
    namespace
    {
        inline constexpr std::uint32_t kInvalidChunkIndex = 0xFFFFFFFFu;

        std::uint16_t read_u16_le(const std::byte* source) noexcept
        {
            return static_cast<std::uint16_t>(static_cast<std::uint32_t>(std::to_integer<unsigned>(source[0]))
                | (static_cast<std::uint32_t>(std::to_integer<unsigned>(source[1])) << 8));
        }

        std::uint32_t read_u32_le(const std::byte* source) noexcept
        {
            return static_cast<std::uint32_t>(std::to_integer<unsigned>(source[0]))
                | (static_cast<std::uint32_t>(std::to_integer<unsigned>(source[1])) << 8)
                | (static_cast<std::uint32_t>(std::to_integer<unsigned>(source[2])) << 16)
                | (static_cast<std::uint32_t>(std::to_integer<unsigned>(source[3])) << 24);
        }

        std::uint64_t read_u64_le(const std::byte* source) noexcept
        {
            std::uint64_t value = 0;
            for (std::uint32_t index = 0; index < 8; ++index)
            {
                value |= static_cast<std::uint64_t>(std::to_integer<unsigned>(source[index])) << (index * 8u);
            }
            return value;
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

        void assign_text(std::string_view text, char* destination, std::size_t capacity) noexcept
        {
            if (destination == nullptr || capacity == 0)
            {
                return;
            }
            std::size_t length = text.size();
            if (length >= capacity)
            {
                length = capacity - 1;
            }
            if (length > 0)
            {
                std::memcpy(destination, text.data(), length);
            }
            destination[length] = '\0';
        }

        bool all_chunks_resident(const Detail::StreamingImpl& impl) noexcept
        {
            if (impl.cache == nullptr || impl.chunk_count == 0)
            {
                return false;
            }
            for (std::uint32_t index = 0; index < impl.chunk_count; ++index)
            {
                if (!impl.cache[index].is_resident.load(std::memory_order_relaxed))
                {
                    return false;
                }
            }
            return true;
        }

        // 在预算内腾出 need 字节空间：按最近使用序号回收无活动租约的块；不足返回 false
        bool ensure_budget_for(Detail::StreamingImpl& impl, std::size_t need) noexcept
        {
            if (need > impl.budget_bytes)
            {
                return false;
            }
            while (impl.pinned_bytes > impl.budget_bytes - need)
            {
                std::uint32_t victim = kInvalidChunkIndex;
                std::uint64_t oldest = 0;
                for (std::uint32_t index = 0; index < impl.chunk_count; ++index)
                {
                    Detail::StreamingCacheEntry& entry = impl.cache[index];
                    if (!entry.is_resident.load(std::memory_order_relaxed))
                    {
                        continue;
                    }
                    if (entry.lease_count.load(std::memory_order_relaxed) != 0)
                    {
                        continue;
                    }
                    const std::uint64_t used = entry.last_use.load(std::memory_order_relaxed);
                    if (victim == kInvalidChunkIndex || used < oldest)
                    {
                        victim = index;
                        oldest = used;
                    }
                }
                if (victim == kInvalidChunkIndex)
                {
                    return false;
                }
                Detail::StreamingCacheEntry& entry = impl.cache[victim];
                delete[] entry.buffer;
                entry.buffer = nullptr;
                entry.is_resident.store(false, std::memory_order_relaxed);
                const std::size_t released = static_cast<std::size_t>(impl.chunks[victim].stored_bytes);
                impl.pinned_bytes = impl.pinned_bytes >= released ? impl.pinned_bytes - released : 0;
                ++impl.evictions;
            }
            return true;
        }

        Detail::StreamingImpl* build_impl(AssetSource&& source, const StreamingOptions& options,
            AssetError& error) noexcept
        {
            error = AssetError::None;
            const std::size_t budget = options.budget_bytes == 0
                ? kStreamingDefaultBudgetBytes : options.budget_bytes;
            const std::size_t container_cap = options.max_container_bytes == 0
                ? kStreamingMaxContainerBytes : options.max_container_bytes;
            const std::uint64_t chunk_cap = options.max_chunk_bytes == 0
                ? kStreamingMaxChunkBytes : options.max_chunk_bytes;
            if (budget > kStreamingMaxBudgetBytes || container_cap > kStreamingMaxContainerBytes
                || chunk_cap > kStreamingMaxChunkBytes || budget == 0 || container_cap == 0)
            {
                error = AssetError::InvalidData;
                return nullptr;
            }
            if (!source.is_open())
            {
                error = AssetError::InvalidData;
                return nullptr;
            }
            const std::uint64_t total_bytes = source.size();
            if (total_bytes > static_cast<std::uint64_t>(container_cap))
            {
                error = AssetError::OutOfBudget;
                return nullptr;
            }
            if (total_bytes < kIdasHeaderBytes)
            {
                error = AssetError::InvalidData;
                return nullptr;
            }

            std::byte header_raw[kIdasHeaderBytes] = {};
            const Result<std::size_t> header_read = source.read_at(0,
                std::span<std::byte>(header_raw, kIdasHeaderBytes));
            if (!header_read)
            {
                error = header_read.error();
                return nullptr;
            }
            for (std::size_t index = 0; index < sizeof(kIdasMagic); ++index)
            {
                if (header_raw[index] != static_cast<std::byte>(kIdasMagic[index]))
                {
                    error = AssetError::InvalidData;
                    return nullptr;
                }
            }
            if (read_u16_le(header_raw + 4) != kIdasContainerVersion)
            {
                error = AssetError::UnsupportedVersion;
                return nullptr;
            }
            if (read_u16_le(header_raw + 6) != kIdasHeaderBytes)
            {
                error = AssetError::InvalidData;
                return nullptr;
            }
            if (read_u32_le(header_raw + 8) != 0)
            {
                error = AssetError::UnsupportedVersion;
                return nullptr;
            }
            const std::uint32_t schema_version = read_u32_le(header_raw + 12);
            if (schema_version != kBuiltinSchemaVersion)
            {
                error = AssetError::UnsupportedVersion;
                return nullptr;
            }
            if (read_u64_le(header_raw + 32) != total_bytes)
            {
                error = AssetError::InvalidData;
                return nullptr;
            }
            const std::uint64_t chunk_table_offset = read_u64_le(header_raw + 40);
            const std::uint32_t chunk_count = read_u32_le(header_raw + 48);
            const std::uint32_t meta_chunk_index = read_u32_le(header_raw + 52);
            if (read_u64_le(header_raw + 56) != 0)
            {
                error = AssetError::InvalidData;
                return nullptr;
            }
            if (chunk_count == 0 || chunk_count > kIdasMaxChunks || meta_chunk_index >= chunk_count)
            {
                error = AssetError::InvalidData;
                return nullptr;
            }
            if (chunk_table_offset < kIdasHeaderBytes || chunk_table_offset > total_bytes)
            {
                error = AssetError::InvalidData;
                return nullptr;
            }
            const std::uint64_t table_bytes
                = static_cast<std::uint64_t>(chunk_count) * static_cast<std::uint64_t>(kIdasChunkEntryBytes);
            if (table_bytes > total_bytes - chunk_table_offset)
            {
                error = AssetError::InvalidData;
                return nullptr;
            }
            const std::uint64_t table_end = chunk_table_offset + table_bytes;

            std::byte table_raw[kIdasMaxChunks * kIdasChunkEntryBytes] = {};
            const Result<std::size_t> table_read = source.read_at(chunk_table_offset,
                std::span<std::byte>(table_raw, static_cast<std::size_t>(table_bytes)));
            if (!table_read)
            {
                error = table_read.error();
                return nullptr;
            }

            Detail::StreamingImpl* const impl = new (std::nothrow) Detail::StreamingImpl{};
            if (impl == nullptr)
            {
                error = AssetError::OutOfBudget;
                return nullptr;
            }
            impl->source = std::move(source);
            impl->container_bytes = total_bytes;
            impl->budget_bytes = budget;
            impl->max_chunk_bytes = chunk_cap;
            impl->chunk_count = chunk_count;
            impl->schema_version = schema_version;
            impl->meta_index = meta_chunk_index;
            impl->desc_index = kInvalidChunkIndex;
            impl->data_index = kInvalidChunkIndex;
            for (std::uint32_t index = 0; index < kAssetIdBytes; ++index)
            {
                impl->header_asset_id.bytes[index]
                    = std::to_integer<std::uint8_t>(header_raw[16 + index]);
            }
            impl->chunks = new (std::nothrow) StreamingChunkDesc[chunk_count];
            impl->cache = new (std::nothrow) Detail::StreamingCacheEntry[chunk_count];
            if (impl->chunks == nullptr || impl->cache == nullptr)
            {
                Detail::release_streaming(impl);
                error = AssetError::OutOfBudget;
                return nullptr;
            }

            const char* failure_text = nullptr;
            for (std::uint32_t index = 0; index < chunk_count; ++index)
            {
                const std::byte* const entry = table_raw + static_cast<std::size_t>(index) * kIdasChunkEntryBytes;
                StreamingChunkDesc desc{};
                desc.kind = read_u32_le(entry + 0);
                desc.flags = read_u16_le(entry + 4);
                desc.compression = read_u16_le(entry + 6);
                desc.offset = read_u64_le(entry + 8);
                desc.stored_bytes = read_u64_le(entry + 16);
                desc.decoded_bytes = read_u64_le(entry + 24);
                desc.alignment = read_u32_le(entry + 32);
                desc.ordinal = read_u32_le(entry + 36);
                desc.checksum = read_u32_le(entry + 40);
                const std::uint32_t reserved = read_u32_le(entry + 44);
                desc.is_required = (desc.flags & kIdasChunkFlagRequired) != 0;

                if (reserved != 0
                    || (desc.flags & static_cast<std::uint16_t>(~kIdasChunkFlagRequired)) != 0
                    || !is_valid_payload_alignment(static_cast<std::size_t>(desc.alignment))
                    || (desc.offset % static_cast<std::uint64_t>(desc.alignment)) != 0
                    || desc.offset < kIdasHeaderBytes || desc.offset > total_bytes)
                {
                    error = AssetError::InvalidData;
                    failure_text = "ID::Asset::AssetStreaming: 块表字段或对齐非法";
                    break;
                }
                if (desc.stored_bytes > total_bytes - desc.offset)
                {
                    error = AssetError::InvalidData;
                    failure_text = "ID::Asset::AssetStreaming: 块区间超出容器长度";
                    break;
                }
                std::uint64_t chunk_end = 0;
                if (add_overflow_u64(desc.offset, desc.stored_bytes, chunk_end))
                {
                    error = AssetError::InvalidData;
                    failure_text = "ID::Asset::AssetStreaming: 块区间加法溢出";
                    break;
                }
                if (desc.stored_bytes > 0 && desc.offset < table_end && chunk_table_offset < chunk_end)
                {
                    error = AssetError::InvalidData;
                    failure_text = "ID::Asset::AssetStreaming: 块区间覆盖块表";
                    break;
                }
                bool conflict = false;
                for (std::uint32_t previous = 0; previous < index; ++previous)
                {
                    const StreamingChunkDesc& earlier = impl->chunks[previous];
                    if (earlier.kind == desc.kind && earlier.ordinal == desc.ordinal)
                    {
                        conflict = true;
                        failure_text = "ID::Asset::AssetStreaming: (kind, ordinal) 重复";
                        break;
                    }
                    if (desc.stored_bytes > 0 && earlier.stored_bytes > 0
                        && desc.offset < earlier.offset + earlier.stored_bytes
                        && earlier.offset < chunk_end)
                    {
                        conflict = true;
                        failure_text = "ID::Asset::AssetStreaming: 块区间互相覆盖";
                        break;
                    }
                }
                if (conflict)
                {
                    error = AssetError::InvalidData;
                    break;
                }

                desc.is_known = desc.kind == kChunkKindMeta || desc.kind == kChunkKindDesc
                    || desc.kind == kChunkKindData;
                if (!desc.is_known)
                {
                    if (desc.is_required)
                    {
                        error = AssetError::UnsupportedVersion;
                        failure_text = "ID::Asset::AssetStreaming: 未知必需块不受支持";
                        break;
                    }
                    impl->chunks[index] = desc;
                    continue;
                }
                if (desc.compression != kIdasCompressionNone)
                {
                    error = AssetError::UnsupportedOperation;
                    failure_text = "ID::Asset::AssetStreaming: 已知块声明压缩（当前不支持）";
                    break;
                }
                if (desc.decoded_bytes != desc.stored_bytes || !desc.is_required || desc.ordinal != 0)
                {
                    error = AssetError::InvalidData;
                    failure_text = "ID::Asset::AssetStreaming: 已知块字段语义非法";
                    break;
                }
                if (desc.kind == kChunkKindMeta && index != meta_chunk_index)
                {
                    error = AssetError::InvalidData;
                    failure_text = "ID::Asset::AssetStreaming: 出现多个 META 块";
                    break;
                }
                if (desc.kind == kChunkKindDesc)
                {
                    if (impl->desc_index != kInvalidChunkIndex)
                    {
                        error = AssetError::InvalidData;
                        failure_text = "ID::Asset::AssetStreaming: 出现多个 DESC 块";
                        break;
                    }
                    impl->desc_index = index;
                }
                if (desc.kind == kChunkKindData)
                {
                    if (impl->data_index != kInvalidChunkIndex)
                    {
                        error = AssetError::InvalidData;
                        failure_text = "ID::Asset::AssetStreaming: 出现多个 DATA 块";
                        break;
                    }
                    impl->data_index = index;
                }
                impl->chunks[index] = desc;
            }
            if (error == AssetError::None)
            {
                const StreamingChunkDesc& meta_desc = impl->chunks[meta_chunk_index];
                if (!meta_desc.is_known || meta_desc.kind != kChunkKindMeta || meta_desc.ordinal != 0
                    || impl->desc_index == kInvalidChunkIndex || impl->data_index == kInvalidChunkIndex)
                {
                    error = AssetError::InvalidData;
                    failure_text = "ID::Asset::AssetStreaming: 缺少必需 META/DESC/DATA 块";
                }
                else if (meta_desc.stored_bytes > kIdasMaxMetaBytes
                    || impl->chunks[impl->desc_index].stored_bytes > kIdasMaxDescBytes)
                {
                    error = AssetError::InvalidData;
                    failure_text = "ID::Asset::AssetStreaming: META 或 DESC 块超过长度上限";
                }
                else
                {
                    for (std::uint32_t index = 0; index < chunk_count; ++index)
                    {
                        if (impl->chunks[index].stored_bytes > chunk_cap
                            || impl->chunks[index].stored_bytes > static_cast<std::uint64_t>(static_cast<std::size_t>(-1)))
                        {
                            error = AssetError::OutOfBudget;
                            failure_text = "ID::Asset::AssetStreaming: 单块字节超过上限";
                            break;
                        }
                    }
                }
            }
            if (error != AssetError::None)
            {
                if (failure_text != nullptr)
                {
                    Detail::set_error_text(failure_text);
                }
                Detail::release_streaming(impl);
                return nullptr;
            }
            return impl;
        }
    } // namespace

    namespace Detail
    {
        void retain_streaming(StreamingImpl* impl) noexcept
        {
            if (impl != nullptr)
            {
                (void)impl->ref_count.fetch_add(1, std::memory_order_relaxed);
            }
        }

        void release_streaming(StreamingImpl* impl) noexcept
        {
            if (impl == nullptr)
            {
                return;
            }
            if (impl->ref_count.fetch_sub(1, std::memory_order_acq_rel) != 1)
            {
                return;
            }
            if (impl->cache != nullptr)
            {
                for (std::uint32_t index = 0; index < impl->chunk_count; ++index)
                {
                    delete[] impl->cache[index].buffer;
                    impl->cache[index].buffer = nullptr;
                }
            }
            delete[] impl->chunks;
            impl->chunks = nullptr;
            delete[] impl->cache;
            impl->cache = nullptr;
            impl->source.close();
            delete impl;
        }

        StreamingImpl* create_streaming_impl(AssetSource&& source, const StreamingOptions& options,
            AssetError& error) noexcept
        {
            return build_impl(std::move(source), options, error);
        }
    } // namespace Detail

    AssetStreaming::~AssetStreaming() noexcept
    {
        close();
    }

    AssetStreaming::AssetStreaming(AssetStreaming&& other) noexcept
        : m_impl(other.m_impl)
    {
        other.m_impl = nullptr;
    }

    AssetStreaming& AssetStreaming::operator=(AssetStreaming&& other) noexcept
    {
        if (this != &other)
        {
            close();
            m_impl = other.m_impl;
            other.m_impl = nullptr;
        }
        return *this;
    }

    Result<AssetStreaming> AssetStreaming::open_file(std::string_view absolute_path,
        const StreamingOptions& options) noexcept
    {
        const std::size_t container_cap = options.max_container_bytes == 0
            ? kStreamingMaxContainerBytes : options.max_container_bytes;
        if (options.budget_bytes > kStreamingMaxBudgetBytes
            || options.max_container_bytes > kStreamingMaxContainerBytes
            || options.max_chunk_bytes > kStreamingMaxChunkBytes || container_cap == 0)
        {
            return AssetError::InvalidData;
        }
        Result<AssetSource> opened = AssetSource::open_file(absolute_path, container_cap);
        if (!opened)
        {
            return opened.error();
        }
        return open_source(std::move(opened).value(), options);
    }

    Result<AssetStreaming> AssetStreaming::open_package_entry(const AssetPackage& package,
        std::string_view path, const StreamingOptions& options) noexcept
    {
        if (options.budget_bytes > kStreamingMaxBudgetBytes
            || options.max_container_bytes > kStreamingMaxContainerBytes
            || options.max_chunk_bytes > kStreamingMaxChunkBytes)
        {
            return AssetError::InvalidData;
        }
        Result<AssetSource> opened = package.open_source(path);
        if (!opened)
        {
            return opened.error();
        }
        return open_source(std::move(opened).value(), options);
    }

    Result<AssetStreaming> AssetStreaming::open_source(AssetSource source, const StreamingOptions& options) noexcept
    {
        AssetError error = AssetError::None;
        Detail::StreamingImpl* const impl = Detail::create_streaming_impl(std::move(source), options, error);
        if (impl == nullptr)
        {
            return error;
        }
        return AssetStreaming(impl);
    }

    bool AssetStreaming::is_open() const noexcept
    {
        return m_impl != nullptr;
    }

    std::uint64_t AssetStreaming::container_bytes() const noexcept
    {
        if (m_impl == nullptr)
        {
            return 0;
        }
        return static_cast<const Detail::StreamingImpl*>(m_impl)->container_bytes;
    }

    std::size_t AssetStreaming::chunk_count() const noexcept
    {
        if (m_impl == nullptr)
        {
            return 0;
        }
        return static_cast<const Detail::StreamingImpl*>(m_impl)->chunk_count;
    }

    std::span<const StreamingChunkDesc> AssetStreaming::chunks() const noexcept
    {
        if (m_impl == nullptr)
        {
            return {};
        }
        const Detail::StreamingImpl* const impl = static_cast<const Detail::StreamingImpl*>(m_impl);
        if (impl->chunks == nullptr || impl->chunk_count == 0)
        {
            return {};
        }
        return std::span<const StreamingChunkDesc>(impl->chunks, impl->chunk_count);
    }

    const StreamingChunkDesc* AssetStreaming::find_chunk(std::uint32_t kind, std::uint32_t ordinal) const noexcept
    {
        if (m_impl == nullptr)
        {
            return nullptr;
        }
        const Detail::StreamingImpl* const impl = static_cast<const Detail::StreamingImpl*>(m_impl);
        for (std::uint32_t index = 0; index < impl->chunk_count; ++index)
        {
            if (impl->chunks[index].kind == kind && impl->chunks[index].ordinal == ordinal)
            {
                return &impl->chunks[index];
            }
        }
        return nullptr;
    }

    Result<void> AssetStreaming::ensure_base() noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        Detail::StreamingImpl& impl = *static_cast<Detail::StreamingImpl*>(m_impl);
        if (impl.base_ready)
        {
            return Result<void>::success();
        }
        Result<AssetChunkLease> pinned = pin_chunk(impl.meta_index);
        if (!pinned)
        {
            return pinned.error();
        }
        AssetChunkLease lease = std::move(pinned).value();
        const std::span<const std::byte> bytes = lease.bytes();

        Detail::MetaRecord meta{};
        const AssetError parse_error = Detail::parse_meta_json(ByteView{ bytes.data(), bytes.size() }, meta);
        if (parse_error != AssetError::None)
        {
            Detail::set_error_text("ID::Asset::AssetStreaming::ensure_base: META 块 JSON 非法");
            return parse_error;
        }
        StreamingBaseInfo info{};
        info.asset_id = impl.header_asset_id;
        info.schema_version = impl.schema_version;
        info.revision = meta.revision;
        assign_text(Detail::meta_text(meta.type_key), info.type_key, sizeof(info.type_key));
        assign_text(Detail::meta_text(meta.format_key), info.format_key, sizeof(info.format_key));
        assign_text(Detail::meta_text(meta.layout_key), info.layout_key, sizeof(info.layout_key));
        assign_text(Detail::meta_text(meta.variant), info.variant, sizeof(info.variant));
        impl.base_info = info;
        impl.base_ready = true;
        return Result<void>::success();
    }

    bool AssetStreaming::is_base_ready() const noexcept
    {
        if (m_impl == nullptr)
        {
            return false;
        }
        return static_cast<const Detail::StreamingImpl*>(m_impl)->base_ready;
    }

    bool AssetStreaming::is_fully_resident() const noexcept
    {
        if (m_impl == nullptr)
        {
            return false;
        }
        return all_chunks_resident(*static_cast<const Detail::StreamingImpl*>(m_impl));
    }

    Result<StreamingBaseInfo> AssetStreaming::base_info() const noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        const Detail::StreamingImpl& impl = *static_cast<const Detail::StreamingImpl*>(m_impl);
        if (!impl.base_ready)
        {
            return AssetError::NotReady;
        }
        return impl.base_info;
    }

    Result<AssetChunkLease> AssetStreaming::pin_impl(std::uint32_t chunk_index, std::uint64_t offset,
        std::size_t size) noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        Detail::StreamingImpl& impl = *static_cast<Detail::StreamingImpl*>(m_impl);
        if (chunk_index >= impl.chunk_count)
        {
            return AssetError::InvalidData;
        }
        const StreamingChunkDesc& desc = impl.chunks[chunk_index];
        if (offset > desc.decoded_bytes
            || static_cast<std::uint64_t>(size) > desc.decoded_bytes - offset)
        {
            return AssetError::InvalidData;
        }
        if (desc.compression != kIdasCompressionNone || desc.stored_bytes != desc.decoded_bytes)
        {
            Detail::set_error_text("ID::Asset::AssetStreaming: 该块不是 v1 零压缩体，无法按原样 pin");
            return AssetError::UnsupportedOperation;
        }
        if (desc.stored_bytes > static_cast<std::uint64_t>(static_cast<std::size_t>(-1)))
        {
            return AssetError::OutOfBudget;
        }
        const std::size_t chunk_bytes = static_cast<std::size_t>(desc.stored_bytes);
        if (desc.stored_bytes > impl.max_chunk_bytes)
        {
            return AssetError::OutOfBudget;
        }

        Detail::StreamingCacheEntry& entry = impl.cache[chunk_index];
        if (!entry.is_resident.load(std::memory_order_relaxed))
        {
            if (!ensure_budget_for(impl, chunk_bytes))
            {
                return AssetError::OutOfBudget;
            }
            std::byte* buffer = nullptr;
            if (chunk_bytes > 0)
            {
                buffer = new (std::nothrow) std::byte[chunk_bytes];
                if (buffer == nullptr)
                {
                    return AssetError::OutOfBudget;
                }
                const Result<std::size_t> read = impl.source.read_at(desc.offset,
                    std::span<std::byte>(buffer, chunk_bytes));
                if (!read)
                {
                    delete[] buffer;
                    return read.error();
                }
            }
            if (idas_crc32(buffer, chunk_bytes) != desc.checksum)
            {
                delete[] buffer;
                ++impl.verify_failures;
                Detail::set_error_text("ID::Asset::AssetStreaming: 块存储字节 CRC-32 校验失败");
                return AssetError::InvalidData;
            }
            entry.buffer = buffer;
            entry.lease_count.store(0, std::memory_order_relaxed);
            entry.is_resident.store(true, std::memory_order_relaxed);
            impl.pinned_bytes += chunk_bytes;
            impl.verified_bytes += chunk_bytes;
            ++impl.misses;
        }
        else
        {
            ++impl.hits;
        }
        ++impl.tick;
        entry.last_use.store(impl.tick, std::memory_order_relaxed);
        entry.lease_count.fetch_add(1, std::memory_order_relaxed);
        Detail::retain_streaming(&impl);
        return AssetChunkLease(&impl, entry.buffer, chunk_index, offset, size, desc);
    }

    Result<AssetChunkLease> AssetStreaming::pin_chunk(std::uint32_t chunk_index) noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        const Detail::StreamingImpl& impl = *static_cast<const Detail::StreamingImpl*>(m_impl);
        if (chunk_index >= impl.chunk_count)
        {
            return AssetError::InvalidData;
        }
        const StreamingChunkDesc& desc = impl.chunks[chunk_index];
        if (desc.decoded_bytes > static_cast<std::uint64_t>(static_cast<std::size_t>(-1)))
        {
            return AssetError::OutOfBudget;
        }
        return pin_impl(chunk_index, 0, static_cast<std::size_t>(desc.decoded_bytes));
    }

    Result<AssetChunkLease> AssetStreaming::pin_chunk(std::uint32_t kind, std::uint32_t ordinal) noexcept
    {
        const StreamingChunkDesc* const desc = find_chunk(kind, ordinal);
        if (desc == nullptr)
        {
            return AssetError::InvalidData;
        }
        return pin_chunk(static_cast<std::uint32_t>(desc - chunks().data()));
    }

    Result<AssetChunkLease> AssetStreaming::pin_range(std::uint32_t chunk_index, std::uint64_t offset,
        std::size_t size) noexcept
    {
        return pin_impl(chunk_index, offset, size);
    }

    Result<std::size_t> AssetStreaming::read_range(std::uint32_t chunk_index, std::uint64_t offset,
        std::span<std::byte> out) noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        const Detail::StreamingImpl& impl = *static_cast<const Detail::StreamingImpl*>(m_impl);
        if (chunk_index >= impl.chunk_count)
        {
            return AssetError::InvalidData;
        }
        const StreamingChunkDesc& desc = impl.chunks[chunk_index];
        if (offset > desc.decoded_bytes
            || static_cast<std::uint64_t>(out.size()) > desc.decoded_bytes - offset)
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
        Result<AssetChunkLease> pinned = pin_impl(chunk_index, offset, out.size());
        if (!pinned)
        {
            return pinned.error();
        }
        AssetChunkLease lease = std::move(pinned).value();
        const std::span<const std::byte> bytes = lease.bytes();
        if (bytes.size() != out.size())
        {
            return AssetError::InvalidData;
        }
        std::memcpy(out.data(), bytes.data(), out.size());
        return out.size();
    }

    Result<StreamingUpdateResult> AssetStreaming::update(std::size_t max_chunks) noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        Detail::StreamingImpl& impl = *static_cast<Detail::StreamingImpl*>(m_impl);
        std::uint32_t order[kIdasMaxChunks] = {};
        std::uint32_t order_count = 0;
        order[order_count] = impl.meta_index;
        ++order_count;
        if (impl.desc_index != impl.meta_index)
        {
            order[order_count] = impl.desc_index;
            ++order_count;
        }
        for (std::uint32_t index = 0; index < impl.chunk_count; ++index)
        {
            if (index == impl.meta_index || index == impl.desc_index || !impl.chunks[index].is_known)
            {
                continue;
            }
            order[order_count] = index;
            ++order_count;
        }
        for (std::uint32_t index = 0; index < impl.chunk_count; ++index)
        {
            const StreamingChunkDesc& desc = impl.chunks[index];
            if (index == impl.meta_index || index == impl.desc_index || desc.is_known)
            {
                continue;
            }
            if (desc.compression != kIdasCompressionNone || desc.stored_bytes != desc.decoded_bytes)
            {
                continue;       // 未知可选块无法按 v1 零压缩体读取，跳过预取
            }
            order[order_count] = index;
            ++order_count;
        }

        StreamingUpdateResult result{};
        for (std::uint32_t cursor = 0; cursor < order_count; ++cursor)
        {
            if (max_chunks != 0 && result.pinned_now >= max_chunks)
            {
                break;
            }
            const std::uint32_t chunk_index = order[cursor];
            if (impl.cache[chunk_index].is_resident.load(std::memory_order_relaxed))
            {
                continue;
            }
            const StreamingChunkDesc& desc = impl.chunks[chunk_index];
            if (desc.decoded_bytes > static_cast<std::uint64_t>(static_cast<std::size_t>(-1)))
            {
                ++result.skipped_for_budget;
                continue;
            }
            Result<AssetChunkLease> pinned = pin_impl(chunk_index, 0,
                static_cast<std::size_t>(desc.decoded_bytes));
            if (!pinned)
            {
                if (pinned.error() == AssetError::OutOfBudget)
                {
                    ++result.skipped_for_budget;
                    continue;
                }
                return pinned.error();
            }
            pinned.value().reset();
            ++result.pinned_now;
        }
        result.is_base_ready = impl.base_ready;
        result.is_fully_resident = all_chunks_resident(impl);
        return result;
    }

    StreamingStats AssetStreaming::stats() const noexcept
    {
        StreamingStats result{};
        if (m_impl == nullptr)
        {
            return result;
        }
        const Detail::StreamingImpl& impl = *static_cast<const Detail::StreamingImpl*>(m_impl);
        result.budget_bytes = impl.budget_bytes;
        for (std::uint32_t index = 0; index < impl.chunk_count; ++index)
        {
            if (impl.cache[index].is_resident.load(std::memory_order_relaxed))
            {
                ++result.pinned_chunks;
                result.pinned_bytes += static_cast<std::size_t>(impl.chunks[index].stored_bytes);
            }
        }
        result.verified_bytes = impl.verified_bytes;
        result.hits = impl.hits;
        result.misses = impl.misses;
        result.evictions = impl.evictions;
        result.verify_failures = impl.verify_failures;
        return result;
    }

    void AssetStreaming::close() noexcept
    {
        if (m_impl != nullptr)
        {
            Detail::StreamingImpl* const impl = static_cast<Detail::StreamingImpl*>(m_impl);
            m_impl = nullptr;
            Detail::release_streaming(impl);
        }
    }
} // namespace ID::Asset
