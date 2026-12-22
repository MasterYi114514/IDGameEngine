#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"
#include "IDAsset/Runtime/AssetRequest.hpp"
#include "Runtime/Async/StageApi.hpp"

/**
 *  IDAsset 内部：异步请求的票据记录（RequestRecord）与作业（AsyncJob）数据结构与引用计数
 *  （不进公开 include 路径）。
 *
 *  所有权与线程约定：
 *  1. `RequestRecord` 由票据（1 份引用）与作业订阅表（1 份引用）共同持有；票据析构可发生在任意线程，
 *     只做原子引用递减、退订与结果引用释放，不触碰 ManagerState。状态/句柄/数据字段只在所有者线程读写。
 *  2. `AsyncJob` 引用 = 管理者在途表 1 份 + 每个订阅记录 1 份 + 排队条目 1 份（工作队列与完成队列各自
 *     持有并从原持有者转移）；最后一个引用释放时销毁。暂存载荷只在所有者线程发布或释放：最后一个引用
 *     落在所有者以外时 `staged` 必为空（完成队列引用仍在，直到所有者 `pump_completions` 处理）。
 *  3. 工作线程只读作业的提交键与只读冻结的 Manager 状态，写 `stage`（经完成队列锁转交所有者）；
 *     取消标志与订阅计数为原子，所有者与票据析构/取消共用同一套幂等退订。
 */

namespace ID::Asset::Detail
{
    struct AsyncEngine;
    struct AsyncJob;

    /**
     *  票据内部记录（公开头只见不透明前向声明）。
     */
    struct RequestRecord
    {
        std::atomic<std::uint32_t>  refs{2};                    // 1 = 票据；1 = 作业订阅表（结算前）
        std::atomic<bool>           ticket_alive{true};         // 票据对象是否仍存在
        std::atomic<bool>           detached{false};            // 已与作业订阅计数分离（幂等）
        std::atomic<AsyncJob*>      job{nullptr};               // 归属作业（分离后为 nullptr）
        std::atomic<const void*>    held_revision{nullptr};     // Ready 期间本票独立持有的强引用

        RequestRecord*              next{nullptr};              // 作业订阅链（仅所有者线程）
        AssetRequestStatus          status{AssetRequestStatus::Pending};
        AssetError                  error{AssetError::None};
        AssetHandle                 handle{};
        std::uint32_t               type_code{0};
        std::uint16_t               layout_index{0};
        std::uint32_t               view_version{0};
        std::uint32_t               group{0};                   // 本票请求的资源组（仅所有者线程；0 = 默认组）
        const void*                 data{nullptr};
        std::size_t                 size{0};
    };

    /**
     *  异步作业：一次同键合并的读取/选路/解码，由所有者创建并在安全点结算。
     */
    struct AsyncJob
    {
        std::atomic<std::uint32_t>  refs{1};                    // 管理者在途表 1 份 + 订阅记录 + 队列条目
        std::atomic<std::uint32_t>  subscribers{0};             // 仍等待结果的有效票据数
        std::atomic<bool>           cancel_requested{false};    // 已取消（全部订阅离开 / 关闭排空）

        const ManagerState*         state{nullptr};              // 冻结只读状态；生命周期由所有者保证到线程 join
        AsyncJob*                   next_inflight{nullptr};      // 在途链（仅所有者线程）

        // 提交键（所有者构造后只读；进入同键合并比较；组不进入合并键，只按订阅票据分别记账）
        std::uint32_t               type_code{0};
        std::uint16_t               layout_index{0};
        std::uint32_t               view_version{0};
        std::size_t                 max_bytes{0};
        char                        variant[kMaxVariantBytes + 1] = {};
        char                        requested_format_key[kMaxKeyBytes + 1] = {};
        char                        policy_codec_id[kMaxCodecIdBytes + 1] = {};    // 静态策略身份（去重键）
        std::uint32_t               policy_codec_version{0};
        bool                        has_policy{false};
        CodecDesc                   policy{};                    // has_policy 时有效（string_view 指向策略静态常量）
        char*                       relative_path{nullptr};       // new[]（含结尾 NUL）
        std::uint32_t               relative_path_length{0};
        std::uint64_t               work_sequence{0};            // 提交时分配的工作序号（迟到结果比较）
        std::size_t                 source_budget{0};            // 所有者提交时快照的单次来源上限

        // 工作线程写入、完成队列锁转交所有者
        StageResult                 stage{};
        bool                        staged{false};               // stage.storage 是否持有未发布载荷
        bool                        staging_counted{false};      // 是否已计入暂存字节预算

        // 订阅链表（仅所有者线程；头指针归作业）
        RequestRecord*              subscribers_head{nullptr};
        std::uint16_t               pending_group_mask{0};      // 已计入各组 pending_requests 的具名组位（仅所有者线程）
    };

    inline void job_retain(AsyncJob* job) noexcept
    {
        if (job != nullptr)
        {
            job->refs.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    inline void job_release(AsyncJob* job) noexcept
    {
        if (job == nullptr)
        {
            return;
        }
        if (job->refs.fetch_sub(1u, std::memory_order_acq_rel) == 1u)
        {
            // 不变量：此时若仍有暂存，最后一个引用必在所有者线程（完成队列引用由所有者结算时释放）
            if (job->staged)
            {
                release_payload_storage(job->stage.storage);
                job->staged = false;
            }
            delete[] job->relative_path;
            delete job;
        }
    }

    inline void request_record_release(RequestRecord* record) noexcept
    {
        if (record == nullptr)
        {
            return;
        }
        if (record->refs.fetch_sub(1u, std::memory_order_acq_rel) == 1u)
        {
            const void* revision = record->held_revision.exchange(nullptr, std::memory_order_acq_rel);
            if (revision != nullptr)
            {
                release_lease(revision);
            }
            delete record;
        }
    }

    /**
     *  @brief 把记录与作业的订阅计数分离（幂等；票据取消/销毁与所有者结算共用）
     *  @note 最后一个订阅者离开时置作业取消标志；可在任意线程调用（只用原子字段）
     */
    inline void detach_record_from_job(RequestRecord& record) noexcept
    {
        if (record.detached.exchange(true, std::memory_order_acq_rel))
        {
            return;
        }
        AsyncJob* job = record.job.exchange(nullptr, std::memory_order_acq_rel);
        if (job == nullptr)
        {
            return;
        }
        if (job->subscribers.fetch_sub(1u, std::memory_order_acq_rel) == 1u)
        {
            job->cancel_requested.store(true, std::memory_order_release);
        }
        job_release(job);
    }
} // namespace ID::Asset::Detail
