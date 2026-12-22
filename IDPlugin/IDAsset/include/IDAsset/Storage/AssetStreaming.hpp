#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Storage/AssetPackage.hpp"
#include "IDAsset/Storage/AssetSource.hpp"

/**
 *  分块流送读取（`AssetStreaming`）：按需 pin 经过 CRC-32 校验的 IDAS v1 块，区分基础加载与完整驻留，
 *  以预算有限的缓存快照保存已校验块，不整包解压。
 *
 *  能力与边界：
 *  - 容器协议与 `IDAsset/Storage/AssetFormat.hpp` 的 IDAS v1 相同：头 64 字节、块表项 48 字节；
 *    打开时只读取并校验头与块表（有界读取，不读任何块体），再按需读取单个块的存储字节并核对
 *    CRC-32/ISO-HDLC；v1 零压缩体（`compression = 0`），压缩块一律返回 `UnsupportedOperation`；
 *  - 数据来源可以是散文件、资源包内一个条目（`AssetPackage::open_source`，只读该条目区间），或调用方
 *    移交的 `AssetSource`；`read_at` 只读被 pin 块的区间，不读其它块、不整包解压；
 *  - **基础加载 vs 完整驻留**：`ensure_base()` 只 pin 并校验 META 块（并解析 META JSON），成功后
 *    `is_base_ready()` 为真；`is_fully_resident()` 表示全部块当前都驻留在缓存中且已校验；
 *    `update()` 是上层显式驱动的预取入口：在预算内按优先级（META → DESC → 其余已知必需块 → 未知
 *    可选块，同组按块序号）pin 尚未驻留的块，超出预算的块计入 `skipped_for_budget`，不失败；
 *  - **预算有限的缓存快照**：驻留块总字节不超过 `StreamingOptions::budget_bytes`；pin 新块需要空间时
 *    按最近使用顺序回收**没有活动租约**的块；所有块都有活动租约且预算不足时返回 `OutOfBudget`，
 *    不强删活租约；租约存活期间其块字节范围始终有效；
 *  - **尚未实现的业务级流送（限制）**：不提供纹理 mip/页、网格 LOD、音频/视频时间块、场景 cell 的
 *    业务选择与优先级调度；不提供后台线程、异步预取队列、单帧发布字节限额；不做 Zstd 等压缩解码；
 *    不提供跨块范围读取（一次 `pin_range` / `read_range` 必须落在单个块内）；不管理设备内存；
 *  - 所有入口由所有者线程串行调用（`AssetChunkLease` 的析构与 `reset()` 除外，可在任意线程只做一次
 *    原子递减）；pin 出的块在租约存活期间可跨线程只读；关闭快照不使已有租约失效，最后一个租约释放
 *    时才释放块缓存与底层源；
 *  - 分配全部走 `new (std::nothrow)`，失败返回 `OutOfBudget`，`std::bad_alloc` 不越过 `noexcept`。
 */

namespace ID::Asset
{
    inline constexpr std::size_t    kStreamingDefaultBudgetBytes      = 8u * 1024u * 1024u;        // 默认驻留块预算
    inline constexpr std::size_t    kStreamingMaxBudgetBytes          = 256u * 1024u * 1024u;       // 预算上限
    inline constexpr std::size_t    kStreamingMaxContainerBytes       = 256u * 1024u * 1024u;       // 容器文件长度上限
    inline constexpr std::uint64_t  kStreamingMaxChunkBytes           = 256ull * 1024ull * 1024ull; // 单块存储字节上限

    /**
     *  一个块的只读描述（来自块表；`is_known` 表示 META / DESC / DATA 之一）。
     */
    struct StreamingChunkDesc
    {
        std::uint32_t   kind            = 0;        // ASCII FourCC 按小端 u32（`make_ias_fourcc`）
        std::uint32_t   ordinal         = 0;        // 同类块序号（已知块恒为 0）
        std::uint16_t   flags           = 0;        // 位 0 = 必需
        std::uint16_t   compression     = 0;        // 0 = 原样；其它值 pin 时返回 UnsupportedOperation
        std::uint32_t   alignment       = 1;        // 1..4096 的二次幂
        std::uint32_t   checksum        = 0;        // 存储字节的 CRC-32/ISO-HDLC
        std::uint64_t   offset          = 0;        // 块字节相对容器起点的偏移
        std::uint64_t   stored_bytes    = 0;
        std::uint64_t   decoded_bytes   = 0;        // v1 零压缩体下等于 stored_bytes
        bool            is_required     = true;
        bool            is_known        = true;     // false = 未知可选块（可 pin，但可读性受限）
    };

