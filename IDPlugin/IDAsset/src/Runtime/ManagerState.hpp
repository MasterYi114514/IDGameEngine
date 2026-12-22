#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Core/AssetType.hpp"
#include "IDAsset/Runtime/AssetGroup.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"
#include "IDAsset/Runtime/LoadOptions.hpp"
#include "Registry/Registry.hpp"
#include "Runtime/Cache.hpp"
#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：Manager 的状态、分页槽表、不可变修订、通用 CPU 负载存储与受检提交路径
 *  （不进公开 include 路径）。
 *
 *  不变量：
 *  1. 类型目录按 12 位 TypeCode 直接索引（4096 项只存指针），未使用类型不分配类型池；
 *     每类按需分配 1024 槽的页，`page = slot >> 10`、`offset = slot & 1023`。
 *  2. `HotSlot` 只放热字段（代数、布局索引、状态、修订指针）；每槽 16 字节（64 位目标），
 *     不挂互斥锁、字符串、vector 或虚函数。
 *  3. 槽代数单调递增：卸载时先解除修订映射、把槽标为不存活，再递增代数并回空闲链；
 *     达到 `max_generation` 的槽直接退役、绝不回绕。新页槽位从本会话的 `generation_floor` 开始。
 *  4. 修订不可变：发布后不改内容；`strong_count` = 1（槽持有）+ 外部租约数。
 *     修订内容要么是库内受检对齐复制的字节缓冲（`raw_allocation` 由库 `delete[]`），要么是消费者
 *     模块交给库的外部存储（`owner` + `owner_destroy`，销毁时恰好调用一次）。
 *  5. 所有槽分配、预算记账与修订发布集中在 `commit_revision` 的受检提交路径：预算先行、
 *     任一步失败都逆序回滚已取得的缓冲/外部所有权、修订节点与槽位，不产生可见半成品。
 *  6. 本文件的类型只在 IDAsset 模块内部可见；跨模块边界的数据只有 `AssetLease.hpp` 中的 POD。
 *  7. 热重载换修订时旧修订的槽引用先撤销：仍被租约借用（`strong_count != 0`）的旧修订进入
 *     `retired_revisions` 链，继续计入驻留与组预算；最后一个引用释放后由所有者安全点在
 *     `reclaim_retired_revisions` 销毁并扣减。`work_sequence` 单调递增，用于迟到异步结果的版本比较。
 *  8. 组归属是修订上的有界位集合（`Revision::group_mask`，最多 16 个具名组，默认组不占位），
 *     不挂在 `HotSlot` 上、也不为每槽配容器；同一修订可同时是多个具名组的成员。全局驻留按数据
 *     计费一次，组驻留按成员组逻辑各计一次（各组之和可大于物理驻留，用于组配额检查）；修订销毁时
 *     统一按位集合扣减各成员组记账。
 *  9. 全部字段由所有者线程读写；异步请求记录/作业的跨线程字段单独用原子（见 Runtime/Async）。
 */

namespace ID::Asset
{
    class AssetManager;
}

namespace ID::Asset::Detail
{
    // 与 IDAssetLifeCycle.hpp 中的同一声明一致；定义在 src/IDAsset.cpp
    void set_error_text(const char* text) noexcept;

    // 空载荷的数据地址：不指向任何可读字节，只为保证空视图的 data 非空（避免空指针构造视图）
    inline constexpr std::byte kEmptyPayloadByte{};

    inline constexpr std::uint32_t  kSlotsPerPage      = 1024;
    inline constexpr std::uint32_t  kPageShift         = 10;
    inline constexpr std::uint32_t  kPageOffsetMask    = kSlotsPerPage - 1;
    inline constexpr std::uint32_t  kMaxSlotsPerType   = static_cast<std::uint32_t>(kHandleSlotMask) + 1u;   // 16,777,216

