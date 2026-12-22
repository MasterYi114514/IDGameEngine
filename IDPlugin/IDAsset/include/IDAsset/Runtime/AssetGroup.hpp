#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

/**
 *  资源组（AssetGroup）：把一批资源按使用方（项目/世界）分组记账与按组释放。
 *
 *  不变量：
 *  1. 组 id 由 `AssetManager::create_group` 分配，取值 `1..kMaxAssetGroups`，创建后不复用、不释放；
 *     `kAssetGroupDefault = 0` 是默认组（未分组资源），不需要创建，也不允许按组释放（用 `clear`）。
 *  2. 一个修订可同时是多个具名组的成员：同来源/完整逻辑键/输入修订的跨组在途异步请求合并为一次解析
 *     并共享同一修订与句柄，每个参与组都成为该修订的成员；缓存命中或复用时请求组按同样规则成为成员
 *     并计入组配额。成员关系有界保存在修订上（固定宽度位集合，最多 `kMaxAssetGroups` 个具名组），
 *     不为槽位配置容器；仅属于默认组的资源不占任何具名组成员位。
 *  3. 组级预算可选：`max_resident_bytes` 按成员组**逻辑计费**：同一修订对每个成员组各计一次字节，
 *     因此各组成员驻留字节之和可以大于物理驻留（全局驻留始终按数据只计一次）；含该组已被热替换、
 *     仍被借用或待回收的旧修订，直到实际销毁才扣减。缓存复用同样检查并计入请求组配额，不得借复用
 *     绕过某组预算；某组额度不足时该组票据以 `OutOfBudget` 失败，不影响达到额度的其它组。
 *     `max_pending_requests` 限制该组尚未结算的在途作业数（同键合并的请求共享一个作业，按该组首次
 *     计入的作业计一次）；取值 0 表示不设组级上限，仅受全局预算约束。
 *  4. `release_group` 先检查后动手：该组仍有在途作业、成员存在外部有效租约或组内旧修订仍被借用时
 *     返回 `Busy` 且不产生部分释放；通过检查后只撤该组的成员关系并扣减该组记账。若修订仍是其它
 *     具名组的成员，槽位与数据保留（`contains`/`acquire` 可读）；最后一位具名组成员被释放时才卸载
 *     槽位并销毁修订。默认组不是可释放组。
 *  5. `assign_group` 是显式迁移：仅默认组或单一具名组归属的修订迁到目标组，检查目标组驻留预算并
 *     扣减原组记账；修订同时归属多个具名组时返回 `Busy`，不隐式把其它组的成员关系一并移走，成员
 *     关系与记账保持不变。
 *  6. 组只影响记账与释放，不是访问控制或容量预留：创建与分配不做预占。
 */

namespace ID::Asset
{
    using AssetGroupId = std::uint32_t;

    inline constexpr AssetGroupId   kAssetGroupDefault = 0u;      // 默认组：未分组的资源
    inline constexpr std::uint32_t  kMaxAssetGroups    = 16u;     // 同时存在的最大组数（id 1..16）

    /**
     *  创建资源组的描述（跨模块 POD；`name` 在调用期间被复制，最长 `kMaxKeyBytes` 字节）。
     */
    struct AssetGroupDesc
    {
        std::string_view    name{};                     // 组名：合法键字符、长度 1..63、同管理器内唯一
        std::size_t         max_resident_bytes   = 0;   // 0 = 不设组级驻留上限（成员组逻辑计费：每成员修订各计一次）
        std::uint32_t       max_pending_requests = 0;   // 0 = 不设组级在途作业上限（同键合并的请求共享一个作业）
    };

    static_assert(std::is_trivially_copyable_v<AssetGroupDesc>, "AssetGroupDesc 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<AssetGroupDesc>, "AssetGroupDesc 必须标准布局");

    /**
     *  组的记账快照（只读查询结果）。
     *  `resident_bytes` 按成员组逻辑计费（同一修订对每个成员组各计一次，各组之和可大于物理驻留）。
     */
    struct AssetGroupStats
    {
        std::size_t     resident_bytes      = 0;        // 该组当前逻辑驻留字节（按成员关系计费，含待回收旧修订）
        std::uint32_t   pending_requests    = 0;        // 该组当前仍在途的异步作业数（同键合并的票据共享一个作业）
    };

    static_assert(std::is_trivially_copyable_v<AssetGroupStats>, "AssetGroupStats 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<AssetGroupStats>, "AssetGroupStats 必须标准布局");
} // namespace ID::Asset
