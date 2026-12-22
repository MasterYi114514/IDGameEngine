#include "Runtime/Async/AsyncEngine.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Runtime/AssetByteLease.hpp"
#include "IDAsset/Runtime/AssetGroup.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"
#include "Runtime/Async/StageApi.hpp"
#include "Runtime/Cache.hpp"
#include "Runtime/HandleBits.hpp"
#include "Runtime/ManagerState.hpp"

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#else
    #include <pthread.h>
#endif

/**
 *  IDAsset 内部：异步请求引擎实现。
 *
 *  线程与调度：
 *  1. 所有者线程：`async_engine_submit`（同键合并/入队）、`async_engine_pump`（非阻塞出队并发布/失败/取消
 *     结算）、`async_engine_drain`（取消在途、join 工作线程、清空完成队列）；所有者独占槽表、缓存、
 *     预算与组计数，不加内部锁；
 *  2. 工作线程：循环从工作队列取作业，只做 `stage_file_payload`（挂载根有界读文件、选路探测、库内置
 *     格式或显式 `is_thread_safe` codec 的解析/反序列化/校验、私有暂存）与暂存字节原子计数，然后推
 *     完成队列；不触碰槽表、缓存、在途表；`OwnerThreadOnly`（默认）自定义 codec 的回调与 destroy 不会
 *     在工作线程执行（命中即返回 `UnsupportedOperation`）；工作队列与完成队列由互斥量保护，入队/出队
 *     建立 happens-before；
 *  3. 发布顺序：完成队列出队 → 校验取消/关闭 → 缓存命中（已有修订不旧于本作业则复用、迟到旧结果丢弃）
 *     → 按存活订阅票据的请求组检查组配额（组不进入合并键：跨组同键在途请求共享一次解析与同一修订/句柄）
 *     → `commit_revision` 发布 → 按存活票据逐张分发独立强引用 → 释放管理者引用；
 *     缓存复用仍为尚未成为成员且在额度内的请求组加入成员关系并计费，额度不足的组该票以 OutOfBudget
 *     结算，不影响其它组；全部存活订阅组都无额度时不提交；
 *  4. 失败/取消/关闭：统一在所有者线程释放暂存（含外部 destroy）并扣减暂存字节；待发布结果绝不
 *     跨线程释放；单票取消只撤销该票订阅，不连带取消同作业的其它组票据；
 *  5. 未知/未覆盖：暂存字节在解码完成后校验而非事前预留；依赖图与等待图未实现；工作线程只在
 *     codec 显式声明 `is_thread_safe`（或库内置格式）时执行其回调，其余异步请求以错误码显式拒绝。
 */

namespace ID::Asset::Detail
{
    struct AsyncEngine
    {
        AsyncConfig                 config{};                   // 生效配置（默认值已展开；仅在启动线程前可改）
        bool                        threads_started = false;
        bool                        stop_workers    = false;
        std::uint32_t               worker_count    = 0;

        std::mutex                  mutex;                      // 只保护工作/完成队列；不在锁内调用用户代码
        std::condition_variable     work_cv;

        AsyncJob**                  queue_items     = nullptr;  // 工作队列（环形，容量 = max_inflight_jobs）
        std::uint32_t               queue_capacity  = 0;
        std::uint32_t               queue_head      = 0;
        std::uint32_t               queue_tail      = 0;
        std::uint32_t               queue_count     = 0;

        AsyncJob**                  completed_items = nullptr;  // 完成队列（环形，容量同上）
        std::uint32_t               completed_capacity = 0;
        std::uint32_t               completed_head  = 0;
        std::uint32_t               completed_tail  = 0;
        std::uint32_t               completed_count = 0;

        std::atomic<std::size_t>    staging_bytes{0};           // 已解码暂存字节（原子；所有者结算时扣减）

        AsyncJob*                   inflight_head  = nullptr;   // 在途作业链（仅所有者线程）
        std::uint32_t               inflight_count = 0;

#if defined(_WIN32)
        HANDLE                      threads[kMaxAsyncWorkerThreads] = {};
#else
        pthread_t                   threads[kMaxAsyncWorkerThreads] = {};
        std::uint32_t               threads_created = 0;
#endif
    };

    namespace
    {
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
            if (length != text.size())
            {
                return false;
            }
            return length == 0 || std::memcmp(fixed, text.data(), length) == 0;
        }

