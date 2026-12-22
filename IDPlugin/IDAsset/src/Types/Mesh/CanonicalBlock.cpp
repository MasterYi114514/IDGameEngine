#include "Types/Mesh/CanonicalBlock.hpp"

#include <cstddef>
#include <memory>
#include <new>

#include "IDAsset/Core/AssetPayload.hpp"

/**
 *  IDAsset 内部：规范 CPU 负载块的对齐原始存储实现。
 *
 *  分配用 `::operator new`（nothrow）取得原始存储（不在块内构造任何字节对象），再用 `std::align`
 *  取 16 字节对齐的数据起址；释放用配对的 `::operator delete`。失败路径不留下分配残留。
 */

namespace ID::Asset::Detail
{
    Result<CanonicalBlock> allocate_canonical_block(std::size_t size) noexcept
    {
        if (size == 0)
        {
            return AssetError::InvalidData;
        }
        if (is_size_add_overflow(size, kCanonicalBlockAlignment - 1u))
        {
            return AssetError::OutOfBudget;
        }
        const std::size_t total_bytes = size + (kCanonicalBlockAlignment - 1u);
        void* const raw = ::operator new(total_bytes, std::nothrow);
        if (raw == nullptr)
        {
            return AssetError::OutOfBudget;
        }

        void* pointer = raw;
        std::size_t space = total_bytes;
        void* const aligned = std::align(kCanonicalBlockAlignment, size, pointer, space);
        if (aligned == nullptr)
        {
            ::operator delete(raw);
            return AssetError::OutOfBudget;
        }

        CanonicalBlock block{};
        block.owner = raw;
        block.data = aligned;
        block.size = size;
        return block;
    }

    void destroy_canonical_block(void* owner) noexcept
    {
        if (owner != nullptr)
        {
            ::operator delete(owner);
        }
    }
} // namespace ID::Asset::Detail