    static_assert(std::is_trivially_copyable_v<StreamingChunkDesc>, "StreamingChunkDesc 必须可平凡复制");
    static_assert(std::is_standard_layout_v<StreamingChunkDesc>, "StreamingChunkDesc 必须标准布局");

    /**
     *  打开选项：字段为 0 表示默认值；非 0 超过各自上限返回 `InvalidData`。
     */
    struct StreamingOptions
    {
        std::size_t     budget_bytes        = 0;    // 驻留块缓存字节上限；0 = kStreamingDefaultBudgetBytes
        std::size_t     max_container_bytes = 0;    // 容器长度上限；0 = kStreamingMaxContainerBytes
        std::uint64_t   max_chunk_bytes     = 0;    // 单块存储字节上限；0 = kStreamingMaxChunkBytes
    };

    /**
     *  基础加载信息（`ensure_base()` 成功后可用）。
     */
    struct StreamingBaseInfo
    {
        AssetId         asset_id{};                             // 容器头内的 128 位资产 ID（可能全零）
        std::uint32_t   schema_version      = 0;
        std::uint32_t   revision            = 0;
        char            type_key[kMaxKeyBytes + 1]              = {};
        char            format_key[kMaxKeyBytes + 1]            = {};
        char            layout_key[kMaxKeyBytes + 1]            = {};
        char            variant[kMaxVariantBytes + 1]           = {};
    };

    /**
     *  缓存快照统计（累计计数从打开起算，驻留计数为当前值）。
     */
    struct StreamingStats
    {
        std::uint32_t   pinned_chunks           = 0;    // 当前驻留块数
        std::size_t     pinned_bytes            = 0;    // 当前驻留字节
        std::size_t     budget_bytes            = 0;
        std::uint64_t   verified_bytes          = 0;    // 累计 CRC 校验通过的字节数
        std::uint32_t   hits                    = 0;    // 命中已驻留块的 pin 次数
        std::uint32_t   misses                  = 0;    // 未驻留而读取并校验的 pin 次数
        std::uint32_t   evictions               = 0;    // 因预算回收的块数
        std::uint32_t   verify_failures         = 0;    // CRC 不符次数
    };

    /**
     *  `update()` 的本次结果计数。
     */
    struct StreamingUpdateResult
    {
        std::uint32_t   pinned_now              = 0;    // 本次新驻留的块数
        std::uint32_t   skipped_for_budget      = 0;    // 因预算（含全部块仍有租约）未能驻留的块数
        bool            is_base_ready           = false;
        bool            is_fully_resident       = false;
    };

    /**
     *  已 pin 块的只读租约：只移 RAII，持有缓存块的一次引用计数；析构或 `reset()` 释放 pin。
     *
     *  - `bytes()` 返回本次 pin 的范围（`pin_chunk` 返回整块，`pin_range` 返回请求子范围）；
     *  - 租约存活期间该范围字节有效（缓存不会回收有租约的块），关闭快照也不使其失效；
     *  - 析构与 `reset()` 可在任意线程调用（只做一次原子递减并释放快照引用）；其它成员须与快照串行。
     */
    class ID_ASSET_API AssetChunkLease
    {
    public:
        AssetChunkLease() noexcept = default;

        ~AssetChunkLease() noexcept;

        AssetChunkLease(const AssetChunkLease&) = delete;
        AssetChunkLease& operator=(const AssetChunkLease&) = delete;

        AssetChunkLease(AssetChunkLease&& other) noexcept;
        AssetChunkLease& operator=(AssetChunkLease&& other) noexcept;

        /**
         *  @brief 租约是否有效（持有块 pin）
         */
        [[nodiscard]] bool is_valid() const noexcept;

        /**
         *  @brief 本租约所属块的序号
         */
        [[nodiscard]] std::uint32_t chunk_index() const noexcept;

        /**
         *  @brief 本租约 pin 的范围在块解码后字节中的起点
         */
        [[nodiscard]] std::uint64_t offset() const noexcept;

        /**
         *  @brief 本租约 pin 的范围字节数
         */
        [[nodiscard]] std::size_t size() const noexcept;

        /**
         *  @brief 本租约所属块的描述副本
         */
        [[nodiscard]] const StreamingChunkDesc& desc() const noexcept;

        /**
         *  @brief 借用本租约覆盖的只读字节范围；借用不得超过租约寿命
         *  @note 右值租约取视图被删除，防止悬垂借用
         */
        [[nodiscard]] std::span<const std::byte> bytes() const & noexcept;