        // 组配额检查：bytes 新计入该组后是否仍在 max_resident_bytes 以内（0/未设上限表示不限）
        bool group_can_charge(const ManagerState& state, std::uint32_t group, std::size_t bytes) noexcept
        {
            if (group == 0u)
            {
                return true;
            }
            if (!group_is_valid(state, group))
            {
                return false;
            }
            const GroupRecord& record = state.groups[group - 1u];
            if (!record.used || record.max_resident_bytes == 0u)
            {
                return true;
            }
            return record.resident_bytes <= record.max_resident_bytes
                && bytes <= record.max_resident_bytes - record.resident_bytes;
        }

        // 汇总作业中仍存活订阅票据的请求组：具名组位集合 + 是否含默认组
        void collect_live_subscriber_groups(const AsyncJob& job, std::uint16_t& named_mask,
                                             bool& has_default) noexcept
        {
            named_mask = 0u;
            has_default = false;
            for (const RequestRecord* record = job.subscribers_head; record != nullptr; record = record->next)
            {
                if (record->detached.load(std::memory_order_acquire)
                    || !record->ticket_alive.load(std::memory_order_acquire))
                {
                    continue;
                }
                if (record->group == kAssetGroupDefault)
                {
                    has_default = true;
                }
                else
                {
                    named_mask = static_cast<std::uint16_t>(named_mask | group_mask_bit(record->group));
                }
            }
        }

        bool job_key_matches(const AsyncJob& job, const AsyncJobSpec& spec) noexcept
        {
            // 组不进入合并键：同来源/完整逻辑键/输入修订的跨组在途请求合并为一次解析与同一发布修订
            if (job.type_code != spec.type_code || job.layout_index != spec.layout_index
                || job.view_version != spec.view_version
                || job.max_bytes != spec.max_bytes)
            {
                return false;
            }
            if (job.relative_path_length != spec.relative_path.size())
            {
                return false;
            }
            if (job.relative_path_length > 0
                && std::memcmp(job.relative_path, spec.relative_path.data(), job.relative_path_length) != 0)
            {
                return false;
            }
            if (!fixed_equals(job.variant, spec.variant)
                || !fixed_equals(job.requested_format_key, spec.format_key))
            {
                return false;
            }
            const bool spec_has_policy = spec.policy_codec != nullptr;
            if (job.has_policy != spec_has_policy)
            {
                return false;
            }
            if (spec_has_policy)
            {
                const CodecDesc& policy = *spec.policy_codec;
                if (job.policy_codec_version != policy.codec_version
                    || job.policy.codec_version != policy.codec_version
                    || job.policy.type_key != policy.type_key
                    || job.policy.layout_key != policy.layout_key
                    || job.policy.format_key != policy.format_key
                    || job.policy.codec_id != policy.codec_id)
                {
                    return false;
                }
            }
            return true;
        }

        void worker_main(AsyncEngine* engine) noexcept;

#if defined(_WIN32)
        unsigned long __stdcall worker_thread_entry(void* context)
        {
            worker_main(static_cast<AsyncEngine*>(context));
            return 0;
        }
#else
        void* worker_thread_entry(void* context)
        {
            worker_main(static_cast<AsyncEngine*>(context));
            return nullptr;
        }
#endif

        bool create_worker_thread(AsyncEngine* engine, std::uint32_t index) noexcept
        {
#if defined(_WIN32)
            HANDLE handle = ::CreateThread(nullptr, 0,
                reinterpret_cast<LPTHREAD_START_ROUTINE>(&worker_thread_entry), engine, 0, nullptr);
            if (handle == nullptr)
            {
                return false;
            }
            engine->threads[index] = handle;
            return true;
#else
            pthread_t thread{};
            if (pthread_create(&thread, nullptr, &worker_thread_entry, engine) != 0)
            {
                return false;
            }
            engine->threads[index] = thread;
            ++engine->threads_created;
            return true;
#endif
        }

        void join_worker_threads(AsyncEngine* engine) noexcept
        {
#if defined(_WIN32)
            for (std::uint32_t index = 0; index < engine->worker_count; ++index)
            {
                if (engine->threads[index] != nullptr)
                {
                    (void)::WaitForSingleObject(engine->threads[index], INFINITE);
                    (void)::CloseHandle(engine->threads[index]);
                    engine->threads[index] = nullptr;
                }
            }
#else
            for (std::uint32_t index = 0; index < engine->threads_created; ++index)
            {
                (void)pthread_join(engine->threads[index], nullptr);
            }
            engine->threads_created = 0;
#endif
        }