    /**
     *  待提交载荷的存储描述：成功提交时所有权转移给修订；失败时由库释放（或调用一次外部 destroy）。
     */
    struct PayloadStorage
    {
        std::byte*          raw_allocation  = nullptr;      // 库内 new[] 缓冲（owner 为空时）
        const void*         data            = nullptr;      // 对外只读数据起址
        std::size_t         size            = 0;            // 对外数据字节数（预算记账）
        std::size_t         alignment       = 1;            // 载荷对齐（1..4096 二次幂）
        void*               owner           = nullptr;      // 外部存储 owner（非空时由 owner_destroy 释放）
        AssetDestroyFn      owner_destroy   = nullptr;      // 外部释放回调，与 owner 配对
    };

    /**
     *  不可变修订：一份已发布的内容，引用计数 = 1（槽持有）+ 外部租约数。
     */
    struct Revision
    {
        std::atomic<std::uint32_t>  strong_count        {0};
        std::byte*                  raw_allocation      = nullptr;      // 库内 new[] 缓冲（外部存储为 nullptr）
        std::size_t                 alignment           = 1;
        void*                       owner               = nullptr;      // 外部存储 owner（可为 nullptr）
        AssetDestroyFn              owner_destroy       = nullptr;
        const void*                 data                = nullptr;      // 对外只读数据起址（BOM 去除后）
        std::size_t                 size                = 0;            // 对外数据字节数
        std::uint32_t               type_code           = 0;
        std::uint32_t               view_version        = 0;
        std::uint64_t               work_sequence       = 0;            // 发布序号（热重载/迟到结果比较）
        std::uint16_t               group_mask          = 0;            // 具名组成员位（group 1..16 → bit group-1；0 = 仅默认组）
        Revision*                   retired_next        = nullptr;      // 待回收链指针（仅所有者线程）
    };

    // 释放待提交载荷（外部 owner 调用一次 destroy；库内缓冲 delete[]）；调用后字段清零
    void release_payload_storage(PayloadStorage& storage) noexcept;

    // 销毁修订节点与其载荷（调用方保证已没有外部租约引用该修订）
    void destroy_revision(Revision* revision) noexcept;

    /**
     *  @brief 申请受检对齐的库内缓冲并复制 canonical bytes
     *  @param data 源字节；size 为 0 时允许为 nullptr
     *  @param size 字节数
     *  @param alignment 1..4096 的二次幂
     *  @param out 成功时写入 PayloadStorage（owner 为空）；失败时 out 保持空
     *  @return 成功返回 None；对齐非法/参数非法返回 InvalidData；分配失败返回 OutOfBudget
     */
    AssetError copy_payload_storage(const void* data, std::size_t size, std::size_t alignment,
                                    PayloadStorage& out) noexcept;

    enum class SlotState : std::uint8_t
    {
        Free    = 0,    // 可复用；generation 为下次发放的代数
        Ready   = 1,    // 已发布；revision 非空
        Retired = 2,    // 代数耗尽或空闲链扩容失败：永不复用
    };

    /**
     *  槽位热字段（64 位目标 16 字节）：单句柄访问所需的字段放在一起。
     */
    struct HotSlot
    {
        std::uint32_t   generation      = 0;
        std::uint16_t   layout_index    = 0;
        SlotState       state           = SlotState::Free;
        std::uint8_t    flags           = 0;
        Revision*       revision        = nullptr;
    };

    static_assert(sizeof(HotSlot) == sizeof(Revision*) + 8,
                  "HotSlot 必须只含 8 字节热字段加一个修订指针（64 位目标 16 字节），不得挂额外冷数据");
    static_assert(std::is_standard_layout_v<HotSlot>, "HotSlot 必须标准布局");

    enum class SlotAllocStatus : std::uint8_t
    {
        Ok = 0,
        CapacityExceeded,   // 每类槽容量耗尽（含退役槽不回收）
        OutOfBudget,        // 页或空闲链内存分配失败
    };

    struct Page
    {
        HotSlot slots[kSlotsPerPage];
    };

    struct ManagerState;

    /**
     *  单个类型（TypeCode）的分页槽表。
     *  不提供线程安全：全部操作由所有者线程执行。
     */
    class TypePool
    {
    public:
        TypePool() noexcept = default;
        ~TypePool() = default;      // 不依赖析构释放：由 destroy() 显式释放
        TypePool(const TypePool&) = delete;
        TypePool& operator=(const TypePool&) = delete;
        TypePool(TypePool&&) = delete;
        TypePool& operator=(TypePool&&) = delete;