        std::span<const std::byte> bytes() const && = delete;

        /**
         *  @brief 释放 pin（幂等）；不释放快照本身（快照内 pin 的后续状态由下次访问观察）
         */
        void reset() noexcept;

    private:
        friend class AssetStreaming;

        AssetChunkLease(void* impl, const std::byte* data, std::uint32_t chunk_index, std::uint64_t offset,
            std::size_t size, const StreamingChunkDesc& desc) noexcept;

        void*                   m_impl          = nullptr;      // 快照实现（持有一份引用）；空表示无 pin
        const std::byte*        m_data          = nullptr;      // 块缓冲起点（不拥有）
        std::uint32_t           m_chunk_index   = 0;
        std::uint64_t           m_offset        = 0;
        std::size_t             m_size          = 0;
        StreamingChunkDesc      m_desc{};
    };

    /**
     *  分块流送读取快照（PIMPL，只移不可拷贝）。
     *
     *  线程契约：打开后 `chunks()` / `find_chunk()` 可在多线程并发调用（只读快照字段）；
     *  `ensure_base()` / `pin_*` / `read_range()` / `update()` / `stats()` 读写缓存与租约计数，必须由
     *  所有者线程串行调用；`close()`、移动与析构必须与其它成员串行。租约析构与 `reset()` 可在任意
     *  线程调用；租约存活期间其块字节范围可跨线程只读。
     */
    class ID_ASSET_API AssetStreaming
    {
    public:
        AssetStreaming() noexcept = default;

        ~AssetStreaming() noexcept;

        AssetStreaming(const AssetStreaming&) = delete;
        AssetStreaming& operator=(const AssetStreaming&) = delete;

        AssetStreaming(AssetStreaming&& other) noexcept;
        AssetStreaming& operator=(AssetStreaming&& other) noexcept;

        /**
         *  @brief 打开一个散文件（IDAS v1 容器）
         *  @param absolute_path 绝对路径（UTF-8）
         *  @param options 预算、容器长度与单块上限
         *  @return 成功返回快照；失败：`InvalidData`（路径/头/块表/结构非法）、`IoError`（打开或读取失败）、
         *          `OutOfBudget`（超过容器长度或单块上限、分配失败）、`UnsupportedVersion`（版本/未知必需块/
         *          头 flags 非零）、`UnsupportedOperation`（已知块声明压缩）
         */
        [[nodiscard]] static Result<AssetStreaming> open_file(std::string_view absolute_path,
            const StreamingOptions& options = {}) noexcept;

        /**
         *  @brief 打开资源包内一个条目（该条目内容为 IDAS v1 容器）
         *  @param package 已打开的资源包快照
         *  @param path 包内条目的规范相对路径
         *  @param options 预算、容器长度与单块上限
         *  @return 成功返回快照；失败：未打开或条目缺失 → `IoError`；其余同 `open_file`
         *  @note 打开的范围源持有一份包快照引用：包关闭后快照与租约仍可读完
         */
        [[nodiscard]] static Result<AssetStreaming> open_package_entry(const AssetPackage& package,
            std::string_view path, const StreamingOptions& options = {}) noexcept;

        /**
         *  @brief 从一个调用方移交的只读源打开（源所有权转移给快照；最后一份引用释放时关闭）
         *  @param source 已打开的源（不得为空）
         *  @param options 预算、容器长度与单块上限
         */
        [[nodiscard]] static Result<AssetStreaming> open_source(AssetSource source,
            const StreamingOptions& options = {}) noexcept;

        /**
         *  @brief 快照是否已打开
         */
        [[nodiscard]] bool is_open() const noexcept;

        /**
         *  @brief 容器总字节数；未打开返回 0
         */
        [[nodiscard]] std::uint64_t container_bytes() const noexcept;

        /**
         *  @brief 块数量；未打开返回 0
         */
        [[nodiscard]] std::size_t chunk_count() const noexcept;

        /**
         *  @brief 全部块的只读描述（按块表顺序；关闭后失效）
         */
        [[nodiscard]] std::span<const StreamingChunkDesc> chunks() const noexcept;

        /**
         *  @brief 按 (kind, ordinal) 查找块描述；未找到或未打开返回 nullptr
         */
        [[nodiscard]] const StreamingChunkDesc* find_chunk(std::uint32_t kind, std::uint32_t ordinal) const noexcept;

