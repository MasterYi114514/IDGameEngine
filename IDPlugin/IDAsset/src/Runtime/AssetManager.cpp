#include "IDAsset/Runtime/AssetManager.hpp"

#include <new>

#include "Singleton.hpp"
#include "Runtime/Async/AsyncEngine.hpp"
#include "Runtime/HandleBits.hpp"
#include "Runtime/ManagerState.hpp"

/**
 *  IDAsset 内部：唯一管理者持有者、生命周期钩子与跨模块租约桥的实现。
 *
 *  不变量：
 *  1. `Detail::ManagerOwner` 继承 `Common::SingletonLazy<ManagerOwner>`，只在 IDAsset 模块内定义
 *     （函数局部静态实例），持有唯一 `AssetManager`；`AssetManager::instance()` 在本文件导出非内联定义。
 *     消费者不得自行实例化公开单例模板，多 DLL 必须统一链接同一份共享 IDAsset。
 *  2. `AssetManager` 的构造/析构私有且 `= default`：构造只做无分配的空状态，重资源（`ManagerState`
 *     与异步引擎）只在 `init()` 时分配、在 `shutdown()` 完成时释放；不依赖进程退出时的静态析构顺序做清理。
 *  3. `m_max_generation_issued` 是模块装载期的代数最大值，跨 `shutdown` / `init` 保留；
 *     `init` 用它推进新会话的 `generation_floor`（旧句柄的代数因此永不命中新会话槽位）。
 *  4. `retain_lease` 只由所有者线程调用；`release_lease` 可在任意线程调用，只做一次原子递减，
 *     不销毁修订（销毁始终在所有者线程的 unload / clear / reload 安全点 / shutdown 完成）。
 *  5. `try_shutdown` 先置 Draining 并排空异步子系统（取消在途、join 工作线程、丢弃未发布暂存），
 *     再在仍有活动读批次、外部租约（含待回收旧修订）时返回 false；租约/批次释放后重试才销毁状态。
 */

namespace ID::Asset
{
    namespace Detail
    {
        class ManagerOwner : public Common::SingletonLazy<ManagerOwner>
        {
            friend class Common::SingletonLazy<ManagerOwner>;

        public:
            ManagerOwner() noexcept = default;

            [[nodiscard]] AssetManager& manager() noexcept
            {
                return m_manager;
            }

        private:
            AssetManager m_manager;
        };

        ManagerState* ManagerAccess::state(AssetManager& manager) noexcept
        {
            return manager.m_state;
        }

        AssetHandle AsyncAccess::make_handle(std::uint32_t type_code, std::uint32_t generation,
            std::uint32_t slot) noexcept
        {
            return AssetManager::make_handle(type_code, generation, slot);
        }

        bool ManagerAccess::initialize() noexcept
        {
            AssetManager& manager = AssetManager::instance();
            if (manager.m_state != nullptr)
            {
                return true;
            }

            const std::uint32_t max_issued = manager.m_max_generation_issued;
            const std::uint32_t generation_floor = (max_issued >= kAssetHandleMaxGeneration)
                ? (kAssetHandleMaxGeneration + 1u)
                : (max_issued + 1u);

            ManagerState* state = new (std::nothrow) ManagerState{};
            if (state == nullptr)
            {
                set_error_text("ID::Asset::Manager: ManagerState 内存分配失败（OutOfBudget）");
                return false;
            }

            Registry* registry = new (std::nothrow) Registry{};
            if (registry == nullptr)
            {
                delete state;
                set_error_text("ID::Asset::Manager: 注册表对象内存分配失败（OutOfBudget）");
                return false;
            }
            if (!registry_initialize(*registry))
            {
                // 注册表初始化的具体失败原因已由 registry_initialize / register_builtin_formats 写入 last_error()
                delete registry;
                delete state;
                return false;
            }
            AsyncEngine* engine = async_engine_create();
            if (engine == nullptr)
            {
                registry_destroy(*registry);
                delete registry;
                delete state;
                set_error_text("ID::Asset::Manager: 异步引擎对象内存分配失败（OutOfBudget）");
                return false;
            }
            state->generation_floor = generation_floor;
            state->max_generation_issued = &manager.m_max_generation_issued;
            state->registry = registry;
            state->async = engine;
            manager.m_state = state;
            return true;
        }

        bool ManagerAccess::try_shutdown() noexcept
        {
            AssetManager& manager = AssetManager::instance();
            ManagerState* state = manager.m_state;
            if (state == nullptr)
            {
                return true;
            }

            // 先进入 Draining（拒绝新提交/持有/加载），再排空异步子系统（取消在途并 join 工作线程）
            state->is_draining = true;
            async_engine_drain(static_cast<AsyncEngine*>(state->async), *state);

            if (state->read_batch_active)
            {
                return false;       // 仍有活动读批次（借用未结束），保持可重试
            }
            if (state_has_outstanding_leases(*state))
            {
                return false;
            }

            destroy_manager_state(*state);
            delete state;
            manager.m_state = nullptr;
            return true;
        }

        LeaseOutcome ManagerAccess::retain(AssetHandle handle, const void* expected_revision,
            std::uint32_t expected_type, std::uint32_t expected_layout, std::uint32_t expected_view_version) noexcept
        {
            LeaseOutcome outcome{};
            AssetManager& manager = AssetManager::instance();
            ManagerState* state = manager.m_state;

            if (state == nullptr)
            {
                outcome.error = AssetError::NotInitialized;
                set_error_text("ID::Asset::acquire: Manager 未初始化");
                return outcome;
            }
            if (state->is_draining)
            {
                outcome.error = AssetError::Busy;
                set_error_text("ID::Asset::acquire: 关停进行中（Draining），拒绝新的强持有");
                return outcome;
            }
            if (!handle.is_valid())
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire: 句柄为无效哨兵");
                return outcome;
            }

