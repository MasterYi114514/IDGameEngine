#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Storage/AssetSource.hpp"
#include "IDAsset/Storage/AssetStreaming.hpp"

/**
 *  IDAsset 内部：分块流送快照与块缓存实现（不进公开 include 路径）。
 *
 *  不变量：
 *  1. `chunks` 与 `cache` 在打开时按块数一次分配，之后数组地址不变；`chunks` 只读；
 *  2. 缓存条目 `is_resident` 为真时 `buffer` 持有该块存储字节（v1 零压缩，等于解码字节），
 *     字节长度取 `chunks[index].stored_bytes`；`pinned_bytes` 只统计驻留块字节；
 *  3. 缓存的增删（pin/evict/close 时的块释放）只在所有者线程发生；租约计数与最近使用序号用原子，
 *     使租约析构可在任意线程只做一次原子递减；
 *  4. 快照与租约共同持有 `ref_count`：最后一个引用释放时才释放块缓冲、数组与底层源。
 */

namespace ID::Asset::Detail
{
    struct StreamingCacheEntry
    {
        std::atomic<std::uint32_t>  lease_count     {0};        // 活动租约数（>0 时不可回收）
        std::atomic<std::uint64_t>  last_use        {0};        // 最近使用序号（LRU 回收依据）
        std::atomic<bool>           is_resident     {false};    // 当前是否驻留
        std::byte*                  buffer          = nullptr;  // 驻留块字节缓冲（new[]，为空块时为 nullptr）
    };

    struct StreamingImpl
    {
        std::atomic<std::uint32_t>  ref_count       {1};
        AssetSource                 source{};                       // 底层只读源（快照与全部租约共享）
        StreamingChunkDesc*         chunks          = nullptr;      // new[]，按块表顺序
        StreamingCacheEntry*        cache           = nullptr;      // new[]，与 chunks 同下标
        StreamingBaseInfo           base_info{};
        std::size_t                 budget_bytes    = 0;
        std::size_t                 pinned_bytes    = 0;
        std::uint64_t               container_bytes = 0;
        std::uint64_t               max_chunk_bytes = 0;
        std::uint64_t               tick            = 0;
        std::uint64_t               verified_bytes  = 0;
        std::uint32_t               chunk_count     = 0;
        std::uint32_t               meta_index      = 0;
        std::uint32_t               desc_index      = 0;
        std::uint32_t               data_index      = 0;
        std::uint32_t               schema_version  = 0;
        std::uint32_t               hits            = 0;
        std::uint32_t               misses          = 0;
        std::uint32_t               evictions       = 0;
        std::uint32_t               verify_failures = 0;
        AssetId                     header_asset_id{};
        bool                        base_ready      = false;
    };

    // 增减快照引用；归零时释放块缓冲、数组与源并销毁实现
    void retain_streaming(StreamingImpl* impl) noexcept;
    void release_streaming(StreamingImpl* impl) noexcept;

    /**
     *  @brief 读取并校验 IDAS v1 头与块表，建立流送快照实现
     *  @param source 已打开的源；成功时所有权转移给实现，失败时由调用方负责关闭
     *  @param options 打开选项（0 表示默认值）
     *  @param error 失败时写入错误码
     *  @return 成功返回引用计数为 1 的实现；失败返回 nullptr
     */
    StreamingImpl* create_streaming_impl(AssetSource&& source, const StreamingOptions& options,
        AssetError& error) noexcept;
} // namespace ID::Asset::Detail
