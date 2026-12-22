#include "Storage/Streaming/StreamingImpl.hpp"

#include <cstddef>
#include <cstdint>

/**
 *  IDAsset 内部：`AssetChunkLease` 实现（块 pin 的 RAII 引用与只读范围）。
 *
 *  - 析构与 `reset()` 只做一次租约计数原子递减再释放快照引用，可在任意线程调用；
 *  - 快照与租约共享 `StreamingImpl` 引用计数：租约存活期间块缓冲与源不被释放。
 */

namespace ID::Asset
{
    AssetChunkLease::AssetChunkLease(void* impl, const std::byte* data, std::uint32_t chunk_index,
        std::uint64_t offset, std::size_t size, const StreamingChunkDesc& desc) noexcept
        : m_impl(impl),
          m_data(data),
          m_chunk_index(chunk_index),
          m_offset(offset),
          m_size(size),
          m_desc(desc)
    {
    }

    AssetChunkLease::~AssetChunkLease() noexcept
    {
        reset();
    }

    AssetChunkLease::AssetChunkLease(AssetChunkLease&& other) noexcept
        : m_impl(other.m_impl),
          m_data(other.m_data),
          m_chunk_index(other.m_chunk_index),
          m_offset(other.m_offset),
          m_size(other.m_size),
          m_desc(other.m_desc)
    {
        other.m_impl = nullptr;
        other.m_data = nullptr;
        other.m_chunk_index = 0;
        other.m_offset = 0;
        other.m_size = 0;
        other.m_desc = StreamingChunkDesc{};
    }

    AssetChunkLease& AssetChunkLease::operator=(AssetChunkLease&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            m_impl = other.m_impl;
            m_data = other.m_data;
            m_chunk_index = other.m_chunk_index;
            m_offset = other.m_offset;
            m_size = other.m_size;
            m_desc = other.m_desc;
            other.m_impl = nullptr;
            other.m_data = nullptr;
            other.m_chunk_index = 0;
            other.m_offset = 0;
            other.m_size = 0;
            other.m_desc = StreamingChunkDesc{};
        }
        return *this;
    }

    bool AssetChunkLease::is_valid() const noexcept
    {
        return m_impl != nullptr;
    }

    std::uint32_t AssetChunkLease::chunk_index() const noexcept
    {
        return m_chunk_index;
    }

    std::uint64_t AssetChunkLease::offset() const noexcept
    {
        return m_offset;
    }

    std::size_t AssetChunkLease::size() const noexcept
    {
        return m_size;
    }

    const StreamingChunkDesc& AssetChunkLease::desc() const noexcept
    {
        return m_desc;
    }

    std::span<const std::byte> AssetChunkLease::bytes() const & noexcept
    {
        if (m_impl == nullptr || m_data == nullptr)
        {
            return {};
        }
        return std::span<const std::byte>(m_data + m_offset, m_size);
    }

    void AssetChunkLease::reset() noexcept
    {
        if (m_impl == nullptr)
        {
            return;
        }
        Detail::StreamingImpl* const impl = static_cast<Detail::StreamingImpl*>(m_impl);
        if (impl->cache != nullptr && m_chunk_index < impl->chunk_count)
        {
            (void)impl->cache[m_chunk_index].lease_count.fetch_sub(1, std::memory_order_relaxed);
        }
        m_impl = nullptr;
        m_data = nullptr;
        m_chunk_index = 0;
        m_offset = 0;
        m_size = 0;
        m_desc = StreamingChunkDesc{};
        Detail::release_streaming(impl);
    }
} // namespace ID::Asset