        /**
         *  @brief 基础加载：pin 并校验 META 块，解析并校验 META JSON（幂等）
         *  @return 成功返回基础就绪；失败：未打开 → `InvalidData`；CRC/结构/JSON 非法 → `InvalidData`；
         *          预算不足（META 块不可驻留）→ `OutOfBudget`
         *  @note 基础就绪只要求头、块表与 META 块通过校验，不要求 DESC/DATA 块驻留
         */
        Result<void> ensure_base() noexcept;

        /**
         *  @brief 基础加载是否已完成（`ensure_base()` 成功过）
         */
        [[nodiscard]] bool is_base_ready() const noexcept;

        /**
         *  @brief 是否全部块当前都已驻留在缓存中（即完整驻留）
         */
        [[nodiscard]] bool is_fully_resident() const noexcept;

        /**
         *  @brief 取得基础加载信息
         *  @return 成功返回 META 信息；未打开 → `InvalidData`；尚未基础就绪 → `NotReady`
         */
        [[nodiscard]] Result<StreamingBaseInfo> base_info() const noexcept;

        /**
         *  @brief 按块序号 pin 整块（按需读取该块存储字节并核对 CRC-32；已驻留直接命中）
         *  @param chunk_index 块序号（0..`chunk_count()` - 1）
         *  @return 成功返回租约（覆盖整块解码后字节）；失败：未打开或序号越界 → `InvalidData`；
         *          CRC 不符或读取长度不符 → `InvalidData`；底层读失败 → `IoError`；压缩块或未知可选块
         *          的编码长度与存储长度不符 → `UnsupportedOperation`；预算不足（无可回收块）→ `OutOfBudget`；
         *          分配失败 → `OutOfBudget`
         *  @note 只读取该块的区间，不读其它块、不整包解压
         */
        [[nodiscard]] Result<AssetChunkLease> pin_chunk(std::uint32_t chunk_index) noexcept;

        /**
         *  @brief 按 (kind, ordinal) pin 整块；未找到 → `InvalidData`
         */
        [[nodiscard]] Result<AssetChunkLease> pin_chunk(std::uint32_t kind, std::uint32_t ordinal) noexcept;

        /**
         *  @brief pin 一个块内的字节范围（范围必须落在单个块内）
         *  @param chunk_index 块序号
         *  @param offset 相对该块解码后字节的起点
         *  @param size 范围字节数（0 允许）
         *  @return 成功返回覆盖 `[offset, offset + size)` 的租约；范围越界/溢出 → `InvalidData`；其余同 `pin_chunk`
         */
        [[nodiscard]] Result<AssetChunkLease> pin_range(std::uint32_t chunk_index, std::uint64_t offset,
            std::size_t size) noexcept;

        /**
         *  @brief 读取一个块内的字节范围并复制到调用方缓冲（pin → 校验 → 复制 → 释放 pin）
         *  @return 成功返回复制的字节数（恒等于 `out.size()`）；范围越界 → `InvalidData`；其余同 `pin_chunk`
         */
        [[nodiscard]] Result<std::size_t> read_range(std::uint32_t chunk_index, std::uint64_t offset,
            std::span<std::byte> out) noexcept;

        /**
         *  @brief 上层驱动的更新入口：在预算内按优先级 pin 尚未驻留的块并按需回收无租约块
         *  @param max_chunks 本次最多新驻留的块数；0 = 尽量驻留全部可驻留块
         *  @return 成功返回本次计数；失败：未打开 → `InvalidData`；pin 过程中 CRC/读取失败返回对应错误
         *          （已成功的驻留保留）；预算不足以驻留某个块时不计失败，计入 `skipped_for_budget`
     *  @note 优先级顺序：META 块 → DESC 块 → 其余已知必需块（按块序号）→ 未知可选块（按块序号）；
     *        声明了压缩或解码长度与存储长度不等的未知可选块不参与预取（仍可单独 pin，此时返回
     *        `UnsupportedOperation`）；不做后台线程与异步队列，调用时机由上层决定
         */
        Result<StreamingUpdateResult> update(std::size_t max_chunks = 0) noexcept;

        /**
         *  @brief 当前缓存快照统计（只读扫描，不修改状态）
         */
        [[nodiscard]] StreamingStats stats() const noexcept;

        /**
         *  @brief 关闭快照并释放本对象持有的引用（幂等；已有租约仍持有快照直到全部释放）
         */
        void close() noexcept;

    private:
        [[nodiscard]] Result<AssetChunkLease> pin_impl(std::uint32_t chunk_index, std::uint64_t offset,
            std::size_t size) noexcept;

        explicit AssetStreaming(void* impl) noexcept
            : m_impl(impl)
        {
        }

        void* m_impl = nullptr;     // 私有快照实现；空表示未打开
    };
} // namespace ID::Asset
