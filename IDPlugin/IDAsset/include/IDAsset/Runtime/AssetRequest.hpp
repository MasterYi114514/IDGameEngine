#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Runtime/AssetGroup.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"
#include "IDAsset/Runtime/LoadOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"

/**
 *  异步加载请求与票据（`AssetRequest<T>`）：所有者线程提交，工作线程只做 I/O 与解码暂存，
 *  所有者 `pump_completions` 在安全点非阻塞发布；每张票据独立持有结果直到取走或释放。
 *
 *  调度与线程（已实现的实际语义）：
 *  1. `AssetManager::request<T>` 只在所有者线程调用：做路径/键/挂载/组校验、冻结注册表、分配工作序号、
 *     同 `(来源相对路径, TypeCode, layout_index, view_version, variant, 请求的格式键, 静态策略身份, LoadOptions::max_bytes)`
 *     全键的在途合并，然后入队；**组不进入合并键**：同来源/完整逻辑键/输入修订的跨组在途请求合并为
 *     一次读取/解析，共享同一发布修订与句柄，结果不随提交先后或工作序号变化。
 *  2. IDAsset 维护固定数量的工作线程（`AsyncConfig::worker_threads`，默认 2）：只做挂载根有界读文件、
 *     选路探测、解析/反序列化/校验与私有暂存；不触碰全局槽表、缓存、预算计数与结构变更。
 *     工作线程上执行消费者 `parse` / `deserialize` / `validate` 回调（与同步加载的"仅所有者线程"不同），
 *     回调必须线程安全且不得重入 Manager；暂存载荷的释放（含外部 `destroy` 回调）只在所有者线程发生。
 *  3. 完成结果进入有界完成队列；`AssetManager::pump_completions` 只做非阻塞出队与发布/失败/取消结算，
 *     不等待工作线程、不做 I/O。`AssetRequest<T>::poll` 只读票据状态，不驱动完成、不阻塞。
 *     组只影响记账、组配额与按组释放：发布时按各存活订阅票据的请求组分别检查并计入组驻留配额
 *     （同一修订对每个成员组各逻辑计费一次，全局驻留仍只按数据计一次；缓存复用同样入账，不得绕过
 *     组配额）；某组配额不足时该组票据以 `OutOfBudget` 结算，其它达到额度的组仍可 `Ready` 并共享
 *     同一修订。组在途请求数按该组未结算的作业数计，同键合并的票据共享一个作业。
 *  4. 每张票据独立持有自己的强引用（`Ready` 时 1 份修订引用）；`cancel()` / 析构只撤销本票订阅与
 *     本票结果，不影响其它票据与其它组。同一作业的最后一个订阅者离开时置取消标志，工作线程跳过
 *     剩余工作、所有者丢弃暂存而不发布；单票取消不连带取消合并作业中的其它组票据。
 *  5. 关闭（Draining）：`shutdown()` 先取消全部在途作业、等待工作线程结束并丢弃未发布暂存；未取走结果
 *     的票据保持 `Ready` 并继续使关闭返回 `false`（`Busy` 语义），票据与租约释放后重试才完成关闭。
 *     已取消/失败的票据在关闭后仍可安全查询与销毁。
 *  6. 未覆盖：预留句柄（提交即占槽的 `Reserved` 状态）未实现——`handle()` 只在 `Ready` 后有效；
 *     依赖图/硬软依赖等待与环检测、异步内存来源请求（`load_memory` 只有同步路径）未实现。
 */

namespace ID::Asset
{
    class AssetManager;

    inline constexpr std::uint32_t  kDefaultAsyncWorkers        = 2u;
    inline constexpr std::uint32_t  kMaxAsyncWorkerThreads      = 8u;
    inline constexpr std::uint32_t  kDefaultAsyncInflightJobs   = 64u;
    inline constexpr std::uint32_t  kMaxAsyncInflightJobs       = 1024u;
    inline constexpr std::size_t    kDefaultAsyncStagingBytes   = 64u * 1024u * 1024u;