        AssetError ensure_worker_threads(AsyncEngine* engine) noexcept
        {
            if (engine == nullptr)
            {
                return AssetError::InvalidData;
            }
            if (engine->threads_started)
            {
                return AssetError::None;
            }

            const std::uint32_t capacity = engine->config.max_inflight_jobs;
            AsyncJob** queue = new (std::nothrow) AsyncJob*[capacity]();
            AsyncJob** completed = new (std::nothrow) AsyncJob*[capacity]();
            if (queue == nullptr || completed == nullptr)
            {
                delete[] queue;
                delete[] completed;
                return AssetError::OutOfBudget;
            }
            engine->queue_items = queue;
            engine->queue_capacity = capacity;
            engine->queue_head = 0;
            engine->queue_tail = 0;
            engine->queue_count = 0;
            engine->completed_items = completed;
            engine->completed_capacity = capacity;
            engine->completed_head = 0;
            engine->completed_tail = 0;
            engine->completed_count = 0;
            engine->stop_workers = false;
            engine->worker_count = 0;

            for (std::uint32_t index = 0; index < engine->config.worker_threads; ++index)
            {
                if (!create_worker_thread(engine, index))
                {
                    // 已创建的线程先停再回收；队列与线程创建状态整体回滚
                    {
                        std::lock_guard<std::mutex> lock(engine->mutex);
                        engine->stop_workers = true;
                    }
                    engine->work_cv.notify_all();
                    engine->worker_count = index;
                    join_worker_threads(engine);
                    engine->worker_count = 0;
                    engine->stop_workers = false;
                    delete[] engine->queue_items;
                    delete[] engine->completed_items;
                    engine->queue_items = nullptr;
                    engine->completed_items = nullptr;
                    engine->queue_capacity = 0;
                    engine->completed_capacity = 0;
                    return AssetError::OutOfBudget;
                }
                ++engine->worker_count;
            }
            engine->threads_started = true;
            return AssetError::None;
        }

        void process_job(AsyncEngine* engine, AsyncJob* job) noexcept
        {
            if (job == nullptr)
            {
                return;
            }
            if (job->cancel_requested.load(std::memory_order_acquire))
            {
                job->stage.error = AssetError::Cancelled;
                return;
            }

            StageInput input{};
            input.relative_path = job->relative_path;
            input.type_code = job->type_code;
            input.layout_index = job->layout_index;
            input.view_version = job->view_version;
            input.variant = job->variant;
            input.format_key = job->requested_format_key;
            input.policy_codec = job->has_policy ? &job->policy : nullptr;
            input.source_budget = job->source_budget;
            input.allow_owner_only_callbacks = false;       // 工作线程：拒绝 OwnerThreadOnly 自定义回调

            const AssetError stage_error = stage_file_payload(*job->state, input, job->stage);
            job->stage.error = stage_error;
            if (stage_error != AssetError::None)
            {
                // 失败路径实现应已释放暂存；若仍有残留（外部存储/库内缓冲）在此释放，避免泄漏
                if (job->stage.storage.data != nullptr || job->stage.storage.owner != nullptr
                    || job->stage.storage.raw_allocation != nullptr)
                {
                    release_payload_storage(job->stage.storage);
                }
                return;
            }

            job->staged = true;
            const std::size_t bytes = job->stage.storage.size;
            const std::size_t previous = engine->staging_bytes.fetch_add(bytes, std::memory_order_acq_rel);
            const std::size_t limit = engine->config.max_staging_bytes;
            if (previous > limit || bytes > limit - previous)
            {
                engine->staging_bytes.fetch_sub(bytes, std::memory_order_acq_rel);
                job->stage.error = AssetError::OutOfBudget;     // 暂存仍由所有者结算时释放
            }
            else
            {
                job->staging_counted = true;
            }

            if (job->cancel_requested.load(std::memory_order_acquire))
            {
                job->stage.error = AssetError::Cancelled;       // 取消：保留暂存交给所有者释放与扣账
            }
        }

        void worker_main(AsyncEngine* engine) noexcept
        {
            for (;;)
            {
                AsyncJob* job = nullptr;
                {
                    std::unique_lock<std::mutex> lock(engine->mutex);
                    engine->work_cv.wait(lock, [engine]() noexcept
                    {
                        return engine->queue_count > 0u || engine->stop_workers;
                    });
                    if (engine->queue_count == 0u)
                    {
                        if (engine->stop_workers)
                        {
                            break;
                        }
                        continue;
                    }
                    job = engine->queue_items[engine->queue_head];
                    engine->queue_head = (engine->queue_head + 1u) % engine->queue_capacity;
                    --engine->queue_count;
                }

                process_job(engine, job);

                // 工作队列条目引用随作业转移到完成队列；队列容量 = 在途上限，推入不分配
                {
                    std::lock_guard<std::mutex> lock(engine->mutex);
                    engine->completed_items[engine->completed_tail] = job;
                    engine->completed_tail = (engine->completed_tail + 1u) % engine->completed_capacity;
                    ++engine->completed_count;
                }
            }
        }