        void initialize(std::uint32_t type_code, std::uint32_t max_slots, std::uint32_t max_generation,
                        std::uint32_t generation_floor) noexcept;

        // 释放全部页、槽与残留修订（要求已无外部租约）；不记账（关闭路径用）
        void destroy() noexcept;

        // 按槽号与代数查找已就绪槽；未分配页、越界、未存活或代数不符返回 nullptr
        [[nodiscard]] HotSlot* try_find(std::uint32_t slot_index, std::uint32_t generation) noexcept;

        // 已分配槽号上界（`m_next_slot`；用于所有者线程按槽号顺序扫描）
        [[nodiscard]] std::uint32_t slot_high_water() const noexcept
        {
            return m_next_slot;
        }

        // 按槽号取槽（不检查存活与代数）；越界或页未分配返回 nullptr
        [[nodiscard]] HotSlot* slot_at(std::uint32_t slot_index) noexcept;

        /**
         *  @brief 分配一个槽并发布修订
         *  @param layout_index 布局索引（写入槽；调用方保证与修订契约一致）
         *  @param revision 已就绪的修订（调用方保证 strong_count 已含槽持有）
         *  @param out_slot 成功时写入槽号
         *  @param out_generation 成功时写入发行的代数
         *  @note 只在成功路径发布槽；失败不修改修订，调用方负责销毁修订
         */
        SlotAllocStatus allocate(std::uint16_t layout_index, Revision* revision,
                                 std::uint32_t& out_slot, std::uint32_t& out_generation) noexcept;

        /**
         *  @brief 解除槽的修订映射并把槽代数推进（或退役）
         *  @param slot_index 槽号
         *  @param slot 该槽引用；调用方先取出并销毁其修订
         *  @note 顺序固定：先清修订指针与布局（解除查找映射），再递增代数并回空闲链；
         *        达到最大代数或空闲链扩容失败时槽永久退役
         */
        void free_slot(std::uint32_t slot_index, HotSlot& slot) noexcept;

        // 是否存在外部租约（任一 Ready 槽的修订 strong_count != 1）
        [[nodiscard]] bool has_outstanding_leases() const noexcept;

        // 按普通卸载语义清空全部槽位并销毁修订、扣减驻留字节（调用方保证无外部租约）
        void clear_all(ManagerState& state) noexcept;

    private:
        bool push_free(std::uint32_t slot_index) noexcept;
        Page* ensure_page(std::uint32_t page_index) noexcept;

        std::uint32_t   m_type_code         = 0;
        std::uint32_t   m_max_slots         = 0;
        std::uint32_t   m_max_generation    = 0;
        std::uint32_t   m_generation_floor  = 1;
        std::uint32_t   m_next_slot         = 0;
        std::uint32_t   m_page_count        = 0;
        std::uint32_t   m_page_capacity     = 0;
        Page**          m_pages             = nullptr;
        std::uint32_t   m_free_count        = 0;
        std::uint32_t   m_free_capacity     = 0;
        std::uint32_t*  m_free_slots        = nullptr;
    };

    struct MountEntry
    {
        char            path[Storage::kMaxMountPathBytes] = {};
        std::uint32_t   length = 0;
    };

    /**
     *  资源组记账条目（组 id = 下标 + 1；创建后不复用）。
     */
    struct GroupRecord
    {
        bool            used                = false;
        char            name[kMaxKeyBytes + 1] = {};
        std::size_t     max_resident_bytes  = 0;        // 0 = 不设组级驻留上限
        std::size_t     resident_bytes      = 0;        // 按成员组逻辑计费（每个成员修订各计一次，含待回收旧修订）
        std::uint32_t   max_pending_requests = 0;       // 0 = 不设组级在途请求上限
        std::uint32_t   pending_requests    = 0;        // 该组尚未结算的异步作业数（同键合并共享一个作业）
    };

