#include "Runtime/ManagerState.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

#include "IDAsset/Runtime/AssetGroup.hpp"
#include "Registry/BuiltinFormats.hpp"
#include "Runtime/Async/AsyncEngine.hpp"

/**
 *  IDAsset 内部：分页槽表、通用 CPU 负载存储与受检提交路径的实现。
 *
 *  失败回滚约定：
 *  - 页、空闲链、修订节点与字节缓冲全部用 `new (std::nothrow)` 分配，失败以返回码表达；
 *  - 外部存储的 owner+destroy 在所有权转移后恰好调用一次（成功则随修订销毁，失败则立即释放）；
 *  - 槽分配只在页与候选槽就绪后才写槽字段，失败不留下可见槽；
 *  - 修订发布后由槽持有强引用；失败路径销毁尚未发布的修订与载荷，预算不记账。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        std::uint32_t clamp_free_capacity(std::uint32_t requested, std::uint32_t max_slots) noexcept
        {
            return requested > max_slots ? max_slots : requested;
        }
    } // namespace

    void release_payload_storage(PayloadStorage& storage) noexcept
    {
        if (storage.owner != nullptr)
        {
            if (storage.owner_destroy != nullptr)
            {
                storage.owner_destroy(storage.owner);
            }
        }
        else if (storage.raw_allocation != nullptr)
        {
            delete[] storage.raw_allocation;
        }
        storage = PayloadStorage{};
    }

    void destroy_revision(Revision* revision) noexcept
    {
        if (revision == nullptr)
        {
            return;
        }

        if (revision->owner != nullptr)
        {
            if (revision->owner_destroy != nullptr)
            {
                revision->owner_destroy(revision->owner);
            }
        }
        else if (revision->raw_allocation != nullptr)
        {
            delete[] revision->raw_allocation;
        }
        delete revision;
    }

    AssetError copy_payload_storage(const void* data, std::size_t size, std::size_t alignment,
                                    PayloadStorage& out) noexcept
    {
        out = PayloadStorage{};
        if (!is_valid_payload_alignment(alignment))
        {
            return AssetError::InvalidData;
        }
        if (size > 0 && data == nullptr)
        {
            return AssetError::InvalidData;
        }
        out.alignment = alignment;
        out.size = size;
        if (size == 0)
        {
            out.data = nullptr;
            return AssetError::None;
        }

        if (is_size_add_overflow(size, alignment - 1u))
        {
            return AssetError::InvalidData;
        }
        const std::size_t total_bytes = size + (alignment - 1u);
        std::byte* raw = new (std::nothrow) std::byte[total_bytes];
        if (raw == nullptr)
        {
            return AssetError::OutOfBudget;
        }

        void* pointer = raw;
        std::size_t space = total_bytes;
        void* aligned = std::align(alignment, size, pointer, space);
        if (aligned == nullptr)
        {
            delete[] raw;
            return AssetError::OutOfBudget;
        }
        std::memcpy(aligned, data, size);
        out.raw_allocation = raw;
        out.data = aligned;
        return AssetError::None;
    }

    void TypePool::initialize(std::uint32_t type_code, std::uint32_t max_slots, std::uint32_t max_generation,
                              std::uint32_t generation_floor) noexcept
    {
        m_type_code = type_code;
        m_max_slots = max_slots;
        m_max_generation = max_generation;
        m_generation_floor = generation_floor;
    }

    Page* TypePool::ensure_page(std::uint32_t page_index) noexcept
    {
        // 页只按 next_slot 的顺序生成，page_index 必须等于当前页数
        if (page_index != m_page_count)
        {
            return nullptr;
        }

        if (page_index >= m_page_capacity)
        {
            std::uint32_t new_capacity = m_page_capacity == 0 ? 4u : m_page_capacity * 2u;
            const std::uint32_t max_pages = kMaxSlotsPerType / kSlotsPerPage;
            if (new_capacity < m_page_capacity || new_capacity > max_pages)
            {
                new_capacity = max_pages;
            }
            if (new_capacity <= page_index)
            {
                return nullptr;
            }

            Page** new_pages = new (std::nothrow) Page*[new_capacity];
            if (new_pages == nullptr)
            {
                return nullptr;
            }

            for (std::uint32_t i = 0; i < m_page_count; ++i)
            {
                new_pages[i] = m_pages[i];
            }
            delete[] m_pages;
            m_pages = new_pages;
            m_page_capacity = new_capacity;
        }

        Page* page = new (std::nothrow) Page;
        if (page == nullptr)
        {
            return nullptr;
        }

        for (std::uint32_t i = 0; i < kSlotsPerPage; ++i)
        {
            HotSlot& slot = page->slots[i];
            slot.generation = m_generation_floor;
            slot.layout_index = 0;
            slot.state = SlotState::Free;
            slot.flags = 0;
            slot.revision = nullptr;
        }

        m_pages[page_index] = page;
        m_page_count = page_index + 1u;
        return page;
    }

    bool TypePool::push_free(std::uint32_t slot_index) noexcept
    {
        if (m_free_count == m_free_capacity)
        {
            const std::uint32_t grown = m_free_capacity == 0 ? 16u : m_free_capacity * 2u;
            if (grown < m_free_capacity)
            {
                return false;
            }
            const std::uint32_t new_capacity = clamp_free_capacity(grown, m_max_slots);
            if (new_capacity <= m_free_capacity)
            {
                return false;
            }

            std::uint32_t* new_free = new (std::nothrow) std::uint32_t[new_capacity];
            if (new_free == nullptr)
            {
                return false;
            }
            for (std::uint32_t i = 0; i < m_free_count; ++i)
            {
                new_free[i] = m_free_slots[i];
            }
            delete[] m_free_slots;
            m_free_slots = new_free;
            m_free_capacity = new_capacity;
        }

        m_free_slots[m_free_count] = slot_index;
        ++m_free_count;
        return true;
    }

    HotSlot* TypePool::try_find(std::uint32_t slot_index, std::uint32_t generation) noexcept
    {
        if (slot_index >= m_next_slot)
        {
            return nullptr;
        }

        const std::uint32_t page_index = slot_index >> kPageShift;
        if (page_index >= m_page_count)
        {
            return nullptr;
        }

        HotSlot& slot = m_pages[page_index]->slots[slot_index & kPageOffsetMask];
        if (slot.state != SlotState::Ready || slot.revision == nullptr)
        {
            return nullptr;
        }
        if (slot.generation != generation)
        {
            return nullptr;
        }
        return &slot;
    }

    HotSlot* TypePool::slot_at(std::uint32_t slot_index) noexcept
    {
        if (slot_index >= m_next_slot)
        {
            return nullptr;
        }
        const std::uint32_t page_index = slot_index >> kPageShift;
        if (page_index >= m_page_count)
        {
            return nullptr;
        }
        return &m_pages[page_index]->slots[slot_index & kPageOffsetMask];
    }

    SlotAllocStatus TypePool::allocate(std::uint16_t layout_index, Revision* revision,
                                       std::uint32_t& out_slot, std::uint32_t& out_generation) noexcept
    {
        for (;;)
        {
            std::uint32_t slot_index = 0;
            HotSlot* slot = nullptr;

            if (m_free_count > 0)
            {
                slot_index = m_free_slots[m_free_count - 1u];
                --m_free_count;
                const std::uint32_t page_index = slot_index >> kPageShift;
                if (page_index >= m_page_count)
                {
                    // 空闲链不应出现未分配页的槽；保守退役该下标
                    continue;
                }
                slot = &m_pages[page_index]->slots[slot_index & kPageOffsetMask];
            }
            else
            {
                if (m_next_slot >= m_max_slots)
                {
                    return SlotAllocStatus::CapacityExceeded;
                }

                const std::uint32_t page_index = m_next_slot >> kPageShift;
                if (page_index >= m_page_count)
                {
                    if (ensure_page(page_index) == nullptr)
                    {
                        return SlotAllocStatus::OutOfBudget;
                    }
                }

                slot_index = m_next_slot;
                ++m_next_slot;
                slot = &m_pages[page_index]->slots[slot_index & kPageOffsetMask];
            }

            // 代数耗尽的候选槽永久退役，绝不回绕
            if (slot->generation == 0 || slot->generation > m_max_generation)
            {
                slot->generation = 0;
                slot->layout_index = 0;
                slot->state = SlotState::Retired;
                slot->flags = 0;
                slot->revision = nullptr;
                continue;
            }

            // 发布：先写修订与布局，最后置 Ready（单所有者线程；为后续读批次留出明确的发布点）
            slot->layout_index = layout_index;
            slot->flags = 0;
            slot->revision = revision;
            slot->state = SlotState::Ready;
            out_slot = slot_index;
            out_generation = slot->generation;
            return SlotAllocStatus::Ok;
        }
    }

    void TypePool::free_slot(std::uint32_t slot_index, HotSlot& slot) noexcept
    {
        // 先解除查找映射，再推进代数并回收
        slot.revision = nullptr;
        slot.layout_index = 0;
        slot.flags = 0;

        if (slot.generation == 0 || slot.generation >= m_max_generation)
        {
            // 达到最大代数（或已无效）：槽永久退役，绝不回绕
            slot.generation = 0;
            slot.state = SlotState::Retired;
            return;
        }

        const std::uint32_t next_generation = slot.generation + 1u;
        slot.generation = next_generation;
        slot.state = SlotState::Free;

        if (!push_free(slot_index))
        {
            // 空闲链扩容失败：槽就地退役（不泄漏、不复用代数；后续分配按容量不足报告）
            slot.generation = 0;
            slot.state = SlotState::Retired;
        }
    }

    bool TypePool::has_outstanding_leases() const noexcept
    {
        for (std::uint32_t p = 0; p < m_page_count; ++p)
        {
            const Page* page = m_pages[p];
            for (std::uint32_t i = 0; i < kSlotsPerPage; ++i)
            {
                const HotSlot& slot = page->slots[i];
                if (slot.state == SlotState::Ready && slot.revision != nullptr)
                {
                    if (slot.revision->strong_count.load(std::memory_order_acquire) != 1u)
                    {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    void TypePool::clear_all(ManagerState& state) noexcept
    {
        for (std::uint32_t p = 0; p < m_page_count; ++p)
        {
            Page* page = m_pages[p];
            for (std::uint32_t i = 0; i < kSlotsPerPage; ++i)
            {
                HotSlot& slot = page->slots[i];
                if (slot.state != SlotState::Ready)
                {
                    continue;
                }

                const std::uint32_t slot_index = (p << kPageShift) + i;
                Revision* revision = slot.revision;
                free_slot(slot_index, slot);
                if (revision != nullptr)
                {
                    if (state.resident_bytes >= revision->size)
                    {
                        state.resident_bytes -= revision->size;
                    }
                    else
                    {
                        state.resident_bytes = 0;
                    }
                    revision_clear_groups(state, *revision);
                    destroy_revision(revision);
                }
            }
        }
    }

    void TypePool::destroy() noexcept
    {
        for (std::uint32_t p = 0; p < m_page_count; ++p)
        {
            Page* page = m_pages[p];
            for (std::uint32_t i = 0; i < kSlotsPerPage; ++i)
            {
                HotSlot& slot = page->slots[i];
                if (slot.revision != nullptr)
                {
                    destroy_revision(slot.revision);
                    slot.revision = nullptr;
                }
                slot.generation = 0;
                slot.state = SlotState::Retired;
            }
            delete page;
        }

        delete[] m_pages;
        delete[] m_free_slots;
        m_pages = nullptr;
        m_free_slots = nullptr;
        m_page_count = 0;
        m_page_capacity = 0;
        m_free_count = 0;
        m_free_capacity = 0;
        m_next_slot = 0;
    }

    TypePool* get_or_create_pool(ManagerState& state, std::uint32_t type_code, AssetError& error) noexcept
    {
        error = AssetError::None;
        if (type_code >= kTypeCodeCount || !is_valid_type_code(static_cast<AssetTypeUINT>(type_code)))
        {
            error = AssetError::InvalidData;
            return nullptr;
        }

        TypePool* pool = state.pools[type_code];
        if (pool != nullptr)
        {
            return pool;
        }

        pool = new (std::nothrow) TypePool{};
        if (pool == nullptr)
        {
            error = AssetError::OutOfBudget;
            return nullptr;
        }

        pool->initialize(type_code, state.max_slots_per_type, state.max_generation, state.generation_floor);
        state.pools[type_code] = pool;
        return pool;
    }

    bool state_has_outstanding_leases(const ManagerState& state) noexcept
    {
        for (std::uint32_t code = 0; code < kTypeCodeCount; ++code)
        {
            const TypePool* pool = state.pools[code];
            if (pool != nullptr && pool->has_outstanding_leases())
            {
                return true;
            }
        }
        // 待回收旧修订的槽引用已撤销：强引用计数 > 0 即仍有外部租约/票据持有
        for (const Revision* revision = state.retired_revisions; revision != nullptr; revision = revision->retired_next)
        {
            if (revision->strong_count.load(std::memory_order_acquire) != 0u)
            {
                return true;
            }
        }
        return false;
    }

    void destroy_manager_state(ManagerState& state) noexcept
    {
        // 先销毁已 drain 的异步引擎，保证其工作线程与作业不再访问 ManagerState/注册表
        if (state.async != nullptr)
        {
            async_engine_destroy(static_cast<AsyncEngine*>(state.async));
            state.async = nullptr;
        }
        // 待回收旧修订（此时已无外部租约；防御性全部销毁）
        Revision* retired = state.retired_revisions;
        state.retired_revisions = nullptr;
        while (retired != nullptr)
        {
            Revision* next = retired->retired_next;
            retired->retired_next = nullptr;
            destroy_revision(retired);
            retired = next;
        }
        for (std::uint32_t code = 0; code < kTypeCodeCount; ++code)
        {
            TypePool* pool = state.pools[code];
            if (pool != nullptr)
            {
                pool->destroy();
                delete pool;
                state.pools[code] = nullptr;
            }
        }
        cache_destroy(state.cache);
        if (state.registry != nullptr)
        {
            registry_destroy(*state.registry);
            delete state.registry;
            state.registry = nullptr;
        }
        state.resident_bytes = 0;
        for (std::uint32_t index = 0; index < kMaxAssetGroups; ++index)
        {
            state.groups[index].resident_bytes = 0;
            state.groups[index].pending_requests = 0;
        }
    }

    std::size_t compute_source_budget(const ManagerState& state, std::size_t option_max_bytes) noexcept
    {
        std::size_t cap = state.max_source_bytes;
        const std::size_t remaining = (state.resident_bytes <= state.max_resident_bytes)
            ? (state.max_resident_bytes - state.resident_bytes)
            : 0;
        if (remaining < cap)
        {
            cap = remaining;
        }
        if (option_max_bytes != 0 && option_max_bytes < cap)
        {
            cap = option_max_bytes;
        }
        return cap;
    }

    void group_add_resident(ManagerState& state, std::uint32_t group, std::size_t bytes) noexcept
    {
        if (group == 0u || group > kMaxAssetGroups)
        {
            return;
        }
        GroupRecord& record = state.groups[group - 1u];
        if (!record.used)
        {
            return;
        }
        const std::size_t maximum = std::numeric_limits<std::size_t>::max();
        if (bytes > maximum - record.resident_bytes)
        {
            record.resident_bytes = maximum;
            return;
        }
        record.resident_bytes += bytes;
    }

    void group_sub_resident(ManagerState& state, std::uint32_t group, std::size_t bytes) noexcept
    {
        if (group == 0u || group > kMaxAssetGroups)
        {
            return;
        }
        GroupRecord& record = state.groups[group - 1u];
        if (!record.used)
        {
            return;
        }
        record.resident_bytes = (record.resident_bytes >= bytes) ? (record.resident_bytes - bytes) : 0;
    }

    bool group_is_valid(const ManagerState& state, std::uint32_t group) noexcept
    {
        if (group == 0u)
        {
            return true;
        }
        return group <= state.group_count && group <= kMaxAssetGroups;
    }

    void revision_add_group(ManagerState& state, Revision& revision, std::uint32_t group) noexcept
    {
        const std::uint16_t bit = group_mask_bit(group);
        if (bit == 0u || (revision.group_mask & bit) != 0u)
        {
            return;
        }
        if (!group_is_valid(state, group))
        {
            return;
        }
        revision.group_mask = static_cast<std::uint16_t>(revision.group_mask | bit);
        group_add_resident(state, group, revision.size);
    }

    void revision_remove_group(ManagerState& state, Revision& revision, std::uint32_t group) noexcept
    {
        const std::uint16_t bit = group_mask_bit(group);
        if (bit == 0u || (revision.group_mask & bit) == 0u)
        {
            return;
        }
        revision.group_mask = static_cast<std::uint16_t>(revision.group_mask & static_cast<std::uint16_t>(~bit));
        group_sub_resident(state, group, revision.size);
    }

    void revision_set_groups(ManagerState& state, Revision& revision, std::uint16_t mask) noexcept
    {
        // 只用于新建修订：调用前成员关系必须为空，避免旧成员未扣减就覆盖位集合
        if (revision.group_mask != 0u)
        {
            revision_clear_groups(state, revision);
        }
        for (std::uint32_t group = 1u; group <= kMaxAssetGroups; ++group)
        {
            if (group_mask_has(mask, group) && group_is_valid(state, group))
            {
                revision.group_mask = static_cast<std::uint16_t>(revision.group_mask | group_mask_bit(group));
                group_add_resident(state, group, revision.size);
            }
        }
    }

    void revision_clear_groups(ManagerState& state, Revision& revision) noexcept
    {
        if (revision.group_mask == 0u)
        {
            return;
        }
        for (std::uint32_t group = 1u; group <= kMaxAssetGroups; ++group)
        {
            if (group_mask_has(revision.group_mask, group))
            {
                group_sub_resident(state, group, revision.size);
            }
        }
        revision.group_mask = 0u;
    }

    void reclaim_retired_revisions(ManagerState& state) noexcept
    {
        Revision** link = &state.retired_revisions;
        while (*link != nullptr)
        {
            Revision* revision = *link;
            if (revision->strong_count.load(std::memory_order_acquire) != 0u)
            {
                link = &revision->retired_next;
                continue;
            }
            *link = revision->retired_next;
            revision->retired_next = nullptr;
            if (state.resident_bytes >= revision->size)
            {
                state.resident_bytes -= revision->size;
            }
            else
            {
                state.resident_bytes = 0;
            }
            revision_clear_groups(state, *revision);
            destroy_revision(revision);
        }
    }

    AssetError ensure_started_frozen(ManagerState& state) noexcept
    {
        if (state.is_started)
        {
            return AssetError::None;
        }
        if (state.registry == nullptr)
        {
            return AssetError::InvalidData;
        }
        const AssetError freeze_error = registry_freeze(*state.registry);
        if (freeze_error != AssetError::None)
        {
            return freeze_error;
        }
        // 内置格式的外链读取上下文在冻结时一次性绑定；冻结后注册表只读，工作线程不再写入 codec.user
        bind_builtin_format_context(*state.registry, &state);
        state.is_started = true;
        return AssetError::None;
    }

    CommitOutcome commit_revision(ManagerState& state, std::uint32_t type_code, std::uint16_t layout_index,
        std::uint32_t view_version, PayloadStorage& storage) noexcept
    {
        CommitOutcome outcome{};

        // 读批次活动期间禁止结构性变化（发布）：防御性拦截，调用方入口已先行拒绝
        if (state.read_batch_active)
        {
            release_payload_storage(storage);
            outcome.error = AssetError::Busy;
            return outcome;
        }

        // 预算检查先行：驻留字节（溢出安全比较），失败不碰槽位
        if (state.resident_bytes > state.max_resident_bytes)
        {
            state.resident_bytes = state.max_resident_bytes;
        }
        const std::size_t remaining = state.max_resident_bytes - state.resident_bytes;
        if (storage.size > remaining)
        {
            release_payload_storage(storage);
            outcome.error = AssetError::OutOfBudget;
            return outcome;
        }

        if (type_code >= kTypeCodeCount || !is_valid_type_code(static_cast<AssetTypeUINT>(type_code)))
        {
            release_payload_storage(storage);
            outcome.error = AssetError::InvalidData;
            return outcome;
        }
        if (storage.size > 0 && storage.data == nullptr)
        {
            release_payload_storage(storage);
            outcome.error = AssetError::InvalidData;
            return outcome;
        }

        Revision* revision = new (std::nothrow) Revision{};
        if (revision == nullptr)
        {
            release_payload_storage(storage);
            outcome.error = AssetError::OutOfBudget;
            return outcome;
        }

        // 修订接管载荷所有权（以下失败路径统一经 destroy_revision 恰好释放一次）
        revision->raw_allocation = storage.raw_allocation;
        revision->alignment = storage.alignment;
        revision->owner = storage.owner;
        revision->owner_destroy = storage.owner_destroy;
        revision->data = (storage.data != nullptr)
            ? storage.data
            : static_cast<const void*>(&kEmptyPayloadByte);
        revision->size = storage.size;
        revision->type_code = type_code;
        revision->view_version = view_version;
        storage = PayloadStorage{};

        // 强引用数 = 2：槽持有 1 份，返回给调用方的初始租约持 1 份（租约释放后回到 1，unload 才允许）
        revision->strong_count.store(2, std::memory_order_relaxed);
        revision->work_sequence = state.next_work_sequence++;

        AssetError pool_error = AssetError::None;
        TypePool* pool = get_or_create_pool(state, type_code, pool_error);
        if (pool == nullptr)
        {
            destroy_revision(revision);
            outcome.error = pool_error;
            return outcome;
        }

        std::uint32_t slot = 0;
        std::uint32_t generation = 0;
        const SlotAllocStatus status = pool->allocate(layout_index, revision, slot, generation);
        if (status != SlotAllocStatus::Ok)
        {
            destroy_revision(revision);
            outcome.error = (status == SlotAllocStatus::CapacityExceeded)
                ? AssetError::CapacityExceeded
                : AssetError::OutOfBudget;
            return outcome;
        }

        state.resident_bytes += revision->size;
        if (state.max_generation_issued != nullptr && generation > *state.max_generation_issued)
        {
            *state.max_generation_issued = generation;
        }

        outcome.payload.revision = revision;
        outcome.payload.data = revision->data;
        outcome.payload.size = revision->size;
        outcome.slot = slot;
        outcome.generation = generation;
        outcome.error = AssetError::None;
        outcome.revision = revision;
        return outcome;
    }
} // namespace ID::Asset::Detail
