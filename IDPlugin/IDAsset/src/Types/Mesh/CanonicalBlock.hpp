#pragma once

#include <cstddef>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetResult.hpp"

/**
 *  IDAsset 内部：规范 CPU 负载块的对齐原始存储（不进公开 include 路径）。
 *
 *  - 由各类型的规范块构建器（Mesh / Model / Material）在块内按真实对象寿命构造数组与描述符，
 *    再把所有权交给 `AssetBuilder::adopt_payload`；
 *  - `owner` 来自 `::operator new` 的原始存储，`data` 指向块内 16 字节对齐的数据起址，
 *    `destroy_canonical_block` 用配对的 `::operator delete` 释放，恰好一次；
 *  - 只允许本插件的私有实现使用；空块（size = 0）不是合法规范块。
 */

namespace ID::Asset::Detail
{
    inline constexpr std::size_t kCanonicalBlockAlignment = 16;

    struct CanonicalBlock
    {
        void*           owner   = nullptr;      // 原始存储起址（交给 destroy_canonical_block）
        const void*     data    = nullptr;      // 16 字节对齐的数据起址
        std::size_t     size    = 0;            // 数据字节数
    };

    /**
     *  @brief 申请一个 16 字节对齐、未初始化的原始存储块
     *  @param size 数据字节数；必须大于 0
     *  @return 成功返回块（owner 非空、data 对齐到 16）；size 为 0 返回 InvalidData，
     *          长度溢出或分配失败返回 OutOfBudget
     */
    Result<CanonicalBlock> allocate_canonical_block(std::size_t size) noexcept;

    /**
     *  @brief 释放原始存储块（nullptr 无操作）
     *  @param owner `CanonicalBlock::owner`
     */
    void destroy_canonical_block(void* owner) noexcept;
} // namespace ID::Asset::Detail