    /**
     *  init 建立的 Manager 状态；shutdown 完成时整体释放（状态本身由 ManagerOwner 之外的所有者删除）。
     */
    struct ManagerState
    {
        std::uint32_t   generation_floor        = 1;                            // 本会话新槽的起始代数
        std::uint32_t   max_slots_per_type      = kMaxSlotsPerType;
        std::uint32_t   max_generation          = kAssetHandleMaxGeneration;
        std::size_t     max_source_bytes        = kDefaultMaxSourceBytes;
        std::size_t     max_resident_bytes      = kDefaultMaxResidentBytes;
        std::size_t     resident_bytes          = 0;                            // 全部驻留修订的字节和（含待回收旧修订）
        bool            is_started              = false;                        // 配置与注册表冻结标志
        bool            is_draining             = false;                        // shutdown 等待租约释放
        bool            read_batch_active       = false;                        // 帧内只读批次是否活动
        std::uint64_t   read_batch_epoch        = 0;                            // 活动批次序号令牌
        std::uint64_t   next_work_sequence      = 1;                            // 下一次发布/工作序号
        std::uint32_t   mount_count             = 0;
        std::uint32_t*  max_generation_issued   = nullptr;                      // 指向 AssetManager 的模块期计数器
        MountEntry      mounts[Storage::kMaxMountCount] = {};
        Registry*       registry                = nullptr;                      // 类型/布局/codec 注册表（init 分配）
        CacheStore      cache{};                                                // 文件来源加载缓存
        TypePool*       pools[kTypeCodeCount]   = {};                            // 4096 项类型目录；未用类型为 nullptr
        Revision*       retired_revisions       = nullptr;                      // 已热替换且仍被借用/待回收的旧修订
        std::uint32_t   group_count             = 0;                            // 已创建组数（id = 1..group_count）
        GroupRecord     groups[kMaxAssetGroups] = {};
        void*           async                   = nullptr;                      // 异步子系统（AsyncEngine*；init 分配）
    };

    /**
     *  受检提交结果：成功时含已发布修订的只读描述与槽号/代数；失败时 error 非 None。
     */
    struct CommitOutcome
    {
        LeasePayload    payload{};
        std::uint32_t   slot        = 0;
        std::uint32_t   generation  = 0;
        AssetError      error       = AssetError::None;
        Revision*       revision    = nullptr;      // 成功时为已发布修订节点（仅模块内使用）
    };

    /**
     *  跨 TU 的管理器内部访问桥（声明在此，定义在 src/Runtime/AssetManager.cpp）。
     */
    struct ManagerAccess
    {
        static ManagerState* state(AssetManager& manager) noexcept;
        static bool initialize() noexcept;
        static bool try_shutdown() noexcept;
        static LeaseOutcome retain(AssetHandle handle, const void* expected_revision,
            std::uint32_t expected_type, std::uint32_t expected_layout, std::uint32_t expected_view_version) noexcept;
        static LeaseOutcome retain_any(AssetHandle handle, const void* expected_revision) noexcept;
    };

    /**
     *  异步发布路径的句柄打包桥（定义在 src/Runtime/AssetManager.cpp；只有 Factory = AssetManager 能构造句柄）。
     */
    struct AsyncAccess
    {
        static AssetHandle make_handle(std::uint32_t type_code, std::uint32_t generation, std::uint32_t slot) noexcept;
    };

    // 按类型编号取类型池，不存在时创建（类型池首次使用才分配）
    TypePool* get_or_create_pool(ManagerState& state, std::uint32_t type_code, AssetError& error) noexcept;

    // 是否存在任一外部租约（全部类型池）
    bool state_has_outstanding_leases(const ManagerState& state) noexcept;

    // 释放全部类型池（修订、页与配额）并清理缓存与注册表；状态对象本身由调用方删除
    void destroy_manager_state(ManagerState& state) noexcept;

    /**
     *  @brief 冻结配置与注册表；已冻结时幂等
     *  @return 成功返回 None；注册表自动 TypeCode 耗尽返回 CapacityExceeded；不修改 is_started/分区状态
     */
    AssetError ensure_started_frozen(ManagerState& state) noexcept;

