#include "IDAsset/Runtime/AssetRequest.hpp"

#include "IDAsset/Runtime/AssetLease.hpp"
#include "Runtime/Async/AsyncTypes.hpp"

/**
 *  IDAsset 内部：异步票据的导出操作（查询、取消、取走与释放）。
 *
 *  线程边界：
 *  - `request_poll` / `request_cancel` / `request_take` 由所有者线程串行调用；
 *  - `release_request_ticket` 默认在所有者线程调用；允许在其它线程调用时，调用方必须保证没有其它线程
 *    并发操作同一张票；它只做原子引用递减、退订与本票结果引用释放，不触碰 ManagerState；
 *  - 状态、句柄与数据字段只在所有者线程读写；跨线程共享的字段（引用计数、票据存活、订阅分离、
 *    作业指针、结果强引用）全部用原子。
 */

namespace ID::Asset::Detail
{
    RequestSnapshot request_poll(const RequestRecord* record) noexcept
    {
        RequestSnapshot snapshot{};
        if (record == nullptr)
        {
            snapshot.status = AssetRequestStatus::Invalid;
            snapshot.error = AssetError::InvalidHandle;
            return snapshot;
        }
        snapshot.status = record->status;
        snapshot.error = record->error;
        snapshot.handle = record->handle;
        return snapshot;
    }

    void request_cancel(RequestRecord* record) noexcept
    {
        if (record == nullptr)
        {
            return;
        }
        if (record->status == AssetRequestStatus::Pending)
        {
            record->status = AssetRequestStatus::Cancelled;
            record->error = AssetError::Cancelled;
            detach_record_from_job(*record);
            return;
        }
        if (record->status == AssetRequestStatus::Ready)
        {
            const void* revision = record->held_revision.exchange(nullptr, std::memory_order_acq_rel);
            if (revision != nullptr)
            {
                release_lease(revision);
            }
            record->handle = AssetHandle{};
            record->data = nullptr;
            record->size = 0;
            record->status = AssetRequestStatus::Cancelled;
            record->error = AssetError::Cancelled;
        }
    }

    RequestTake request_take(RequestRecord* record) noexcept
    {
        RequestTake take{};
        if (record == nullptr)
        {
            take.error = AssetError::InvalidHandle;
            return take;
        }
        if (record->status == AssetRequestStatus::Pending)
        {
            take.error = AssetError::NotReady;
            return take;
        }
        if (record->status == AssetRequestStatus::Failed)
        {
            take.error = (record->error != AssetError::None) ? record->error : AssetError::InvalidData;
            return take;
        }
        if (record->status == AssetRequestStatus::Cancelled)
        {
            take.error = AssetError::Cancelled;
            return take;
        }
        if (record->status != AssetRequestStatus::Ready)
        {
            take.error = AssetError::InvalidHandle;     // 空票、已取走或无效状态
            return take;
        }

        const void* revision = record->held_revision.exchange(nullptr, std::memory_order_acq_rel);
        if (revision == nullptr)
        {
            take.error = AssetError::InvalidData;       // 内部不变量破坏：Ready 必须持有强引用
            return take;
        }
        take.payload.revision = revision;
        take.payload.data = record->data;
        take.payload.size = record->size;
        take.handle = record->handle;
        take.error = AssetError::None;

        // 结果所有权已转移给调用方：票置空，避免二次取走
        record->status = AssetRequestStatus::Invalid;
        record->error = AssetError::None;
        record->handle = AssetHandle{};
        record->data = nullptr;
        record->size = 0;
        return take;
    }

    void release_request_ticket(RequestRecord* record) noexcept
    {
        if (record == nullptr)
        {
            return;
        }
        record->ticket_alive.store(false, std::memory_order_release);
        detach_record_from_job(*record);
        request_record_release(record);
    }
} // namespace ID::Asset::Detail