    /**
     *  异步请求子系统配置：只在 `start()`（或首次隐式冻结）之前可设置，后一次整体覆盖前一次。
     *  字段为 0 表示使用默认值。
     */
    struct AsyncConfig
    {
        std::uint32_t   worker_threads      = 0;    // 0 = 2；否则 1..8
        std::uint32_t   max_inflight_jobs   = 0;    // 0 = 64；否则 1..1024（在途作业数 = 队列长度上限）
        std::size_t     max_staging_bytes   = 0;    // 0 = 64 MiB；解码完成后暂存字节的合计上限
    };

    static_assert(std::is_trivially_copyable_v<AsyncConfig>, "AsyncConfig 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<AsyncConfig>, "AsyncConfig 必须标准布局");

    /**
     *  票据状态（哨兵 `Invalid` 放最后，不是合法等待态）。
     */
    enum class AssetRequestStatus : std::uint8_t
    {
        Pending     = 0,    // 已提交，尚未由 pump_completions 结算
        Ready       = 1,    // 已发布：结果由本票据独立持有，直到 take() 取走或票据释放/取消
        Failed      = 2,    // 结算失败：错误码见 error()
        Cancelled   = 3,    // 已取消（票据 cancel()、最后一个订阅者离开或关闭排空）
        Invalid     = 4,    // 哨兵：空票、已移动或已 take() 取走
    };

    static_assert(sizeof(AssetRequestStatus) == sizeof(std::uint8_t), "AssetRequestStatus 必须是单字节状态码");

    /**
     *  单次异步请求的选项（跨模块 POD）。
     */
    struct RequestOptions
    {
        SelectOptions   select{};                       // 显式格式键与变体
        LoadOptions     load{};                         // 单次来源字节上限（进入去重键）
        AssetGroupId    group = kAssetGroupDefault;     // 资源组（不进合并键；影响记账、组配额与按组释放）
    };

    static_assert(std::is_trivially_copyable_v<RequestOptions>, "RequestOptions 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<RequestOptions>, "RequestOptions 必须标准布局");

    namespace Detail
    {
        struct RequestRecord;

        /**
         *  提交结果（跨模块 POD）：成功时 record 为新票据记录（引用计数 2），失败时 error 非 None。
         */
        struct RequestSubmission
        {
            RequestRecord*  record  = nullptr;
            AssetError      error   = AssetError::None;
        };

        static_assert(std::is_trivially_copyable_v<RequestSubmission>, "RequestSubmission 必须是跨模块 POD");
        static_assert(std::is_standard_layout_v<RequestSubmission>, "RequestSubmission 必须标准布局");

        /**
         *  票据状态快照（跨模块 POD）。
         */
        struct RequestSnapshot
        {
            AssetRequestStatus  status  = AssetRequestStatus::Invalid;
            AssetError          error   = AssetError::None;
            AssetHandle         handle{};
        };

        /**
         *  取走结果的结果（跨模块 POD）：成功时 payload 的所有权转移给调用方（一份强引用）。
         */
        struct RequestTake
        {
            LeasePayload    payload{};
            AssetHandle     handle{};
            AssetError      error   = AssetError::None;
        };

        static_assert(std::is_trivially_copyable_v<RequestSnapshot>, "RequestSnapshot 必须是跨模块 POD");
        static_assert(std::is_standard_layout_v<RequestSnapshot>, "RequestSnapshot 必须标准布局");
        static_assert(std::is_trivially_copyable_v<RequestTake>, "RequestTake 必须是跨模块 POD");
        static_assert(std::is_standard_layout_v<RequestTake>, "RequestTake 必须标准布局");

        /**
         *  @brief 读取票据当前状态（不驱动完成、不阻塞）
         *  @param record 票据内部记录；nullptr 返回 `Invalid`
         *  @note 所有者线程调用；只反映最近一次 `pump_completions` 结算后的状态
         */
        ID_ASSET_API RequestSnapshot request_poll(const RequestRecord* record) noexcept;

        /**
         *  @brief 取消一张票据：未结算则撤销订阅，已就绪则释放本票持有的结果
         *  @param record 票据内部记录；nullptr 为无操作
         *  @note 所有者线程调用；不影响同一作业的其它票据；多次调用幂等
         */
        ID_ASSET_API void request_cancel(RequestRecord* record) noexcept;

        /**
         *  @brief 取走票据已持有的结果并把票据置空（所有权转移一份强引用）
         *  @param record 票据内部记录
         *  @return 成功返回修订载荷、句柄与 `None`；`Pending` → `NotReady`；`Failed` → 记录的错误码；
         *          `Cancelled` → `Cancelled`；空票/已取走 → `InvalidHandle`
         *  @note 所有者线程调用；成功后票据不再持有结果，应最终经 `AssetLease<T>` 释放
         */
        ID_ASSET_API RequestTake request_take(RequestRecord* record) noexcept;

        /**
         *  @brief 释放票据引用（未取走的结果随之释放，未完成请求撤销本票订阅；幂等）
         *  @param record 票据内部记录；nullptr 为无操作
         *  @note 默认在所有者线程调用；允许在任意线程调用时，调用方必须保证没有其它线程并发操作同一张票
         *        （只做原子引用递减、退订与结果引用释放，不触碰管理器状态）
         */
        ID_ASSET_API void release_request_ticket(RequestRecord* record) noexcept;
    } // namespace Detail

    /**
     *  异步请求票据（只移）：每张票据独立持有自己的结果引用。
     *  @tparam T 已由 `AssetTraits<T>` 接入的语义资源类型
     *  @note 除析构外，所有成员函数必须由所有者线程串行调用；移动把源置为空票
     */
    template <IsAssetType T>
    class AssetRequest
    {
    public:
        using View = typename AssetTraits<T>::View;

        AssetRequest() noexcept = default;

        ~AssetRequest() noexcept
        {
            reset();
        }

        AssetRequest(const AssetRequest&) = delete;
        AssetRequest& operator=(const AssetRequest&) = delete;

        AssetRequest(AssetRequest&& other) noexcept
            : m_record(other.m_record)
        {
            other.m_record = nullptr;
        }

        AssetRequest& operator=(AssetRequest&& other) noexcept
        {
            if (this != &other)
            {
                reset();
                m_record = other.m_record;
                other.m_record = nullptr;
            }
            return *this;
        }

        /**
         *  @brief 票据是否还绑着一个请求记录（空票与已移动的票返回 false）
         */
        [[nodiscard]] bool is_valid() const noexcept
        {
            return m_record != nullptr;
        }

        /**
         *  @brief 当前状态；不驱动完成、不阻塞
         *  @note 完成只由所有者线程的 `AssetManager::pump_completions` 结算
         */
        [[nodiscard]] AssetRequestStatus poll() const noexcept
        {
            return Detail::request_poll(m_record).status;
        }

        /**
         *  @brief 结算失败时的错误码；未失败返回 `None`
         */
        [[nodiscard]] AssetError error() const noexcept
        {
            return Detail::request_poll(m_record).error;
        }

        /**
         *  @brief 已发布结果时的资源句柄；`Pending` / `Failed` / `Cancelled` / 空票返回无效句柄
         *  @note 预留句柄（提交即占槽）未实现：句柄只在 `Ready` 后有效
         */
        [[nodiscard]] AssetHandle handle() const noexcept
        {
            return Detail::request_poll(m_record).handle;
        }

        /**
         *  @brief 取消本票：未结算则撤销订阅，已就绪则释放本票持有的结果
         *  @note 不影响同一作业的其它票据；幂等
         */
        void cancel() noexcept
        {
            Detail::request_cancel(m_record);
        }

        /**
         *  @brief 取走就绪结果并转移所有权
         *  @return 成功返回固定修订的租约（调用方负责释放）；未就绪 → `NotReady`；失败 → 该错误码；
         *          已取消 → `Cancelled`；空票或已取走 → `InvalidHandle`
         *  @note 实现位于 `IDAsset/Runtime/AssetManager.hpp`（构造 `AssetLease<T>` 需要完整管理器声明，
         *        使用 `take()` 时两个头都必须可见）
         */
        [[nodiscard]] Result<AssetLease<T>> take() noexcept;

        /**
         *  @brief 放弃票据：未取走的结果一并释放，未完成请求撤销本票订阅（等价析构）
         */
        void reset() noexcept
        {
            if (m_record != nullptr)
            {
                Detail::release_request_ticket(m_record);
                m_record = nullptr;
            }
        }

    private:
        friend class AssetManager;

        explicit AssetRequest(Detail::RequestRecord* record) noexcept
            : m_record(record)
        {
        }

        Detail::RequestRecord* m_record = nullptr;
    };
} // namespace ID::Asset