        void unlink_inflight(AsyncEngine* engine, AsyncJob* job) noexcept
        {
            AsyncJob** link = &engine->inflight_head;
            while (*link != nullptr)
            {
                if (*link == job)
                {
                    *link = job->next_inflight;
                    job->next_inflight = nullptr;
                    if (engine->inflight_count > 0u)
                    {
                        --engine->inflight_count;
                    }
                    return;
                }
                link = &(*link)->next_inflight;
            }
        }

        // 发布已暂存的作业；成功时填充修订/句柄/数据范围（published = true），失败时已释放暂存
        // out_from_commit 表示修订来自 commit_revision（带槽 1 份 + 初始租约 1 份强引用）；
        // 缓存复用既有槽位的修订没有这份初始租约引用
        AssetError publish_staged_job(ManagerState& state, AsyncJob* job, PayloadStorage& storage,
                                      bool& published, bool& out_from_commit, Revision*& out_revision,
                                      AssetHandle& out_handle, const void*& out_data, std::size_t& out_size,
                                      std::uint16_t& out_admitted_groups, bool& out_admitted_default) noexcept
        {
            published = false;
            out_from_commit = false;
            out_revision = nullptr;
            out_handle = AssetHandle{};
            out_data = nullptr;
            out_size = 0;
            out_admitted_groups = 0u;
            out_admitted_default = false;

            // 只按仍有存活订阅票据的组发布与记账：已取消/已销毁的票据不占组配额也不入组
            std::uint16_t live_named = 0u;
            bool live_default = false;
            collect_live_subscriber_groups(*job, live_named, live_default);
            if (live_named == 0u && !live_default)
            {
                release_payload_storage(storage);
                return AssetError::Cancelled;
            }

            CacheKey cache_key{};
            cache_key.source_path = std::string_view(job->stage.source_path, job->stage.source_path_length);
            cache_key.type_key = std::string_view(job->stage.type_key);
            cache_key.layout_key = std::string_view(job->stage.layout_key);
            cache_key.format_key = std::string_view(job->stage.format_key);
            cache_key.variant = std::string_view(job->variant);
            cache_key.codec_id = std::string_view(job->stage.codec_id);
            cache_key.codec_version = job->stage.codec_version;
            cache_key.type_code = job->type_code;
            cache_key.layout_index = job->layout_index;
            cache_key.view_version = job->view_version;
            cache_key.source_fingerprint = job->stage.source_fingerprint;
            cache_key.source_size = job->stage.source_size;
            cache_key.options.max_bytes = job->max_bytes;

            const bool has_canonical_path = cache_key.source_path.size() > 0;
            const CacheEntry* hit = has_canonical_path ? cache_find(state.cache, cache_key) : nullptr;
            if (hit != nullptr)
            {
                TypePool* pool = (job->type_code < kTypeCodeCount) ? state.pools[job->type_code] : nullptr;
                HotSlot* slot = (pool != nullptr) ? pool->try_find(hit->slot, hit->generation) : nullptr;
                const bool hit_valid = slot != nullptr && slot->revision != nullptr
                    && slot->layout_index == job->layout_index
                    && slot->revision->view_version == job->view_version
                    && slot->revision->type_code == job->type_code;
                if (hit_valid && slot->revision->work_sequence >= job->work_sequence)
                {
                    // 同键已有不旧于本作业的修订：复用并丢弃暂存（迟到旧结果不覆盖新修订）。
                    // 复用仍按订阅组检查并计入组配额：不得以复用绕过某组预算。
                    Revision* reused = slot->revision;
                    std::uint16_t admitted = 0u;
                    for (std::uint32_t group = 1u; group <= kMaxAssetGroups; ++group)
                    {
                        if (!group_mask_has(live_named, group))
                        {
                            continue;
                        }
                        if (revision_has_group(*reused, group)
                            || group_can_charge(state, group, reused->size))
                        {
                            admitted = static_cast<std::uint16_t>(admitted | group_mask_bit(group));
                        }
                    }
                    if (!live_default && admitted == 0u)
                    {
                        release_payload_storage(storage);
                        return AssetError::OutOfBudget;     // 全部存活订阅组都超配额：不共享该修订
                    }
                    for (std::uint32_t group = 1u; group <= kMaxAssetGroups; ++group)
                    {
                        if (group_mask_has(admitted, group) && !revision_has_group(*reused, group))
                        {
                            revision_add_group(state, *reused, group);
                        }
                    }
                    release_payload_storage(storage);
                    out_revision = reused;
                    out_handle = AsyncAccess::make_handle(job->type_code, hit->generation, hit->slot);
                    out_data = reused->data;
                    out_size = reused->size;
                    out_admitted_groups = admitted;
                    out_admitted_default = live_default;
                    published = true;
                    return AssetError::None;
                }
                cache_remove_entry(state.cache, hit);       // 失效或更旧的条目：发布成功后重建
            }

            // 新建修订：按订阅组分别检查组配额（逻辑计费）；默认组不占组配额；
            // 全部存活订阅组都无额度时不提交，避免留下无票据的可见槽位
            std::uint16_t admitted = 0u;
            for (std::uint32_t group = 1u; group <= kMaxAssetGroups; ++group)
            {
                if (group_mask_has(live_named, group) && group_can_charge(state, group, storage.size))
                {
                    admitted = static_cast<std::uint16_t>(admitted | group_mask_bit(group));
                }
            }
            if (!live_default && admitted == 0u)
            {
                release_payload_storage(storage);
                return AssetError::OutOfBudget;
            }

            const CommitOutcome committed = commit_revision(state, job->type_code, job->layout_index,
                job->view_version, storage);
            if (committed.error != AssetError::None)
            {
                return committed.error;                     // commit_revision 已释放暂存
            }
            if (committed.revision == nullptr)
            {
                release_lease(committed.payload.revision);
                return AssetError::InvalidData;
            }

            Revision* revision = committed.revision;
            if (admitted != 0u)
            {
                revision_set_groups(state, *revision, admitted);
            }

            out_revision = revision;
            out_handle = AsyncAccess::make_handle(job->type_code, committed.generation, committed.slot);
            out_data = revision->data;
            out_size = revision->size;
            out_admitted_groups = admitted;
            out_admitted_default = live_default;
            published = true;
            out_from_commit = true;
            if (has_canonical_path)
            {
                (void)cache_insert(state.cache, cache_key, job->type_code, job->layout_index,
                    job->view_version, committed.slot, committed.generation);
            }
            return AssetError::None;
        }

