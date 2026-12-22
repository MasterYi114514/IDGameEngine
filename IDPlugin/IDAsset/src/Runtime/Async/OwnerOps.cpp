#include "IDAsset/Runtime/AssetManager.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Runtime/AssetGroup.hpp"
#include "IDAsset/Runtime/LoadOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"
#include "Runtime/Async/StageApi.hpp"
#include "Runtime/Cache.hpp"
#include "Runtime/ManagerState.hpp"
#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：热重载、按预算回收与资源组维护的所有者线程实现。
 *
 *  不变量：
 *  1. `reload` 只换槽位的修订指针：句柄类型/槽号/代数与布局索引不变；新修订只由槽持有 1 份引用；
 *     旧修订的槽引用撤销后，仍有租约/票据引用则进入 `retired_revisions` 且继续计入驻留与组预算，
 *     最后一个引用释放后由安全点回收；失败保留旧修订。
 *  2. 热重载的版本序（`work_sequence`）递增：发布中的异步作业若发现同键缓存已指向不旧于自己的修订，
 *     直接复用并丢弃暂存，旧任务不能覆盖新修订；重载同时移除该槽旧指纹的缓存条目并按新指纹重建。
 *  3. `trim_to_budget` 与 `release_group` 都先检查后动手：有外部租约或在途/借用的数据绝不强删，
 *     `release_group` 任一成员不满足即整体 `Busy`，不产生部分释放。
 *  4. 组记账：修订可同时是多个具名组的成员（`Revision::group_mask` 位集合，跨组在途合并与缓存复用
 *     产生）；组驻留按成员组逻辑各计一次，含该组待回收旧修订直到实际销毁才扣减，全局驻留仍按数据
 *     只计一次；组在途计数统计该组尚未结算的在途作业数（同键合并的请求共享一个作业）。
 *     `release_group` 只撤该组的成员关系，组位集合清空时才卸载槽位；`assign_group` 对单归属/默认组
 *     做真实迁移（目的地预算检查与来源扣减），对多成员修订返回 `Busy`、不隐式移动其它组的成员关系。
 *  5. 全部入口限所有者线程；读批次活动期间 `reload` / `trim_to_budget` / `release_group` 返回 `Busy`，
 *     `assign_group` 只改记账不改修订或数据，允许在批次内调用。
 */

namespace ID::Asset
{
    namespace
    {
        struct LiveSlotTarget
        {
            std::uint32_t           type_code   = 0;
            std::uint32_t           slot        = 0;
            std::uint32_t           generation  = 0;
            Detail::HotSlot*        slot_ptr    = nullptr;
        };

        bool resolve_live_slot(Detail::ManagerState& state, AssetHandle handle, LiveSlotTarget& target) noexcept
        {
            if (!handle.is_valid())
            {
                return false;
            }
            const AssetTypeUINT type_code = type_of(handle);
            if (!is_valid_type_code(type_code))
            {
                return false;
            }
            const std::uint32_t generation = generation_of(handle);
            if (generation == 0u)
            {
                return false;
            }
            const std::uint32_t type_index = static_cast<std::uint32_t>(type_code);
            Detail::TypePool* pool = state.pools[type_index];
            if (pool == nullptr)
            {
                return false;
            }
            const std::uint32_t slot_index = slot_of(handle);
            Detail::HotSlot* slot = pool->try_find(slot_index, generation);
            if (slot == nullptr || slot->revision == nullptr)
            {
                return false;
            }
            target.type_code = type_index;
            target.slot = slot_index;
            target.generation = generation;
            target.slot_ptr = slot;
            return true;
        }

        void copy_fixed(char* destination, std::size_t capacity, std::string_view text) noexcept
        {
            if (destination == nullptr || capacity == 0)
            {
                return;
            }
            const std::size_t max_length = capacity - 1u;
            const std::size_t length = (text.size() < max_length) ? text.size() : max_length;
            if (length > 0 && text.data() != nullptr)
            {
                std::memcpy(destination, text.data(), length);
            }
            destination[length] = '\0';
        }

        bool fixed_equals(const char* fixed, std::string_view text) noexcept
        {
            if (fixed == nullptr)
            {
                return text.empty();
            }
            const std::size_t length = std::strlen(fixed);
            return length == text.size() && (length == 0 || std::memcmp(fixed, text.data(), length) == 0);
        }
    } // namespace