    /**
     *  @brief 受检提交路径：把已校验的载荷提交为不可变修订并发布到一个槽
     *  @param state Manager 状态
     *  @param type_code 合法类型编号（1..0xFFE）
     *  @param layout_index 布局索引
     *  @param view_version 视图版本
     *  @param storage 待提交载荷存储；本函数在成功或失败时都接管其所有权（失败时释放）
     *  @return 成功返回已发布修订的描述与槽号/代数；失败回滚全部已取得资源并返回错误码
     *          （InvalidData / OutOfBudget / CapacityExceeded），不产生可见槽位
     *  @note 发布时强引用数为 2（槽持有 1 份 + 返回给调用方的初始租约 1 份）；调用方必须保证该租约
     *        最终经 `AssetLease` / `AssetByteLease` 析构或 `release_lease` 释放
     */
    CommitOutcome commit_revision(ManagerState& state, std::uint32_t type_code, std::uint16_t layout_index,
        std::uint32_t view_version, PayloadStorage& storage) noexcept;

    // init 建立空状态；shutdown 在无外部租约时释放状态并返回 true，有租约时置 Draining 并返回 false
    bool manager_initialize() noexcept;
    bool manager_try_shutdown() noexcept;

    // 所有者提交时快照的单次来源字节上限：配置上限、剩余驻留预算（含待回收旧修订）与请求选项取最小
    std::size_t compute_source_budget(const ManagerState& state, std::size_t option_max_bytes) noexcept;

    // 读批次活动期间禁止结构性变化（发布、重载、卸载、清空、回收、按组释放与同步加载入口）
    inline bool is_structural_change_blocked(const ManagerState& state) noexcept
    {
        return state.read_batch_active;
    }

    // 组记账：group 为 0 或未创建时为无操作；扣减按饱和到 0 处理
    void group_add_resident(ManagerState& state, std::uint32_t group, std::size_t bytes) noexcept;
    void group_sub_resident(ManagerState& state, std::uint32_t group, std::size_t bytes) noexcept;

    // 组 id 是否可用：0（默认组）或 1..group_count
    bool group_is_valid(const ManagerState& state, std::uint32_t group) noexcept;

    // 具名组成员位：group 1..kMaxAssetGroups 映射到 bit(group-1)；默认组（0）不占位
    ID_FORCEINLINE bool group_mask_has(std::uint16_t mask, std::uint32_t group) noexcept
    {
        return group >= 1u && group <= kMaxAssetGroups
            && (mask & static_cast<std::uint16_t>(1u << (group - 1u))) != 0u;
    }

    ID_FORCEINLINE std::uint16_t group_mask_bit(std::uint32_t group) noexcept
    {
        return (group >= 1u && group <= kMaxAssetGroups)
            ? static_cast<std::uint16_t>(1u << (group - 1u)) : static_cast<std::uint16_t>(0u);
    }

    // 修订的组成员关系：判断、加入/移除（按逻辑为该组各计一次 size）与整体设置/清除记账
    ID_FORCEINLINE bool revision_has_group(const Revision& revision, std::uint32_t group) noexcept
    {
        return group_mask_has(revision.group_mask, group);
    }

    ID_FORCEINLINE bool revision_has_any_group(const Revision& revision) noexcept
    {
        return revision.group_mask != 0u;
    }

    // 加入具名组成员并计入该组驻留（已是成员或 group 非法时为无操作）
    void revision_add_group(ManagerState& state, Revision& revision, std::uint32_t group) noexcept;

    // 移除具名组成员并扣减该组驻留（不是成员或 group 非法时为无操作）
    void revision_remove_group(ManagerState& state, Revision& revision, std::uint32_t group) noexcept;

    // 用位集合设置成员关系并从 0 起逐组计入驻留（只用于新建修订，调用前 mask 必须为 0）
    void revision_set_groups(ManagerState& state, Revision& revision, std::uint16_t mask) noexcept;

    // 清除修订的全部成员关系并逐一扣减成员组驻留（销毁/卸载/待回收回收前调用）
    void revision_clear_groups(ManagerState& state, Revision& revision) noexcept;

    /**
     *  @brief 安全点回收：销毁强引用为 0 的待回收旧修订并扣减全局驻留与组预算
     *  @param state Manager 状态
     *  @note 只由所有者线程在安全点调用（发布、重载、卸载、清空、回收、关闭）；有引用的旧修订保持
     */
    void reclaim_retired_revisions(ManagerState& state) noexcept;
} // namespace ID::Asset::Detail
