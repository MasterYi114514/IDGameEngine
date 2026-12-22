#include "IDAsset/Runtime/AssetManager.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetType.hpp"
#include "IDAsset/Runtime/AssetGroup.hpp"
#include "IDAsset/Runtime/AssetRequest.hpp"
#include "Runtime/Async/AsyncEngine.hpp"
#include "Runtime/Async/AsyncTypes.hpp"
#include "Runtime/ManagerState.hpp"
#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：所有者线程侧的异步入口实现（配置、提交、排完成）。
 *
 *  顺序固定：
 *  1. 生命周期：未初始化 → NotInitialized；Draining → Busy；
 *  2. 首次请求执行与 `start()` 相同的冻结步骤（内置格式外链上下文已在冻结时一次性绑定，
 *     工作线程只读冻结注册表）；
 *  3. 提交前校验路径策略、变体/格式键、挂载根是否存在、类型编号与组 id；
 *  4. 提交快照单次来源预算（含当前驻留占用，含待回收旧修订）；入队由引擎完成同键合并与容量检查；
 *  5. `pump_completions` 只做非阻塞出队与安全点结算；读批次活动期间拒绝发布（Busy）。
 */

namespace ID::Asset
{
    Result<void> AssetManager::configure_async(const AsyncConfig& config) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::configure_async: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        if (m_state->is_draining)
        {
            Detail::set_error_text("ID::Asset::AssetManager::configure_async: 关停进行中（Draining），拒绝配置变更");
            return AssetError::Busy;
        }
        if (m_state->is_started)
        {
            Detail::set_error_text("ID::Asset::AssetManager::configure_async: 配置已冻结（start 之后不可变更）");
            return AssetError::Busy;
        }
        Detail::AsyncEngine* engine = static_cast<Detail::AsyncEngine*>(m_state->async);
        if (!Detail::async_engine_configure(engine, config))
        {
            Detail::set_error_text("ID::Asset::AssetManager::configure_async: 取值越界（worker_threads 1..8、max_inflight_jobs 1..1024）或异步子系统已启动");
            return AssetError::InvalidData;
        }
        return Result<void>::success();
    }

    Detail::RequestSubmission AssetManager::request_file(std::string_view relative_path, const RequestOptions& options,
        std::uint32_t type_code, std::uint16_t layout_index, std::uint32_t view_version,
        const CodecDesc* policy_codec) noexcept
    {
        Detail::RequestSubmission submission{};
        if (m_state == nullptr)
        {
            submission.error = AssetError::NotInitialized;
            Detail::set_error_text("ID::Asset::AssetManager::request: Manager 未初始化");
            return submission;
        }

        Detail::ManagerState& state = *m_state;
        if (state.is_draining)
        {
            submission.error = AssetError::Busy;
            Detail::set_error_text("ID::Asset::AssetManager::request: 关停进行中（Draining），拒绝新请求");
            return submission;
        }

        const AssetError freeze_error = Detail::ensure_started_frozen(state);
        if (freeze_error != AssetError::None)
        {
            submission.error = freeze_error;
            Detail::set_error_text("ID::Asset::AssetManager::request: 注册表冻结失败（扩展 TypeCode 耗尽）");
            return submission;
        }

        if (!Storage::is_valid_relative_path(relative_path))
        {
            submission.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::request: 相对路径违反路径策略或不是合法 UTF-8");
            return submission;
        }
        if (!is_valid_variant(options.select.variant))
        {
            submission.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::request: variant 键非法");
            return submission;
        }
        if (!options.select.format_key.empty() && !is_valid_key(options.select.format_key))
        {
            submission.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::request: format_key 键非法");
            return submission;
        }
        if (state.mount_count == 0u)
        {
            submission.error = AssetError::IoError;
            Detail::set_error_text("ID::Asset::AssetManager::request: 尚未挂载任何挂载根");
            return submission;
        }
        if (policy_codec != nullptr && !is_valid_type_code(static_cast<AssetTypeUINT>(type_code)))
        {
            submission.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::request: 静态策略路径的类型编号非法");
            return submission;
        }
        if (policy_codec != nullptr && !policy_codec->is_thread_safe)
        {
            submission.error = AssetError::UnsupportedOperation;
            Detail::set_error_text("ID::Asset::AssetManager::request: 静态策略 codec 未声明线程安全（默认 OwnerThreadOnly），拒绝在工作线程执行回调");
            return submission;
        }
        if (options.group != kAssetGroupDefault && !Detail::group_is_valid(state, options.group))
        {
            submission.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::request: 资源组 id 非法或未创建");
            return submission;
        }

        Detail::AsyncEngine* engine = static_cast<Detail::AsyncEngine*>(state.async);
        if (engine == nullptr)
        {
            submission.error = AssetError::NotInitialized;
            Detail::set_error_text("ID::Asset::AssetManager::request: 异步子系统未建立");
            return submission;
        }

        Detail::AsyncJobSpec spec{};
        spec.relative_path = relative_path;
        spec.type_code = type_code;
        spec.layout_index = layout_index;
        spec.view_version = view_version;
        spec.group = options.group;
        spec.max_bytes = options.load.max_bytes;
        spec.variant = options.select.variant;
        spec.format_key = options.select.format_key;
        spec.policy_codec = policy_codec;
        spec.source_budget = Detail::compute_source_budget(state, options.load.max_bytes);

        Detail::RequestRecord* record = nullptr;
        bool merged = false;
        const AssetError submit_error = Detail::async_engine_submit(engine, state, spec, &record, merged);
        if (submit_error != AssetError::None)
        {
            submission.error = submit_error;
            if (submit_error == AssetError::CapacityExceeded)
            {
                Detail::set_error_text("ID::Asset::AssetManager::request: 在途作业数或组在途请求数达到上限");
            }
            else if (submit_error == AssetError::OutOfBudget)
            {
                Detail::set_error_text("ID::Asset::AssetManager::request: 内部内存分配或工作线程创建失败");
            }
            else
            {
                Detail::set_error_text("ID::Asset::AssetManager::request: 请求参数非法");
            }
            return submission;
        }
        submission.record = record;
        submission.error = AssetError::None;
        return submission;
    }

    Result<std::size_t> AssetManager::pump_completions(std::size_t max_items) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::pump_completions: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (Detail::is_structural_change_blocked(state))
        {
            Detail::set_error_text("ID::Asset::AssetManager::pump_completions: 读批次进行中，拒绝发布（结构性变化）");
            return AssetError::Busy;
        }
        Detail::AsyncEngine* engine = static_cast<Detail::AsyncEngine*>(state.async);
        if (engine == nullptr)
        {
            return std::size_t{0};
        }
        Detail::reclaim_retired_revisions(state);
        const std::uint32_t processed = Detail::async_engine_pump(engine, state, max_items);
        Detail::reclaim_retired_revisions(state);
        return static_cast<std::size_t>(processed);
    }
} // namespace ID::Asset
