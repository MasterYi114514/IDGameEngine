#include "IDAsset/Runtime/AssetManager.hpp"

#include <cstdint>

#include "IDAsset/Runtime/AssetByteLease.hpp"
#include "IDAsset/Runtime/AssetReadBatch.hpp"
#include "Runtime/Cache.hpp"
#include "Runtime/ManagerState.hpp"

/**
 *  IDAsset 内部：已发布槽表查询、卸载与清空的实现，以及帧内只读批次（begin_read / resolve）。
 *
 *  不变量：
 *  1. `contains` / `is_ready` 只查已发布槽表：哨兵、保留类型、代数为 0、未分配页/越界、未存活或
 *     代数不符一律返回 false；不读文件、不隐式加载、不改变状态；
 *  2. 卸载顺序固定：先校验句柄与存活，再在有外部租约时返回 Busy（不改变任何状态），
 *     否则先解除槽映射并推进代数（或退役），再扣减驻留字节并销毁修订；
 *  3. `clear` 先做全表外部租约检查再动手：存在任一外部租约（含待回收旧修订）时返回 Busy，绝不部分清空；
 *  4. 读批次活动期间 `unload` / `clear` 返回 Busy（结构性变化）；`resolve_read` 只做句柄解码、
 *     页/槽查找与就绪/布局校验：不分配、不加锁、不增减引用、不写日志。
 */

namespace ID::Asset
{
    namespace
    {
        struct HandleTarget
        {
            std::uint32_t   type_code   = 0;
            std::uint32_t   slot        = 0;
            std::uint32_t   generation  = 0;
            Detail::HotSlot* slot_ptr   = nullptr;
        };

        // 校验句柄并定位存活槽；失败返回 false（不改状态）
        bool resolve_live_slot(Detail::ManagerState& state, AssetHandle handle, HandleTarget& target) noexcept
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
            if (generation == 0)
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
    } // namespace

    bool AssetManager::contains(AssetHandle handle) const noexcept
    {
        if (m_state == nullptr)
        {
            return false;
        }

        HandleTarget target{};
        return resolve_live_slot(*m_state, handle, target);
    }

    bool AssetManager::is_ready(AssetHandle handle) const noexcept
    {
        // P0 只有 Ready 一种存活状态；后续阶段引入预留/读取中状态后，这里另查就绪位
        if (m_state == nullptr)
        {
            return false;
        }

        HandleTarget target{};
        return resolve_live_slot(*m_state, handle, target);
    }