            const AssetTypeUINT handle_type = type_of(handle);
            if (!is_valid_type_code(handle_type))
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire: 句柄的类型域为保留编号");
                return outcome;
            }
            if (static_cast<std::uint32_t>(handle_type) != expected_type)
            {
                outcome.error = AssetError::TypeMismatch;
                set_error_text("ID::Asset::acquire: 句柄类型与请求的资源类型不一致");
                return outcome;
            }

            const std::uint32_t generation = generation_of(handle);
            if (generation == 0)
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire: 句柄代数为 0（无效）");
                return outcome;
            }

            TypePool* pool = state->pools[static_cast<std::uint32_t>(handle_type)];
            if (pool == nullptr)
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire: 该类型尚未分配类型池");
                return outcome;
            }

            HotSlot* slot = pool->try_find(slot_of(handle), generation);
            if (slot == nullptr || slot->revision == nullptr)
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire: 槽位未存活或句柄代数已过期");
                return outcome;
            }

            Revision* revision = slot->revision;
            if (slot->layout_index != expected_layout || revision->view_version != expected_view_version)
            {
                outcome.error = AssetError::LayoutMismatch;
                set_error_text("ID::Asset::acquire: 槽位布局索引或视图版本与请求不一致");
                return outcome;
            }
            if (revision->type_code != static_cast<std::uint32_t>(handle_type))
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire: 修订类型与句柄类型不一致（内部不变量破坏）");
                return outcome;
            }
            if (expected_revision != nullptr && expected_revision != static_cast<const void*>(revision))
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire: 槽位已不再指向该租约固定的修订");
                return outcome;
            }

            revision->strong_count.fetch_add(1u, std::memory_order_relaxed);
            outcome.payload.revision = revision;
            outcome.payload.data = revision->data;
            outcome.payload.size = revision->size;
            outcome.error = AssetError::None;
            return outcome;
        }

        LeaseOutcome ManagerAccess::retain_any(AssetHandle handle, const void* expected_revision) noexcept
        {
            LeaseOutcome outcome{};
            AssetManager& manager = AssetManager::instance();
            ManagerState* state = manager.m_state;

            if (state == nullptr)
            {
                outcome.error = AssetError::NotInitialized;
                set_error_text("ID::Asset::acquire_bytes: Manager 未初始化");
                return outcome;
            }
            if (state->is_draining)
            {
                outcome.error = AssetError::Busy;
                set_error_text("ID::Asset::acquire_bytes: 关停进行中（Draining），拒绝新的强持有");
                return outcome;
            }
            if (!handle.is_valid())
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire_bytes: 句柄为无效哨兵");
                return outcome;
            }
            const AssetTypeUINT handle_type = type_of(handle);
            if (!is_valid_type_code(handle_type))
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire_bytes: 句柄的类型域为保留编号");
                return outcome;
            }
            const std::uint32_t generation = generation_of(handle);
            if (generation == 0)
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire_bytes: 句柄代数为 0（无效）");
                return outcome;
            }
            TypePool* pool = state->pools[static_cast<std::uint32_t>(handle_type)];
            if (pool == nullptr)
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire_bytes: 该类型尚未分配类型池");
                return outcome;
            }
            HotSlot* slot = pool->try_find(slot_of(handle), generation);
            if (slot == nullptr || slot->revision == nullptr)
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire_bytes: 槽位未存活或句柄代数已过期");
                return outcome;
            }
            Revision* revision = slot->revision;
            if (revision->type_code != static_cast<std::uint32_t>(handle_type))
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire_bytes: 修订类型与句柄类型不一致（内部不变量破坏）");
                return outcome;
            }
            if (expected_revision != nullptr && expected_revision != static_cast<const void*>(revision))
            {
                outcome.error = AssetError::InvalidHandle;
                set_error_text("ID::Asset::acquire_bytes: 槽位已不再指向该租约固定的修订");
                return outcome;
            }

            revision->strong_count.fetch_add(1u, std::memory_order_relaxed);
            outcome.payload.revision = revision;
            outcome.payload.data = revision->data;
            outcome.payload.size = revision->size;
            outcome.error = AssetError::None;
            return outcome;
        }

        void release_lease(const void* revision) noexcept
        {
            if (revision == nullptr)
            {
                return;
            }

            Revision* record = const_cast<Revision*>(static_cast<const Revision*>(revision));
            record->strong_count.fetch_sub(1u, std::memory_order_acq_rel);
        }

        LeaseOutcome retain_lease(AssetHandle handle, const void* expected_revision,
            std::uint32_t expected_type, std::uint32_t expected_layout, std::uint32_t expected_view_version) noexcept
        {
            return ManagerAccess::retain(handle, expected_revision, expected_type, expected_layout, expected_view_version);
        }

        LeaseOutcome retain_lease_any(AssetHandle handle, const void* expected_revision) noexcept
        {
            return ManagerAccess::retain_any(handle, expected_revision);
        }

        bool manager_initialize() noexcept
        {
            return ManagerAccess::initialize();
        }

        bool manager_try_shutdown() noexcept
        {
            return ManagerAccess::try_shutdown();
        }
    } // namespace Detail

    AssetHandle AssetManager::make_handle(std::uint32_t type_code, std::uint32_t generation,
        std::uint32_t slot) noexcept
    {
        return AssetHandle{ Detail::pack_handle_bits(type_code, generation, slot) };
    }

    AssetManager& AssetManager::instance() noexcept
    {
        return Detail::ManagerOwner::get_instance().manager();
    }
} // namespace ID::Asset