    Result<AssetGroupId> AssetManager::create_group(const AssetGroupDesc& desc) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::create_group: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (state.is_draining)
        {
            Detail::set_error_text("ID::Asset::AssetManager::create_group: 关停进行中（Draining），拒绝创建资源组");
            return AssetError::Busy;
        }
        if (!is_valid_key(desc.name))
        {
            Detail::set_error_text("ID::Asset::AssetManager::create_group: 组名非法（合法键字符，长度 1..63）");
            return AssetError::InvalidData;
        }
        for (std::uint32_t index = 0; index < state.group_count; ++index)
        {
            if (fixed_equals(state.groups[index].name, desc.name))
            {
                Detail::set_error_text("ID::Asset::AssetManager::create_group: 组名已存在");
                return AssetError::InvalidData;
            }
        }
        if (state.group_count >= kMaxAssetGroups)
        {
            Detail::set_error_text("ID::Asset::AssetManager::create_group: 资源组数量已达上限");
            return AssetError::CapacityExceeded;
        }
        Detail::GroupRecord& record = state.groups[state.group_count];
        record = Detail::GroupRecord{};
        record.used = true;
        copy_fixed(record.name, sizeof(record.name), desc.name);
        record.max_resident_bytes = desc.max_resident_bytes;
        record.max_pending_requests = desc.max_pending_requests;
        ++state.group_count;
        return static_cast<AssetGroupId>(state.group_count);
    }

    Result<AssetGroupStats> AssetManager::group_stats(AssetGroupId group) const noexcept
    {
        if (m_state == nullptr)
        {
            return AssetError::NotInitialized;
        }
        if (!Detail::group_is_valid(*m_state, group) || group == kAssetGroupDefault)
        {
            return AssetError::InvalidData;
        }
        const Detail::GroupRecord& record = m_state->groups[group - 1u];
        AssetGroupStats stats{};
        stats.resident_bytes = record.resident_bytes;
        stats.pending_requests = record.pending_requests;
        return stats;
    }

    Result<void> AssetManager::assign_group(AssetHandle handle, AssetGroupId group) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::assign_group: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (group != kAssetGroupDefault && !Detail::group_is_valid(state, group))
        {
            Detail::set_error_text("ID::Asset::AssetManager::assign_group: 资源组 id 非法或未创建");
            return AssetError::InvalidData;
        }
        LiveSlotTarget target{};
        if (!resolve_live_slot(state, handle, target))
        {
            Detail::set_error_text("ID::Asset::AssetManager::assign_group: 句柄无效、已释放或代数不符");
            return AssetError::InvalidHandle;
        }
        Detail::Revision* revision = target.slot_ptr->revision;
        if (revision == nullptr)
        {
            return AssetError::InvalidHandle;
        }
        const std::uint16_t current_mask = revision->group_mask;
        std::uint32_t member_count = 0u;
        for (std::uint32_t index = 1u; index <= kMaxAssetGroups; ++index)
        {
            if (Detail::group_mask_has(current_mask, index))
            {
                ++member_count;
            }
        }
        if (member_count > 1u)
        {
            // 多成员修订（跨组合并/复用产生）不做隐式迁移：不把其它组的成员关系一并移走
            Detail::set_error_text("ID::Asset::AssetManager::assign_group: 修订同时归属多个具名组，拒绝隐式迁移（Busy）");
            return AssetError::Busy;
        }
        if (group == kAssetGroupDefault)
        {
            if (current_mask == 0u)
            {
                return Result<void>::success();
            }
            // 单归属 → 默认组：撤掉唯一具名成员关系并扣减该组记账
            Detail::revision_clear_groups(state, *revision);
            return Result<void>::success();
        }
        if (current_mask == Detail::group_mask_bit(group))
        {
            return Result<void>::success();
        }
        const Detail::GroupRecord& destination = state.groups[group - 1u];
        if (destination.used && destination.max_resident_bytes != 0
            && (destination.resident_bytes > destination.max_resident_bytes
                || revision->size > destination.max_resident_bytes - destination.resident_bytes))
        {
            Detail::set_error_text("ID::Asset::AssetManager::assign_group: 目标组驻留预算不足");
            return AssetError::OutOfBudget;
        }
        // 真实迁移：先撤原成员关系（若有）并扣减，再计入目标组
        Detail::revision_clear_groups(state, *revision);
        Detail::revision_add_group(state, *revision, group);
        return Result<void>::success();
    }

    Result<void> AssetManager::release_group(AssetGroupId group) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::release_group: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (Detail::is_structural_change_blocked(state))
        {
            Detail::set_error_text("ID::Asset::AssetManager::release_group: 读批次进行中，拒绝结构性变化");
            return AssetError::Busy;
        }
        if (group == kAssetGroupDefault || !Detail::group_is_valid(state, group))
        {
            Detail::set_error_text("ID::Asset::AssetManager::release_group: 组 id 非法、未创建或为默认组");
            return AssetError::InvalidData;
        }
        Detail::GroupRecord& record = state.groups[group - 1u];
        if (!record.used)
        {
            Detail::set_error_text("ID::Asset::AssetManager::release_group: 组未创建");
            return AssetError::InvalidData;
        }
        if (record.pending_requests != 0u)
        {
            Detail::set_error_text("ID::Asset::AssetManager::release_group: 该组仍有在途异步请求，拒绝释放");
            return AssetError::Busy;
        }
        // 先回收无引用的待回收旧修订；仍有引用的成员旧修订拒绝释放（不产生部分释放）
        Detail::reclaim_retired_revisions(state);
        for (Detail::Revision* revision = state.retired_revisions; revision != nullptr; revision = revision->retired_next)
        {
            if (Detail::revision_has_group(*revision, group)
                && revision->strong_count.load(std::memory_order_acquire) != 0u)
            {
                Detail::set_error_text("ID::Asset::AssetManager::release_group: 该组旧修订仍被借用，拒绝释放");
                return AssetError::Busy;
            }
        }

        // 第一遍：任一成员仍有外部租约则整体返回 Busy（不产生部分释放）
        for (std::uint32_t code = 0; code < kTypeCodeCount; ++code)
        {
            Detail::TypePool* pool = state.pools[code];
            if (pool == nullptr)
            {
                continue;
            }
            const std::uint32_t high = pool->slot_high_water();
            for (std::uint32_t slot_index = 0; slot_index < high; ++slot_index)
            {
                Detail::HotSlot* slot = pool->slot_at(slot_index);
                if (slot == nullptr || slot->state != Detail::SlotState::Ready || slot->revision == nullptr)
                {
                    continue;
                }
                if (Detail::revision_has_group(*slot->revision, group)
                    && slot->revision->strong_count.load(std::memory_order_acquire) != 1u)
                {
                    Detail::set_error_text("ID::Asset::AssetManager::release_group: 该组资源仍有外部租约，拒绝释放");
                    return AssetError::Busy;
                }
            }
        }

        // 第二遍：只撤本组的成员关系；仍属其它组的修订保留槽位与数据，最后一位成员释放时才卸载
        for (std::uint32_t code = 0; code < kTypeCodeCount; ++code)
        {
            Detail::TypePool* pool = state.pools[code];
            if (pool == nullptr)
            {
                continue;
            }
            const std::uint32_t high = pool->slot_high_water();
            for (std::uint32_t slot_index = 0; slot_index < high; ++slot_index)
            {
                Detail::HotSlot* slot = pool->slot_at(slot_index);
                if (slot == nullptr || slot->state != Detail::SlotState::Ready || slot->revision == nullptr)
                {
                    continue;
                }
                Detail::Revision* revision = slot->revision;
                if (!Detail::revision_has_group(*revision, group))
                {
                    continue;
                }
                const std::uint32_t generation = slot->generation;
                Detail::revision_remove_group(state, *revision, group);
                if (Detail::revision_has_any_group(*revision))
                {
                    continue;       // 仍由其它具名组持有：槽位可继续 contains/acquire
                }
                pool->free_slot(slot_index, *slot);
                if (state.resident_bytes >= revision->size)
                {
                    state.resident_bytes -= revision->size;
                }
                else
                {
                    state.resident_bytes = 0;
                }
                Detail::revision_clear_groups(state, *revision);
                Detail::cache_remove_slot(state.cache, code, slot_index, generation);
                Detail::destroy_revision(revision);
            }
        }
        Detail::reclaim_retired_revisions(state);
        record.resident_bytes = 0;
        return Result<void>::success();
    }

    Result<void> AssetManager::trim_to_budget(std::size_t target_resident_bytes) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::trim_to_budget: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (Detail::is_structural_change_blocked(state))
        {
            Detail::set_error_text("ID::Asset::AssetManager::trim_to_budget: 读批次进行中，拒绝结构性变化");
            return AssetError::Busy;
        }
        Detail::reclaim_retired_revisions(state);
        if (state.resident_bytes <= target_resident_bytes)
        {
            return Result<void>::success();
        }

        // 固定扫描顺序（类型编号升序、槽号升序）回收无外部租约的槽位；不记录访问热度、不做 LRU
        for (std::uint32_t code = 0; code < kTypeCodeCount && state.resident_bytes > target_resident_bytes; ++code)
        {
            Detail::TypePool* pool = state.pools[code];
            if (pool == nullptr)
            {
                continue;
            }
            const std::uint32_t high = pool->slot_high_water();
            for (std::uint32_t slot_index = 0;
                 slot_index < high && state.resident_bytes > target_resident_bytes; ++slot_index)
            {
                Detail::HotSlot* slot = pool->slot_at(slot_index);
                if (slot == nullptr || slot->state != Detail::SlotState::Ready || slot->revision == nullptr)
                {
                    continue;
                }
                Detail::Revision* revision = slot->revision;
                if (revision->strong_count.load(std::memory_order_acquire) != 1u)
                {
                    continue;       // 有外部租约/票据持有：不强删
                }
                const std::uint32_t generation = slot->generation;
                pool->free_slot(slot_index, *slot);
                if (state.resident_bytes >= revision->size)
                {
                    state.resident_bytes -= revision->size;
                }
                else
                {
                    state.resident_bytes = 0;
                }
                Detail::revision_clear_groups(state, *revision);
                Detail::cache_remove_slot(state.cache, code, slot_index, generation);
                Detail::destroy_revision(revision);
            }
        }
        Detail::reclaim_retired_revisions(state);
        if (state.resident_bytes <= target_resident_bytes)
        {
            return Result<void>::success();
        }
        Detail::set_error_text("ID::Asset::AssetManager::trim_to_budget: 仍有被租约持有的驻留数据，未达到目标预算");
        return AssetError::OutOfBudget;
    }

    Result<void> AssetManager::reload(AssetHandle handle, std::string_view relative_path, LoadOptions options,
                                      SelectOptions select) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (state.is_draining)
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: 关停进行中（Draining），拒绝热重载");
            return AssetError::Busy;
        }
        if (Detail::is_structural_change_blocked(state))
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: 读批次进行中，拒绝结构性变化");
            return AssetError::Busy;
        }
        if (!Storage::is_valid_relative_path(relative_path)
            || relative_path.size() > Storage::kMaxResolvedPathBytes)
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: 相对路径违反路径策略或不是合法 UTF-8");
            return AssetError::InvalidData;
        }
        if (!is_valid_variant(select.variant))
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: variant 键非法");
            return AssetError::InvalidData;
        }
        if (!select.format_key.empty() && !is_valid_key(select.format_key))
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: format_key 键非法");
            return AssetError::InvalidData;
        }
        if (state.mount_count == 0u)
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: 尚未挂载任何挂载根");
            return AssetError::IoError;
        }
        const AssetError freeze_error = Detail::ensure_started_frozen(state);
        if (freeze_error != AssetError::None)
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: 注册表冻结失败（扩展 TypeCode 耗尽）");
            return freeze_error;
        }
        if (state.registry == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: 注册表不可用");
            return AssetError::UnknownFormat;
        }

        LiveSlotTarget target{};
        if (!resolve_live_slot(state, handle, target))
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: 句柄无效、已释放或代数不符");
            return AssetError::InvalidHandle;
        }
        Detail::HotSlot& slot = *target.slot_ptr;
        Detail::Revision* old_revision = slot.revision;
        if (old_revision == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::reload: 槽位没有修订");
            return AssetError::InvalidHandle;
        }
        const std::uint32_t view_version = old_revision->view_version;
        const std::uint16_t layout_index = slot.layout_index;
        const std::uint16_t group_mask = old_revision->group_mask;

        char path_buffer[Storage::kMaxResolvedPathBytes + 1] = {};
        std::memcpy(path_buffer, relative_path.data(), relative_path.size());
        path_buffer[relative_path.size()] = '\0';
        char variant_buffer[kMaxVariantBytes + 1] = {};
        copy_fixed(variant_buffer, sizeof(variant_buffer), select.variant);
        char format_buffer[kMaxKeyBytes + 1] = {};
        copy_fixed(format_buffer, sizeof(format_buffer), select.format_key);

        Detail::StageInput input{};
        input.relative_path = path_buffer;
        input.type_code = target.type_code;
        input.layout_index = layout_index;
        input.view_version = view_version;
        input.variant = variant_buffer;
        input.format_key = format_buffer;
        input.policy_codec = nullptr;       // 热重载只支持运行时注册表可解析的来源
        input.source_budget = Detail::compute_source_budget(state, options.max_bytes);
        input.allow_owner_only_callbacks = true;    // 所有者线程：允许 OwnerThreadOnly 自定义回调与 destroy

        Detail::StageResult staged{};
        const AssetError stage_error = Detail::stage_file_payload(state, input, staged);
        if (stage_error != AssetError::None)
        {
            Detail::release_payload_storage(staged.storage);    // 失败路径确保暂存与外部 destroy 恰好释放一次
            Detail::set_error_text("ID::Asset::AssetManager::reload: 源文件读取/选路/解码失败，保留旧修订");
            return stage_error;
        }

        // 预算含旧修订：resident_bytes 已计入旧修订（槽持有或待回收）
        if (state.resident_bytes > state.max_resident_bytes
            || staged.storage.size > state.max_resident_bytes - state.resident_bytes)
        {
            Detail::release_payload_storage(staged.storage);
            Detail::set_error_text("ID::Asset::AssetManager::reload: 超过驻留字节预算（含旧修订），保留旧修订");
            return AssetError::OutOfBudget;
        }
        for (std::uint32_t member = 1u; member <= kMaxAssetGroups; ++member)
        {
            if (!Detail::group_mask_has(group_mask, member))
            {
                continue;
            }
            const Detail::GroupRecord& group = state.groups[member - 1u];
            if (group.used && group.max_resident_bytes != 0
                && (group.resident_bytes > group.max_resident_bytes
                    || staged.storage.size > group.max_resident_bytes - group.resident_bytes))
            {
                Detail::release_payload_storage(staged.storage);
                Detail::set_error_text("ID::Asset::AssetManager::reload: 超过该组驻留预算（含旧修订），保留旧修订");
                return AssetError::OutOfBudget;
            }
        }

        Detail::Revision* revision = new (std::nothrow) Detail::Revision{};
        if (revision == nullptr)
        {
            Detail::release_payload_storage(staged.storage);
            Detail::set_error_text("ID::Asset::AssetManager::reload: 修订节点分配失败");
            return AssetError::OutOfBudget;
        }
        revision->raw_allocation = staged.storage.raw_allocation;
        revision->alignment = staged.storage.alignment;
        revision->owner = staged.storage.owner;
        revision->owner_destroy = staged.storage.owner_destroy;
        revision->data = (staged.storage.data != nullptr)
            ? staged.storage.data
            : static_cast<const void*>(&Detail::kEmptyPayloadByte);
        revision->size = staged.storage.size;
        revision->type_code = target.type_code;
        revision->view_version = view_version;
        revision->work_sequence = state.next_work_sequence++;
        revision->strong_count.store(1u, std::memory_order_relaxed);       // 新修订只由槽持有
        staged.storage = Detail::PayloadStorage{};

        slot.revision = revision;
        state.resident_bytes += revision->size;
        if (group_mask != 0u)
        {
            Detail::revision_set_groups(state, *revision, group_mask);
        }

        // 旧修订：撤销槽引用；仍被租约/票据借用则入待回收链，最后一个引用释放后由安全点销毁并扣账
        const std::uint32_t previous = old_revision->strong_count.fetch_sub(1u, std::memory_order_acq_rel);
        if (previous <= 1u)
        {
            if (state.resident_bytes >= old_revision->size)
            {
                state.resident_bytes -= old_revision->size;
            }
            else
            {
                state.resident_bytes = 0;
            }
            Detail::revision_clear_groups(state, *old_revision);
            Detail::destroy_revision(old_revision);
        }
        else
        {
            old_revision->retired_next = state.retired_revisions;
            state.retired_revisions = old_revision;
        }

        // 缓存：移除该槽旧指纹条目并按新结果重建（避免旧内容命中新修订）
        Detail::cache_remove_slot(state.cache, target.type_code, target.slot, target.generation);
        Detail::CacheKey cache_key{};
        cache_key.source_path = std::string_view(staged.source_path, staged.source_path_length);
        cache_key.type_key = std::string_view(staged.type_key);
        cache_key.layout_key = std::string_view(staged.layout_key);
        cache_key.format_key = std::string_view(staged.format_key);
        cache_key.variant = std::string_view(variant_buffer);
        cache_key.codec_id = std::string_view(staged.codec_id);
        cache_key.codec_version = staged.codec_version;
        cache_key.type_code = target.type_code;
        cache_key.layout_index = layout_index;
        cache_key.view_version = view_version;
        cache_key.source_fingerprint = staged.source_fingerprint;
        cache_key.source_size = staged.source_size;
        cache_key.options = options;
        if (cache_key.source_path.size() > 0)
        {
            (void)Detail::cache_insert(state.cache, cache_key, target.type_code, layout_index,
                view_version, target.slot, target.generation);
        }
        return Result<void>::success();
    }
} // namespace ID::Asset
