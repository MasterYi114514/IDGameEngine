#include "Registry/CodecBridge.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

/**
 *  IDAsset 内部：`AssetBuilder` / `AssetWriter` 导出方法的实现。
 *
 *  失败语义：
 *  - `set_payload` 先完成全部参数/对齐/分配校验再写入状态；失败不留下半个载荷；
 *  - `adopt_payload` 返回非 None 时不接管所有权（调用方仍须自行释放）；返回 None 后所有权归库；
 *  - `AssetWriter::write` 失败不追加部分字节，且失败后的写入继续返回错误（粘性失败由状态记录）。
 */

namespace ID::Asset::Detail
{
    void release_writer_state(WriterState& state) noexcept
    {
        delete[] state.data;
        state.data = nullptr;
        state.size = 0;
        state.capacity = 0;
        state.is_failed = false;
    }
} // namespace ID::Asset::Detail

namespace ID::Asset
{
    AssetError AssetBuilder::set_payload(const void* data, std::size_t size, std::size_t alignment) noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        Detail::BuilderState& state = *static_cast<Detail::BuilderState*>(m_impl);
        if (state.has_payload)
        {
            return AssetError::InvalidData;
        }
        if (!is_valid_payload_alignment(state.required_alignment))
        {
            return AssetError::InvalidData;
        }
        const std::size_t target_alignment = alignment == 0 ? state.required_alignment : alignment;
        if (!is_valid_payload_alignment(target_alignment) || target_alignment < state.required_alignment)
        {
            return AssetError::InvalidData;
        }
        if (size > 0 && data == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (size > state.max_payload_bytes)
        {
            return AssetError::OutOfBudget;         // 先限额再分配
        }

        Detail::PayloadStorage storage{};
        const AssetError error = Detail::copy_payload_storage(data, size, target_alignment, storage);
        if (error != AssetError::None)
        {
            return error;
        }
        state.storage = storage;
        state.has_payload = true;
        return AssetError::None;
    }

    AssetError AssetBuilder::adopt_payload(void* owner, const void* data, std::size_t size,
                                           std::size_t alignment, AssetDestroyFn destroy) noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        Detail::BuilderState& state = *static_cast<Detail::BuilderState*>(m_impl);
        if (state.has_payload)
        {
            return AssetError::InvalidData;
        }
        if (owner == nullptr || destroy == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (!is_valid_payload_alignment(state.required_alignment))
        {
            return AssetError::InvalidData;
        }
        const std::size_t target_alignment = alignment == 0 ? state.required_alignment : alignment;
        if (!is_valid_payload_alignment(target_alignment) || target_alignment < state.required_alignment)
        {
            return AssetError::InvalidData;
        }
        if (size > 0)
        {
            if (data == nullptr)
            {
                return AssetError::InvalidData;
            }
            const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(data);
            if ((address % target_alignment) != 0)
            {
                return AssetError::InvalidData;
            }
        }
        if (size > state.max_payload_bytes)
        {
            return AssetError::OutOfBudget;         // 先限额再接管（失败不转移所有权）
        }

        state.storage = Detail::PayloadStorage{};
        state.storage.data = data;
        state.storage.size = size;
        state.storage.alignment = target_alignment;
        state.storage.owner = owner;
        state.storage.owner_destroy = destroy;
        state.has_payload = true;
        return AssetError::None;
    }

    AssetError AssetWriter::write(const void* data, std::size_t size) noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        Detail::WriterState& state = *static_cast<Detail::WriterState*>(m_impl);
        if (state.is_failed)
        {
            return AssetError::OutOfBudget;
        }
        if (size == 0)
        {
            return AssetError::None;
        }
        if (data == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (is_size_add_overflow(state.size, size))
        {
            state.is_failed = true;
            return AssetError::OutOfBudget;
        }

        const std::size_t needed = state.size + size;
        if (needed > state.max_bytes)
        {
            state.is_failed = true;                 // 先限额再扩容与分配
            return AssetError::OutOfBudget;
        }
        if (needed > state.capacity)
        {
            std::size_t new_capacity = state.capacity == 0 ? 256u : state.capacity;
            while (new_capacity < needed)
            {
                if (new_capacity > static_cast<std::size_t>(-1) / 2u)
                {
                    new_capacity = needed;
                    break;
                }
                new_capacity *= 2u;
            }
            if (new_capacity > state.max_bytes)
            {
                new_capacity = state.max_bytes;     // 上限内扩容，不越额多分配
            }
            std::byte* new_data = new (std::nothrow) std::byte[new_capacity];
            if (new_data == nullptr)
            {
                state.is_failed = true;
                return AssetError::OutOfBudget;
            }
            if (state.size > 0)
            {
                std::memcpy(new_data, state.data, state.size);
            }
            delete[] state.data;
            state.data = new_data;
            state.capacity = new_capacity;
        }

        std::memcpy(state.data + state.size, data, size);
        state.size = needed;
        return AssetError::None;
    }

    std::size_t AssetWriter::written() const noexcept
    {
        if (m_impl == nullptr)
        {
            return 0;
        }
        return static_cast<const Detail::WriterState*>(m_impl)->size;
    }
} // namespace ID::Asset