    Result<void> AssetManager::unload(AssetHandle handle) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::unload: Manager 未初始化");
            return AssetError::NotInitialized;
        }

        Detail::ManagerState& state = *m_state;
        if (Detail::is_structural_change_blocked(state))
        {
            Detail::set_error_text("ID::Asset::AssetManager::unload: 读批次进行中，拒绝结构性变化");
            return AssetError::Busy;
        }
        HandleTarget target{};
        if (!resolve_live_slot(state, handle, target))
        {
            Detail::set_error_text("ID::Asset::AssetManager::unload: 句柄无效、已释放或代数不符");
            return AssetError::InvalidHandle;
        }

        Detail::HotSlot& slot = *target.slot_ptr;
        Detail::Revision* revision = slot.revision;
        if (revision == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::unload: 槽位没有修订");
            return AssetError::InvalidHandle;
        }
        if (revision->strong_count.load(std::memory_order_acquire) != 1u)
        {
            Detail::set_error_text("ID::Asset::AssetManager::unload: 仍有外部租约，拒绝卸载");
            return AssetError::Busy;
        }

        Detail::TypePool* pool = state.pools[target.type_code];
        const std::size_t removed_size = revision->size;
        pool->free_slot(target.slot, slot);
        if (state.resident_bytes >= removed_size)
        {
            state.resident_bytes -= removed_size;
        }
        else
        {
            state.resident_bytes = 0;
        }
        Detail::revision_clear_groups(state, *revision);
        Detail::cache_remove_slot(state.cache, target.type_code, target.slot, target.generation);
        Detail::destroy_revision(revision);
        Detail::reclaim_retired_revisions(state);
        return Result<void>::success();
    }

    Result<void> AssetManager::clear() noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::clear: Manager 未初始化");
            return AssetError::NotInitialized;
        }

        Detail::ManagerState& state = *m_state;
        if (Detail::is_structural_change_blocked(state))
        {
            Detail::set_error_text("ID::Asset::AssetManager::clear: 读批次进行中，拒绝结构性变化");
            return AssetError::Busy;
        }
        if (Detail::state_has_outstanding_leases(state))
        {
            Detail::set_error_text("ID::Asset::AssetManager::clear: 存在外部租约，拒绝清空");
            return AssetError::Busy;
        }

        for (std::uint32_t code = 0; code < kTypeCodeCount; ++code)
        {
            Detail::TypePool* pool = state.pools[code];
            if (pool != nullptr)
            {
                pool->clear_all(state);
            }
        }
        Detail::reclaim_retired_revisions(state);
        Detail::cache_clear(state.cache);
        // 清空后驻留字节与组驻留应已归零；防御性复位只在记账出现偏差时生效
        state.resident_bytes = 0;
        for (std::uint32_t index = 0; index < kMaxAssetGroups; ++index)
        {
            state.groups[index].resident_bytes = 0;
        }
        return Result<void>::success();
    }

    Result<AssetByteLease> AssetManager::acquire_bytes(AssetHandle handle) noexcept
    {
        const Detail::LeaseOutcome outcome = Detail::retain_lease_any(handle, nullptr);
        if (outcome.error != AssetError::None)
        {
            return outcome.error;
        }
        return AssetByteLease(handle, outcome.payload);
    }

    Result<AssetByteLease> AssetByteLease::clone() const noexcept
    {
        if (m_revision == nullptr)
        {
            return AssetError::InvalidHandle;
        }
        const Detail::LeaseOutcome outcome = Detail::retain_lease_any(m_handle, m_revision);
        if (outcome.error != AssetError::None)
        {
            return outcome.error;
        }
        return AssetByteLease(m_handle, outcome.payload);
    }

    Result<AssetReadBatch> AssetManager::begin_read() noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::begin_read: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (!state.is_started)
        {
            Detail::set_error_text("ID::Asset::AssetManager::begin_read: 尚未 start/冻结，不能开启读批次");
            return AssetError::Busy;
        }
        if (state.read_batch_active)
        {
            Detail::set_error_text("ID::Asset::AssetManager::begin_read: 已有活动读批次（同一时刻只允许一个）");
            return AssetError::Busy;
        }
        ++state.read_batch_epoch;
        if (state.read_batch_epoch == 0u)
        {
            state.read_batch_epoch = 1u;        // 序号回绕保护：0 不作有效令牌
        }
        state.read_batch_active = true;
        return AssetReadBatch(this, state.read_batch_epoch);
    }

    namespace Detail
    {
        void end_read_batch(void* owner, std::uint64_t epoch) noexcept
        {
            if (owner == nullptr)
            {
                return;
            }
            AssetManager* manager = static_cast<AssetManager*>(owner);
            ManagerState* state = ManagerAccess::state(*manager);
            if (state == nullptr)
            {
                return;
            }
            if (state->read_batch_active && state->read_batch_epoch == epoch)
            {
                state->read_batch_active = false;
            }
        }

        ResolvePayload resolve_read(const AssetReadBatch& batch, AssetHandle handle,
            std::uint32_t type_code, std::uint16_t layout_index, std::uint32_t view_version) noexcept
        {
            ResolvePayload outcome{};
            void* owner = ReadBatchAccess::owner(batch);
            if (owner == nullptr)
            {
                outcome.error = AssetError::InvalidData;
                return outcome;
            }
            AssetManager* manager = static_cast<AssetManager*>(owner);
            ManagerState* state = ManagerAccess::state(*manager);
            if (state == nullptr)
            {
                outcome.error = AssetError::NotInitialized;
                return outcome;
            }
            if (!state->read_batch_active || state->read_batch_epoch != ReadBatchAccess::epoch(batch))
            {
                outcome.error = AssetError::InvalidData;
                return outcome;
            }
            if (!handle.is_valid())
            {
                outcome.error = AssetError::InvalidHandle;
                return outcome;
            }
            const AssetTypeUINT handle_type = type_of(handle);
            if (!is_valid_type_code(handle_type))
            {
                outcome.error = AssetError::InvalidHandle;
                return outcome;
            }
            if (static_cast<std::uint32_t>(handle_type) != type_code)
            {
                outcome.error = AssetError::TypeMismatch;
                return outcome;
            }
            const std::uint32_t generation = generation_of(handle);
            if (generation == 0u || type_code >= kTypeCodeCount)
            {
                outcome.error = AssetError::InvalidHandle;
                return outcome;
            }
            TypePool* pool = state->pools[type_code];
            if (pool == nullptr)
            {
                outcome.error = AssetError::InvalidHandle;
                return outcome;
            }
            HotSlot* slot = pool->try_find(slot_of(handle), generation);
            if (slot == nullptr || slot->revision == nullptr)
            {
                outcome.error = AssetError::InvalidHandle;
                return outcome;
            }
            Revision* revision = slot->revision;
            if (slot->layout_index != layout_index || revision->view_version != view_version)
            {
                outcome.error = AssetError::LayoutMismatch;
                return outcome;
            }
            if (revision->type_code != type_code)
            {
                outcome.error = AssetError::InvalidHandle;
                return outcome;
            }
            outcome.data = revision->data;
            outcome.size = revision->size;
            outcome.error = AssetError::None;
            return outcome;
        }
    } // namespace Detail
} // namespace ID::Asset