        void settle_job(AsyncEngine* engine, ManagerState& state, AsyncJob* job, bool force_cancel,
                        bool publish_allowed) noexcept
        {
            const bool cancelled = force_cancel || job->cancel_requested.load(std::memory_order_acquire);
            AssetError outcome_error = cancelled ? AssetError::Cancelled : job->stage.error;

            // 暂存与暂存字节预算统一在所有者线程释放/扣减
            PayloadStorage storage = job->stage.storage;
            job->stage.storage = PayloadStorage{};
            const std::size_t staged_size = storage.size;
            const bool had_counted_bytes = job->staging_counted;
            job->staged = false;
            job->staging_counted = false;
            if (had_counted_bytes && staged_size > 0u)
            {
                // 工作线程在其它作业上并发 fetch_add，这里用饱和 CAS 扣减，避免丢更新或下溢
                std::size_t current = engine->staging_bytes.load(std::memory_order_acquire);
                for (;;)
                {
                    const std::size_t next = (current >= staged_size) ? (current - staged_size) : 0u;
                    if (engine->staging_bytes.compare_exchange_weak(current, next,
                            std::memory_order_acq_rel, std::memory_order_acquire))
                    {
                        break;
                    }
                }
            }

            bool published = false;
            bool from_commit = false;
            Revision* published_revision = nullptr;
            AssetHandle published_handle{};
            const void* published_data = nullptr;
            std::size_t published_size = 0;
            std::uint16_t admitted_groups = 0u;
            bool admitted_default = false;

            if (outcome_error == AssetError::None)
            {
                if (!publish_allowed || state.is_draining)
                {
                    release_payload_storage(storage);
                    outcome_error = AssetError::Cancelled;
                }
                else if (job->subscribers.load(std::memory_order_acquire) == 0u)
                {
                    release_payload_storage(storage);
                    outcome_error = AssetError::Cancelled;
                }
                else
                {
                    outcome_error = publish_staged_job(state, job, storage, published, from_commit,
                        published_revision, published_handle, published_data, published_size,
                        admitted_groups, admitted_default);
                    if (!published && outcome_error == AssetError::None)
                    {
                        outcome_error = AssetError::InvalidData;
                    }
                }
            }
            else
            {
                release_payload_storage(storage);
            }

            const bool success = published && published_revision != nullptr;

            // 结算订阅票据：逐张独立分发强引用或错误码；组配额不足的票据单独以 OutOfBudget 失败
            RequestRecord* record = job->subscribers_head;
            job->subscribers_head = nullptr;
            std::uint32_t alive_count = 0;
            while (record != nullptr)
            {
                RequestRecord* next = record->next;
                record->next = nullptr;
                const bool detached_before = record->detached.exchange(true, std::memory_order_acq_rel);
                const bool alive = !detached_before && record->ticket_alive.load(std::memory_order_acquire);
                AsyncJob* attached = record->job.exchange(nullptr, std::memory_order_acq_rel);
                if (attached != nullptr)
                {
                    attached->subscribers.fetch_sub(1u, std::memory_order_acq_rel);
                    job_release(attached);
                }
                if (alive)
                {
                    const bool group_admitted = (record->group == kAssetGroupDefault)
                        ? admitted_default
                        : group_mask_has(admitted_groups, record->group);
                    if (success && group_admitted)
                    {
                        // commit 来源的第一张有效票据直接接管初始租约引用；其余（含缓存复用）各加一份
                        if (!from_commit || alive_count > 0u)
                        {
                            published_revision->strong_count.fetch_add(1u, std::memory_order_relaxed);
                        }
                        record->held_revision.store(published_revision, std::memory_order_release);
                        record->handle = published_handle;
                        record->data = published_data;
                        record->size = published_size;
                        record->status = AssetRequestStatus::Ready;
                        record->error = AssetError::None;
                        ++alive_count;
                    }
                    else
                    {
                        const AssetError record_error = success ? AssetError::OutOfBudget : outcome_error;
                        record->status = (record_error == AssetError::Cancelled)
                            ? AssetRequestStatus::Cancelled : AssetRequestStatus::Failed;
                        record->error = (record_error != AssetError::None)
                            ? record_error : AssetError::InvalidData;
                    }
                }
                request_record_release(record);
                record = next;
            }
            if (from_commit && alive_count == 0u && published_revision != nullptr)
            {
                // 没有存活票据取走结果：释放 commit_revision 给的初始租约引用，槽仍持有 1 份
                release_lease(published_revision);
            }

            // 在途组计数：只对已计入该作业的具名组各扣一次（同键合并的票据共享一个作业）
            const std::uint16_t pending_groups = job->pending_group_mask;
            job->pending_group_mask = 0u;
            for (std::uint32_t group = 1u; group <= kMaxAssetGroups; ++group)
            {
                if (group_mask_has(pending_groups, group))
                {
                    GroupRecord& group_record = state.groups[group - 1u];
                    if (group_record.pending_requests > 0u)
                    {
                        --group_record.pending_requests;
                    }
                }
            }
            unlink_inflight(engine, job);
            job_release(job);       // 释放管理者在途表引用
        }
    } // namespace

    AsyncEngine* async_engine_create() noexcept
    {
        AsyncEngine* engine = new (std::nothrow) AsyncEngine{};
        if (engine == nullptr)
        {
            return nullptr;
        }
        engine->config.worker_threads = kDefaultAsyncWorkers;
        engine->config.max_inflight_jobs = kDefaultAsyncInflightJobs;
        engine->config.max_staging_bytes = kDefaultAsyncStagingBytes;
        return engine;
    }

    void async_engine_destroy(AsyncEngine* engine) noexcept
    {
        if (engine == nullptr)
        {
            return;
        }
        delete[] engine->queue_items;
        delete[] engine->completed_items;
        engine->queue_items = nullptr;
        engine->completed_items = nullptr;
        delete engine;
    }

    bool async_engine_configure(AsyncEngine* engine, const AsyncConfig& config) noexcept
    {
        if (engine == nullptr || engine->threads_started)
        {
            return false;
        }
        const std::uint32_t workers = (config.worker_threads == 0u)
            ? kDefaultAsyncWorkers : config.worker_threads;
        if (workers == 0u || workers > kMaxAsyncWorkerThreads)
        {
            return false;
        }
        const std::uint32_t inflight = (config.max_inflight_jobs == 0u)
            ? kDefaultAsyncInflightJobs : config.max_inflight_jobs;
        if (inflight == 0u || inflight > kMaxAsyncInflightJobs)
        {
            return false;
        }
        const std::size_t staging = (config.max_staging_bytes == 0u)
            ? kDefaultAsyncStagingBytes : config.max_staging_bytes;
        engine->config.worker_threads = workers;
        engine->config.max_inflight_jobs = inflight;
        engine->config.max_staging_bytes = staging;
        return true;
    }

    std::uint32_t async_engine_inflight(const AsyncEngine* engine) noexcept
    {
        return (engine != nullptr) ? engine->inflight_count : 0u;
    }

    AssetError async_engine_submit(AsyncEngine* engine, ManagerState& state, const AsyncJobSpec& spec,
                                   RequestRecord** out_record, bool& out_merged) noexcept
    {
        out_merged = false;
        if (out_record != nullptr)
        {
            *out_record = nullptr;
        }
        if (engine == nullptr || out_record == nullptr || spec.relative_path.empty())
        {
            return AssetError::InvalidData;
        }
        if (spec.group != 0u && !group_is_valid(state, spec.group))
        {
            return AssetError::InvalidData;
        }

        // 同键合并：跳过已取消或无订阅者的作业；组不进入合并键（跨组同键在途请求共享一次解析）
        AsyncJob* target = nullptr;
        for (AsyncJob* job = engine->inflight_head; job != nullptr; job = job->next_inflight)
        {
            if (job->cancel_requested.load(std::memory_order_acquire))
            {
                continue;
            }
            if (job->subscribers.load(std::memory_order_acquire) == 0u)
            {
                continue;
            }
            if (job_key_matches(*job, spec))
            {
                target = job;
                break;
            }
        }

        // 容量检查：新作业才占在途作业上限；组在途上限只对尚未计入该作业的组检查
        // （同键合并共享一个作业，已计入的组不重复计数）
        const bool group_already_counted = (spec.group != 0u) && (target != nullptr)
            && group_mask_has(target->pending_group_mask, spec.group);
        if (spec.group != 0u && !group_already_counted)
        {
            const GroupRecord& group = state.groups[spec.group - 1u];
            if (group.used && group.max_pending_requests != 0u
                && group.pending_requests >= group.max_pending_requests)
            {
                return AssetError::CapacityExceeded;
            }
        }
        if (target == nullptr && engine->inflight_count >= engine->config.max_inflight_jobs)
        {
            return AssetError::CapacityExceeded;
        }

        bool created_job = false;
        if (target == nullptr)
        {
            AsyncJob* job = new (std::nothrow) AsyncJob{};
            if (job == nullptr)
            {
                return AssetError::OutOfBudget;
            }
            const std::size_t path_length = spec.relative_path.size();
            job->relative_path = new (std::nothrow) char[path_length + 1u];
            if (job->relative_path == nullptr)
            {
                delete job;
                return AssetError::OutOfBudget;
            }
            std::memcpy(job->relative_path, spec.relative_path.data(), path_length);
            job->relative_path[path_length] = '\0';
            job->relative_path_length = static_cast<std::uint32_t>(path_length);

            job->state = &state;
            job->type_code = spec.type_code;
            job->layout_index = spec.layout_index;
            job->view_version = spec.view_version;
            job->max_bytes = spec.max_bytes;
            copy_fixed(job->variant, sizeof(job->variant), spec.variant);
            copy_fixed(job->requested_format_key, sizeof(job->requested_format_key), spec.format_key);
            if (spec.policy_codec != nullptr)
            {
                job->has_policy = true;
                job->policy = *spec.policy_codec;
                job->policy_codec_version = spec.policy_codec->codec_version;
                copy_fixed(job->policy_codec_id, sizeof(job->policy_codec_id), spec.policy_codec->codec_id);
            }
            job->work_sequence = state.next_work_sequence++;
            job->source_budget = spec.source_budget;

            const AssetError start_error = ensure_worker_threads(engine);
            if (start_error != AssetError::None)
            {
                delete[] job->relative_path;
                delete job;
                return start_error;
            }
            target = job;
            created_job = true;
        }

        RequestRecord* record = new (std::nothrow) RequestRecord{};
        if (record == nullptr)
        {
            if (created_job)
            {
                delete[] target->relative_path;
                delete target;
            }
            return AssetError::OutOfBudget;
        }
        record->type_code = spec.type_code;
        record->layout_index = spec.layout_index;
        record->view_version = spec.view_version;
        record->group = spec.group;

        if (created_job)
        {
            target->subscribers.store(1u, std::memory_order_release);
            job_retain(target);                                 // 订阅记录持有的引用
            record->job.store(target, std::memory_order_release);
            record->next = nullptr;
            target->subscribers_head = record;

            target->next_inflight = engine->inflight_head;
            engine->inflight_head = target;
            ++engine->inflight_count;
            if (spec.group != 0u)
            {
                target->pending_group_mask = group_mask_bit(spec.group);
                ++state.groups[spec.group - 1u].pending_requests;
            }
            job_retain(target);                                 // 工作队列条目持有的引用
            {
                std::lock_guard<std::mutex> lock(engine->mutex);
                engine->queue_items[engine->queue_tail] = target;
                engine->queue_tail = (engine->queue_tail + 1u) % engine->queue_capacity;
                ++engine->queue_count;
            }
            engine->work_cv.notify_one();
        }
        else
        {
            target->subscribers.fetch_add(1u, std::memory_order_acq_rel);
            if (target->cancel_requested.load(std::memory_order_acquire))
            {
                // 并入瞬间作业被其它线程退订取消：不挂到作业上，本票以取消结算并由票据单独持有记录
                target->subscribers.fetch_sub(1u, std::memory_order_acq_rel);
                record->refs.store(1u, std::memory_order_release);  // 只有票据持有该记录
                record->detached.store(true, std::memory_order_release);
                record->ticket_alive.store(false, std::memory_order_release);
                record->status = AssetRequestStatus::Cancelled;
                record->error = AssetError::Cancelled;
                *out_record = record;
                out_merged = true;
                return AssetError::None;
            }
            job_retain(target);                                 // 订阅记录持有的引用
            record->job.store(target, std::memory_order_release);
            record->next = target->subscribers_head;
            target->subscribers_head = record;
            if (spec.group != 0u && !group_already_counted)
            {
                target->pending_group_mask = static_cast<std::uint16_t>(target->pending_group_mask
                    | group_mask_bit(spec.group));
                ++state.groups[spec.group - 1u].pending_requests;
            }
            out_merged = true;
        }

        *out_record = record;
        return AssetError::None;
    }

    std::uint32_t async_engine_pump(AsyncEngine* engine, ManagerState& state, std::size_t max_items) noexcept
    {
        if (engine == nullptr)
        {
            return 0u;
        }
        const std::size_t limit = (max_items == 0u) ? static_cast<std::size_t>(-1) : max_items;
        std::uint32_t processed = 0;
        while (static_cast<std::size_t>(processed) < limit)
        {
            AsyncJob* job = nullptr;
            {
                std::lock_guard<std::mutex> lock(engine->mutex);
                if (engine->completed_count == 0u)
                {
                    break;
                }
                job = engine->completed_items[engine->completed_head];
                engine->completed_head = (engine->completed_head + 1u) % engine->completed_capacity;
                --engine->completed_count;
            }
            settle_job(engine, state, job, false, true);
            job_release(job);       // 释放完成队列条目引用
            ++processed;
        }
        return processed;
    }

    void async_engine_drain(AsyncEngine* engine, ManagerState& state) noexcept
    {
        if (engine == nullptr)
        {
            return;
        }
        for (AsyncJob* job = engine->inflight_head; job != nullptr; job = job->next_inflight)
        {
            job->cancel_requested.store(true, std::memory_order_release);
        }
        if (engine->threads_started)
        {
            {
                std::lock_guard<std::mutex> lock(engine->mutex);
                engine->stop_workers = true;
            }
            engine->work_cv.notify_all();
            join_worker_threads(engine);
            engine->stop_workers = false;
            engine->worker_count = 0;
            engine->threads_started = false;
        }
        for (;;)
        {
            AsyncJob* job = nullptr;
            {
                std::lock_guard<std::mutex> lock(engine->mutex);
                if (engine->completed_count == 0u)
                {
                    break;
                }
                job = engine->completed_items[engine->completed_head];
                engine->completed_head = (engine->completed_head + 1u) % engine->completed_capacity;
                --engine->completed_count;
            }
            settle_job(engine, state, job, true, false);
            job_release(job);
        }
        // 防御：未进入完成队列的在途作业（正常路径不应存在；settle_job 内部会解除在途表并释放管理者引用）
        while (engine->inflight_head != nullptr)
        {
            AsyncJob* job = engine->inflight_head;
            settle_job(engine, state, job, true, false);
        }
    }
} // namespace ID::Asset::Detail
