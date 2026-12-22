#include "benchmark_idasset.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "IDAsset.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Runtime/AssetGroup.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/AssetReadBatch.hpp"
#include "IDAsset/Runtime/AssetRequest.hpp"
#include "IDAsset/Runtime/LoadOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"
#include "IDAsset/Types/Blob.hpp"
#include "IDAsset/Types/Text.hpp"
#include "benchmark_support.hpp"
#include "idasset/idasset_test_support.hpp"

/**
 *  IDAsset P3 正确性用例（异步、读批次、热重载、资源组与线程/对齐语义）：
 *  - 异步请求同键合并只解析一次；不同具名组同逻辑键同输入修订合并为精确一次解析、共享同一发布句柄
 *    （可控 gated threadSafe codec 验证 A→B 与 B→A 两种提交顺序，两票提交完成前不发布）；
 *  - 同键跨组在途合并按组配额分流：一组额度不足（限额低于实际输出或已有余额占用）只该组票以
 *    OutOfBudget 失败、另一组票据 Ready 并取到真实内容；失败组无成员关系、无预算泄漏，持足额组
 *    租约时释放失败组成功（不误称成员），互换两组的订阅顺序均成立；
 *  - 缓存复用按请求组首次入组再查逻辑配额：额度不足组不得白嫖（票 OutOfBudget、驻留 0）、额度恰好
 *    足额组可入组并与发布组共享同一活修订句柄、重复同组请求不双计、释放组 A 后仍可经同一句柄
 *    acquire 组 B 持有内容、释放最后成员组后回收；复用证据取自句柄按位相同与组记账，不取解析次数；
 *  - 两个具名组实际持有共享修订：有外部租约时 release_group → Busy 且不部分改变；两租约释放后释放组 A
 *    不抢卸仍被组 B 持有的物理数据（contains/acquire 完全有效）；释放最后组 B 后句柄失效；
 *    assign_group 的单归属迁移与组持有独立；单票取消跨组不影响另一票；组预算不足不窃取他组资源；
 *    票据取走/重复取走；
 *  - 取消：合并票中取消一张不影响其它票；Ready 后取消只释放本票结果；空票与非法取走；
 *  - 关闭（Draining）：Ready 未取走票据阻止关闭、待关闭票据按 Busy 拒绝新请求、待结算请求被取消排空；
 *    活动读批次阻止关闭；
 *  - 读批次：start 前 Busy、只允许一个活动批次、resolve/resolve_batch 正反例与缓冲不足不越界、
 *    结构性变化（卸载/清空/发布/热重载/回收/按组释放/同步加载）返回 Busy、assign_group 允许；
 *  - 热重载：句柄/代数不变、旧租约继续持有旧修订、旧修订计入组预算并在释放后的安全点回收、
 *    失败重载保留旧修订；
 *  - 资源组：创建/重名/非法名/分配组预算 OutOfBudget/按组释放 Busy 与成功/默认组拒绝；
 *    按预算回收不强删有租约项；
 *  - 线程与对齐：OwnerThreadOnly 自定义 codec 的异步请求被显式拒绝且不调用回调；
 *    is_thread_safe codec 的异步 parse/validate 在工作线程执行、adopt 外部存储按 16 字节对齐且
 *    destroy 在 owner 线程释放。
 *
 *  纪律：只经公开接口断言；所有异步等待有界超时，避免死等；夹具运行时生成在构建临时目录。
 */

namespace
{
    namespace IdAssetTest = ID::Bench::IdAssetTest;

    using ID::Asset::AssetBuilder;
    using ID::Asset::AssetError;
    using ID::Asset::AssetGroupDesc;
    using ID::Asset::AssetGroupId;
    using ID::Asset::AssetGroupStats;
    using ID::Asset::AssetLease;
    using ID::Asset::AssetManager;
    using ID::Asset::AssetReadBatch;
    using ID::Asset::AssetRequest;
    using ID::Asset::AssetRequestStatus;
    using ID::Asset::Blob;
    using ID::Asset::CodecDesc;
    using ID::Asset::ImportContext;
    using ID::Asset::LoadOptions;
    using ID::Asset::PayloadView;
    using ID::Asset::RequestOptions;
    using ID::Asset::SelectOptions;
    using ID::Asset::Text;
    using ID::Bench::Check;
    using ID::Bench::ReportLine;
    using ID::Bench::Skip;
    using ID::Bench::TempPath;

    constexpr const char* kRedirectUnavailable =
        "环境不适用：StdoutRedirect 无法建立（非 Windows 平台未实现），生命周期入口的 IDLog 终端日志无法与报告输出分离";

    std::thread::id g_owner_thread = std::this_thread::get_id();

    bool begin_or_skip(const char* skip_name) noexcept
    {
        bool redirected = false;
        if (IdAssetTest::begin_session(redirected))
        {
            return true;
        }
        if (!redirected)
        {
            Skip(skip_name, kRedirectUnavailable);
        }
        else
        {
            Check(false, std::string(skip_name) + ".init",
                  IdAssetTest::with_last_error("前置：干净会话 init() 应返回 true，未建立可运行会话"));
        }
        return false;
    }

    bool end_session_checked(const char* check_name) noexcept
    {
        bool redirected = false;
        const bool ok = IdAssetTest::end_session(redirected);
        if (!redirected)
        {
            Skip(check_name, kRedirectUnavailable);
        }
        else
        {
            Check(ok, check_name, "收尾：静默 shutdown() 应完成关闭（无残留外部租约或活动读批次）");
        }
        return ok;
    }

    bool ensure_directory(const std::string& path) noexcept
    {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        error.clear();
        return std::filesystem::is_directory(path, error);
    }

    bool write_binary_file(const std::string& path, const void* data, std::size_t size) noexcept
    {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream.is_open())
        {
            return false;
        }
        if (size != 0)
        {
            stream.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        }
        stream.close();
        return !stream.fail();
    }

    bool write_text_file(const std::string& path, const std::string& text) noexcept
    {
        return write_binary_file(path, text.data(), text.size());
    }

    std::span<const std::byte> as_bytes(const void* data, std::size_t size) noexcept
    {
        if (size == 0)
        {
            return std::span<const std::byte>();
        }
        return std::span<const std::byte>(static_cast<const std::byte*>(data), size);
    }

    template <typename T>
    void CheckErrorOf(const ID::Asset::Result<T>& result, AssetError expected,
                      std::string_view name, std::string_view detail) noexcept
    {
        Check(!result && result.error() == expected, name,
              std::string(detail) + "；期望 " + ID::Asset::asset_error_name(expected) + "，实际 "
                  + ID::Asset::asset_error_name(result.error()));
    }

    template <typename Predicate>
    bool pump_until(AssetManager& assets, Predicate predicate, int timeout_ms = 5000) noexcept
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        for (;;)
        {
            (void)assets.pump_completions();
            if (predicate())
            {
                return true;
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }

    void pump_for(AssetManager& assets, int duration_ms)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(duration_ms);
        while (std::chrono::steady_clock::now() < deadline)
        {
            (void)assets.pump_completions();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        (void)assets.pump_completions();
    }

    template <typename T>
    bool pump_until_settled(AssetManager& assets, const AssetRequest<T>& request, int timeout_ms = 5000) noexcept
    {
        return pump_until(assets, [&request]() { return request.poll() != AssetRequestStatus::Pending; }, timeout_ms);
    }

    // ---- 异步/同步 codec 状态与回调 ----

    struct AsyncState
    {
        std::atomic<int>    parse_count         { 0 };
        std::atomic<int>    validate_count      { 0 };
        std::atomic<bool>   parse_on_owner      { false };
        std::atomic<bool>   validate_on_owner   { false };
        std::atomic<bool>   parse_off_owner     { false };
        std::atomic<bool>   validate_off_owner  { false };
        bool                fail_validate       = false;

        void reset() noexcept
        {
            parse_count.store(0);
            validate_count.store(0);
            parse_on_owner.store(false);
            validate_on_owner.store(false);
            parse_off_owner.store(false);
            validate_off_owner.store(false);
            fail_validate = false;
        }
    };

    AssetError async_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
    {
        auto* state = static_cast<AsyncState*>(user);
        state->parse_count.fetch_add(1, std::memory_order_relaxed);
        const bool on_owner = std::this_thread::get_id() == g_owner_thread;
        state->parse_on_owner.store(state->parse_on_owner.load() || on_owner, std::memory_order_relaxed);
        state->parse_off_owner.store(state->parse_off_owner.load() || !on_owner, std::memory_order_relaxed);
        char buffer[512] = {};
        if (context.input.size + 2 > sizeof(buffer))
        {
            return AssetError::OutOfBudget;
        }
        buffer[0] = 'W';
        buffer[1] = '|';
        if (context.input.size > 0)
        {
            std::memcpy(buffer + 2, context.input.data, context.input.size);
        }
        return builder.set_payload(buffer, context.input.size + 2, 0);
    }

    AssetError async_validate(void* user, PayloadView payload) noexcept
    {
        auto* state = static_cast<AsyncState*>(user);
        state->validate_count.fetch_add(1, std::memory_order_relaxed);
        const bool on_owner = std::this_thread::get_id() == g_owner_thread;
        state->validate_on_owner.store(state->validate_on_owner.load() || on_owner, std::memory_order_relaxed);
        state->validate_off_owner.store(state->validate_off_owner.load() || !on_owner, std::memory_order_relaxed);
        if (state->fail_validate)
        {
            return AssetError::InvalidData;
        }
        const auto* bytes = static_cast<const std::byte*>(payload.data);
        if (payload.size < 2 || bytes == nullptr || bytes[0] != std::byte{ 'W' }
            || bytes[1] != std::byte{ '|' })
        {
            return AssetError::InvalidData;
        }
        return AssetError::None;
    }

    struct OwnerOnlyState
    {
        std::atomic<int> parse_count{ 0 };
    };

    AssetError owner_only_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
    {
        auto* state = static_cast<OwnerOnlyState*>(user);
        state->parse_count.fetch_add(1, std::memory_order_relaxed);
        return builder.set_payload(context.input.data, context.input.size, 0);
    }

    struct AdoptState
    {
        std::atomic<int>    parse_count         { 0 };
        std::atomic<int>    destroy_count       { 0 };
        std::atomic<bool>   parse_off_owner     { false };
        std::atomic<bool>   destroy_on_owner    { false };
        std::atomic<bool>   destroy_off_owner   { false };
    };

    struct OwnedBuffer
    {
        void*           base    = nullptr;
        const std::byte* data   = nullptr;
        std::size_t     size    = 0;
        AdoptState*     state   = nullptr;
    };

    void async_adopt_destroy(void* owner) noexcept
    {
        auto* owned = static_cast<OwnedBuffer*>(owner);
        if (owned == nullptr)
        {
            return;
        }
        AdoptState* state = owned->state;
        if (state != nullptr)
        {
            state->destroy_count.fetch_add(1, std::memory_order_relaxed);
            if (std::this_thread::get_id() == g_owner_thread)
            {
                state->destroy_on_owner.store(true, std::memory_order_relaxed);
            }
            else
            {
                state->destroy_off_owner.store(true, std::memory_order_relaxed);
            }
        }
        ::operator delete(owned->base, std::align_val_t{ 16 });
        delete owned;
    }

    AssetError async_adopt_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
    {
        auto* state = static_cast<AdoptState*>(user);
        state->parse_count.fetch_add(1, std::memory_order_relaxed);
        if (std::this_thread::get_id() != g_owner_thread)
        {
            state->parse_off_owner.store(true, std::memory_order_relaxed);
        }
        constexpr std::size_t kSize = 16;
        void* raw = ::operator new(kSize, std::align_val_t{ 16 }, std::nothrow);
        if (raw == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        auto* bytes = static_cast<std::byte*>(raw);
        std::memset(raw, 0, kSize);
        bytes[0] = std::byte{ 'A' };
        bytes[1] = std::byte{ '|' };
        const std::size_t copy_size = context.input.size < kSize - 2 ? context.input.size : kSize - 2;
        if (copy_size > 0 && context.input.data != nullptr)
        {
            std::memcpy(bytes + 2, context.input.data, copy_size);
        }
        auto* owned = new (std::nothrow) OwnedBuffer{};
        if (owned == nullptr)
        {
            ::operator delete(raw, std::align_val_t{ 16 });
            return AssetError::OutOfBudget;
        }
        owned->base = raw;
        owned->data = bytes;
        owned->size = kSize;
        owned->state = state;
        const AssetError error = builder.adopt_payload(owned, bytes, kSize, 16, &async_adopt_destroy);
        if (error != AssetError::None)
        {
            ::operator delete(raw, std::align_val_t{ 16 });
            delete owned;
        }
        return error;
    }

    bool register_async_codec(AssetManager& assets, AsyncState& state) noexcept
    {
        CodecDesc desc{};
        desc.type_key = "id.blob";
        desc.layout_key = "default";
        desc.format_key = "wpn.async.v1";
        desc.codec_id = "bench.async";
        desc.extension = "wpn";
        desc.codec_version = 1;
        desc.schema_version = 1;
        desc.alignment = 8;
        desc.is_full_file = true;
        desc.is_thread_safe = true;
        desc.user = &state;
        desc.parse = &async_parse;
        desc.validate = &async_validate;
        return static_cast<bool>(assets.register_codec(desc));
    }

    bool register_owner_only_codec(AssetManager& assets, OwnerOnlyState& state) noexcept
    {
        CodecDesc desc{};
        desc.type_key = "id.blob";
        desc.layout_key = "default";
        desc.format_key = "wpn.owner.v1";
        desc.codec_id = "bench.owner";
        desc.extension = "wpo";
        desc.codec_version = 1;
        desc.schema_version = 1;
        desc.alignment = 8;
        desc.is_full_file = true;
        desc.is_thread_safe = false;
        desc.user = &state;
        desc.parse = &owner_only_parse;
        return static_cast<bool>(assets.register_codec(desc));
    }

    bool register_adopt_codec(AssetManager& assets, AdoptState& state) noexcept
    {
        CodecDesc desc{};
        desc.type_key = "id.blob";
        desc.layout_key = "default";
        desc.format_key = "wpn.adopt.v1";
        desc.codec_id = "bench.adopt.async";
        desc.extension = "wpa";
        desc.codec_version = 1;
        desc.schema_version = 1;
        desc.alignment = 16;
        desc.is_full_file = true;
        desc.is_thread_safe = true;
        desc.user = &state;
        desc.parse = &async_adopt_parse;
        return static_cast<bool>(assets.register_codec(desc));
    }

    RequestOptions async_options(AssetGroupId group = ID::Asset::kAssetGroupDefault) noexcept
    {
        RequestOptions options{};
        options.select.format_key = "wpn.async.v1";
        options.group = group;
        return options;
    }

    // ---- 可控 gated threadSafe codec：parse 在放行前有界等待，确保两票提交完成时尚未发布 ----

    struct GatedState
    {
        std::mutex              mutex;
        std::condition_variable cv;
        std::atomic<int>        parse_count     { 0 };
        int                     parse_entered   = 0;        // 受 mutex 保护
        bool                    gate_open       = false;    // 受 mutex 保护

        bool wait_entered(int minimum_count, int timeout_ms) noexcept
        {
            std::unique_lock<std::mutex> lock(mutex);
            return cv.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                [this, minimum_count]() { return parse_entered >= minimum_count; });
        }

        void open_gate() noexcept
        {
            std::lock_guard<std::mutex> lock(mutex);
            gate_open = true;
            cv.notify_all();
        }
    };

    AssetError gated_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
    {
        auto* state = static_cast<GatedState*>(user);
        state->parse_count.fetch_add(1, std::memory_order_relaxed);
        {
            std::unique_lock<std::mutex> lock(state->mutex);
            ++state->parse_entered;
            state->cv.notify_all();
            // 有界等待：gate 未放行时最多等 10s，避免用例失败路径死锁；超时按 OutOfBudget 结算并暴露失败
            const bool opened = state->cv.wait_for(lock, std::chrono::milliseconds(10000),
                [state]() { return state->gate_open; });
            if (!opened)
            {
                return AssetError::OutOfBudget;
            }
        }
        char buffer[64] = {};
        buffer[0] = 'G';
        buffer[1] = '|';
        constexpr std::size_t kPrefixBytes = 2;
        const std::size_t copy_size = context.input.size < (sizeof(buffer) - kPrefixBytes)
            ? context.input.size : (sizeof(buffer) - kPrefixBytes);
        if (copy_size > 0 && context.input.data != nullptr)
        {
            std::memcpy(buffer + kPrefixBytes, context.input.data, copy_size);
        }
        return builder.set_payload(buffer, copy_size + kPrefixBytes, 0);
    }

    bool register_gated_codec(AssetManager& assets, GatedState& state) noexcept
    {
        CodecDesc desc{};
        desc.type_key = "id.blob";
        desc.layout_key = "default";
        desc.format_key = "wpn.gated.v1";
        desc.codec_id = "bench.gated";
        desc.extension = "wpg";
        desc.codec_version = 1;
        desc.schema_version = 1;
        desc.alignment = 8;
        desc.is_full_file = true;
        desc.is_thread_safe = true;
        desc.user = &state;
        desc.parse = &gated_parse;
        return static_cast<bool>(assets.register_codec(desc));
    }

    RequestOptions gated_options(AssetGroupId group) noexcept
    {
        RequestOptions options{};
        options.select.format_key = "wpn.gated.v1";
        options.group = group;
        return options;
    }

    // 同一文件的自动选路请求（空格式键经 .wpg 扩展名落到同一 gated codec）：
    // 请求格式键不同故不与显式键作业合并，但发布缓存键（解析后格式键/codec/指纹/大小）相同
    RequestOptions gated_auto_options(AssetGroupId group) noexcept
    {
        RequestOptions options{};
        options.group = group;
        return options;
    }

    // ---- 用例：异步请求合并、取消、failed 与 owner-thread 回调 ----

    void CaseAsyncCoalescingAndCallbacks() noexcept
    {
        const std::string root = TempPath("idasset/p3/async");
        const bool dirs_ok = ensure_directory(root + "/weapons");
        const bool fixtures_ok =
            write_text_file(root + "/weapons/sword.wpn", "blade")
            && write_text_file(root + "/weapons/bow.wpn", "bow")
            && write_text_file(root + "/weapons/cancel.wpn", "cancel")
            && write_text_file(root + "/weapons/bad.wpn", "bad")
            && write_text_file(root + "/weapons/owner.wpo", "owner")
            && write_text_file(root + "/weapons/adopt.wpa", "adopt");
        Check(dirs_ok && fixtures_ok, "idasset.p3.async.fixtures_written",
              "前置：写入异步夹具文件");

        if (!begin_or_skip("idasset.p3.async.session"))
        {
            return;
        }
        AsyncState state{};
        OwnerOnlyState owner_state{};
        AdoptState adopt_state{};
        AssetManager& assets = AssetManager::instance();

        ID::Asset::AsyncConfig bad_async{};
        bad_async.worker_threads = 9;
        CheckErrorOf(assets.configure_async(bad_async), AssetError::InvalidData,
                     "idasset.p3.async.worker_threads_over_max_rejected",
                     "worker_threads=9 超过上限 8 → InvalidData");
        bad_async = ID::Asset::AsyncConfig{};
        bad_async.max_inflight_jobs = 2049;
        CheckErrorOf(assets.configure_async(bad_async), AssetError::InvalidData,
                     "idasset.p3.async.inflight_over_max_rejected",
                     "max_inflight_jobs=2049 超过上限 1024 → InvalidData");
        ID::Asset::AsyncConfig async_config{};
        async_config.worker_threads = 2;
        async_config.max_inflight_jobs = 8;
        async_config.max_staging_bytes = 1u << 20;
        Check(static_cast<bool>(assets.configure_async(async_config)), "idasset.p3.async.configure_async_ok",
              "configure_async 在 start 前配置工作线程/在途/暂存上限成功");
        Check(register_async_codec(assets, state), "idasset.p3.async.register_codec_ok",
              "注册线程安全异步 codec（wpn.async.v1，对齐 8）成功");
        Check(register_owner_only_codec(assets, owner_state), "idasset.p3.async.owner_codec_ok",
              "注册 OwnerThreadOnly codec（wpn.owner.v1）成功");
        Check(register_adopt_codec(assets, adopt_state), "idasset.p3.async.adopt_codec_ok",
              "注册线程安全 adopt codec（wpn.adopt.v1，对齐 16）成功");
        Check(static_cast<bool>(assets.mount(root)), "idasset.p3.async.mount_ok", "挂载异步夹具根成功");

        // 同键合并：两个票据共享一个作业，parse/validate 各一次；直到 pump 前状态保持 Pending
        auto first = assets.request<Blob>("weapons/sword.wpn", async_options());
        auto second = assets.request<Blob>("weapons/sword.wpn", async_options());
        Check(static_cast<bool>(first) && static_cast<bool>(second), "idasset.p3.async.submit_two_ok",
              "同键两个异步请求提交成功");
        if (first && second)
        {
            AssetRequest<Blob> ticket_a = std::move(first).value();
            AssetRequest<Blob> ticket_b = std::move(second).value();
            Check(ticket_a.is_valid() && ticket_b.is_valid()
                      && ticket_a.poll() == AssetRequestStatus::Pending
                      && ticket_b.poll() == AssetRequestStatus::Pending,
                  "idasset.p3.async.pending_before_pump",
                  "提交后未调用 pump_completions 时票据为 Pending");
            CheckErrorOf(ticket_a.take(), AssetError::NotReady,
                         "idasset.p3.async.take_pending_not_ready", "Pending 票据 take() → NotReady");
            const bool ready = pump_until(assets, [&ticket_a, &ticket_b]()
            {
                return ticket_a.poll() == AssetRequestStatus::Ready
                    && ticket_b.poll() == AssetRequestStatus::Ready;
            });
            Check(ready, "idasset.p3.async.both_ready_after_pump", "pump_completions 后两张票据均 Ready");
            Check(state.parse_count.load() == 1 && state.validate_count.load() == 1,
                  "idasset.p3.async.coalesced_single_parse",
                  "同 (路径/类型/布局/变体/格式/选项/组) 的并发请求合并为一次读取/解析/校验");
            Check(state.parse_off_owner.load() && !state.parse_on_owner.load()
                      && state.validate_off_owner.load() && !state.validate_on_owner.load(),
                  "idasset.p3.async.thread_safe_callbacks_on_worker",
                  "is_thread_safe=true 的 parse/validate 在 IDAsset 工作线程执行（非 owner 线程）");
            Check(ticket_a.handle() == ticket_b.handle() && ticket_a.handle().is_valid(),
                  "idasset.p3.async.merged_tickets_share_handle",
                  "合并票据指向同一已发布修订与句柄");
            auto lease_a_result = ticket_a.take();
            auto lease_b_result = ticket_b.take();
            Check(static_cast<bool>(lease_a_result) && static_cast<bool>(lease_b_result),
                  "idasset.p3.async.take_both_ok", "两张票据各自 take() 成功并独立持有结果");
            if (lease_a_result && lease_b_result)
            {
                AssetLease<Blob> lease_a = std::move(lease_a_result).value();
                AssetLease<Blob> lease_b = std::move(lease_b_result).value();
                const std::span<const std::byte> view_a = lease_a.view().bytes;
                const std::span<const std::byte> view_b = lease_b.view().bytes;
                Check(view_a.size() == 7 && std::memcmp(view_a.data(), "W|blade", 7) == 0
                          && view_b.size() == 7 && std::memcmp(view_b.data(), "W|blade", 7) == 0,
                      "idasset.p3.async.canonical_payload_content",
                      "异步 parse 结果经票据租约可见（W|blade）");
                const ID::Asset::AssetHandle handle = lease_a.handle();
                CheckErrorOf(ticket_a.take(), AssetError::InvalidHandle,
                             "idasset.p3.async.take_twice_invalid", "已取走票据再次 take() → InvalidHandle");
                lease_a.reset();
                lease_b.reset();
                Check(static_cast<bool>(assets.unload(handle)), "idasset.p3.async.unload_ok",
                      "两张租约释放后卸载共享槽位成功");
            }
            else
            {
                ticket_a.reset();
                ticket_b.reset();
                if (ticket_a.handle().is_valid())
                {
                    (void)assets.unload(ticket_a.handle());
                }
            }
        }

        // 合并请求中取消一张票不影响其它票；Ready 后取消只释放本票结果
        state.reset();
        auto cancel_pair_a = assets.request<Blob>("weapons/bow.wpn", async_options());
        auto cancel_pair_b = assets.request<Blob>("weapons/bow.wpn", async_options());
        if (cancel_pair_a && cancel_pair_b)
        {
            AssetRequest<Blob> ticket_a = std::move(cancel_pair_a).value();
            AssetRequest<Blob> ticket_b = std::move(cancel_pair_b).value();
            ticket_a.cancel();
            Check(ticket_a.poll() == AssetRequestStatus::Cancelled && ticket_a.error() == AssetError::Cancelled,
                  "idasset.p3.async.cancel_pending_state",
                  "Pending 票据 cancel() 后状态 Cancelled、错误码 Cancelled");
            CheckErrorOf(ticket_a.take(), AssetError::Cancelled,
                         "idasset.p3.async.cancel_pending_take", "已取消票据 take() → Cancelled");
            Check(ticket_b.poll() == AssetRequestStatus::Pending, "idasset.p3.async.cancel_other_stays_pending",
                  "取消一张合并票不影响另一张票（pump 前仍为 Pending）");
            const bool ready = pump_until(assets, [&ticket_b]()
            {
                return ticket_b.poll() == AssetRequestStatus::Ready;
            });
            Check(ready && state.parse_count.load() == 1, "idasset.p3.async.cancel_other_succeeds",
                  "另一张票正常 Ready 且同一作业只解析一次");
            auto lease_result = ticket_b.take();
            ID::Asset::AssetHandle handle{};
            if (lease_result)
            {
                AssetLease<Blob> lease = std::move(lease_result).value();
                handle = lease.handle();
                const std::span<const std::byte> view = lease.view().bytes;
                Check(view.size() == 5 && std::memcmp(view.data(), "W|bow", 5) == 0,
                      "idasset.p3.async.cancel_other_payload_ok", "未取消票据取回正确内容");
                lease.reset();
            }
            Check(handle.is_valid(), "idasset.p3.async.cancel_other_handle_valid", "未取消票据有有效句柄");

            // Ready 后取消
            state.reset();
            auto ready_cancel = assets.request<Blob>("weapons/cancel.wpn", async_options());
            if (ready_cancel)
            {
                AssetRequest<Blob> ticket_c = std::move(ready_cancel).value();
                const bool c_ready = pump_until(assets, [&ticket_c]()
                {
                    return ticket_c.poll() == AssetRequestStatus::Ready;
                });
                Check(c_ready, "idasset.p3.async.cancel_ready_precondition", "前置：第三张票据 Ready");
                const ID::Asset::AssetHandle handle_c = ticket_c.handle();
                ticket_c.cancel();
                Check(ticket_c.poll() == AssetRequestStatus::Cancelled
                          && ticket_c.error() == AssetError::Cancelled,
                      "idasset.p3.async.cancel_ready_state", "Ready 票据 cancel() 后状态 Cancelled");
                CheckErrorOf(ticket_c.take(), AssetError::Cancelled,
                             "idasset.p3.async.cancel_ready_take", "Ready 后取消的票据 take() → Cancelled");
                Check(assets.contains(handle_c), "idasset.p3.async.cancel_ready_keeps_slot",
                      "Ready 后取消只释放本票持有，槽位仍发布在表内");
                auto acquired = assets.acquire<Blob>(handle_c);
                Check(static_cast<bool>(acquired), "idasset.p3.async.cancel_ready_acquire_ok",
                      "取消票据后仍可经句柄 acquire 同一修订");
                if (acquired)
                {
                    acquired.value().reset();
                }
                Check(static_cast<bool>(assets.unload(handle_c)), "idasset.p3.async.cancel_ready_unload_ok",
                      "释放外部租约后可卸载该槽位");
            }
            if (handle.is_valid())
            {
                (void)assets.unload(handle);
            }
        }
        else
        {
            Check(false, "idasset.p3.async.cancel_pair_submit_ok", "前置：提交合并取消用例请求失败");
        }

        // 单票取消后等待作业结算：票据保持 Cancelled，不发布槽位
        state.reset();
        auto single_cancel = assets.request<Blob>("weapons/cancel.wpn", async_options());
        if (single_cancel)
        {
            AssetRequest<Blob> ticket_d = std::move(single_cancel).value();
            ticket_d.cancel();
            Check(ticket_d.poll() == AssetRequestStatus::Cancelled,
                  "idasset.p3.async.single_cancel_state", "单票立即取消 → Cancelled");
            pump_for(assets, 40);
            Check(ticket_d.poll() == AssetRequestStatus::Cancelled
                      && ticket_d.error() == AssetError::Cancelled,
                  "idasset.p3.async.single_cancel_stays_cancelled",
                  "最后一个订阅者离开后作业结算，票据仍为 Cancelled、不发布结果");
            CheckErrorOf(ticket_d.take(), AssetError::Cancelled,
                         "idasset.p3.async.single_cancel_take", "单票取消 take() → Cancelled");
            ticket_d.reset();
        }

        // 失败结算：validate 失败与文件缺失均经 pump 在票据上报告
        state.reset();
        state.fail_validate = true;
        auto bad_request = assets.request<Blob>("weapons/bad.wpn", async_options());
        Check(static_cast<bool>(bad_request), "idasset.p3.async.bad_submit_ok", "校验失败用例请求提交成功");
        if (bad_request)
        {
            AssetRequest<Blob> ticket_bad = std::move(bad_request).value();
            Check(pump_until_settled(assets, ticket_bad), "idasset.p3.async.bad_settled",
                  "校验失败作业由 pump_completions 结算");
            Check(ticket_bad.poll() == AssetRequestStatus::Failed
                      && ticket_bad.error() == AssetError::InvalidData,
                  "idasset.p3.async.bad_ticket_failed_invalid_data",
                  "validate 失败 → 票据 Failed 且 error=InvalidData");
            CheckErrorOf(ticket_bad.take(), AssetError::InvalidData,
                         "idasset.p3.async.bad_take_reports_error", "失败票据 take() 返回记录的错误码");
            Check(ticket_bad.handle() == ID::Asset::AssetHandle{}, "idasset.p3.async.bad_no_handle",
                  "失败票据不持有句柄");
            ticket_bad.reset();
        }
        state.fail_validate = false;

        auto missing_request = assets.request<Blob>("weapons/missing.wpn", async_options());
        Check(static_cast<bool>(missing_request), "idasset.p3.async.missing_submit_ok",
              "缺失文件请求提交成功（读取失败异步报告）");
        if (missing_request)
        {
            AssetRequest<Blob> ticket_missing = std::move(missing_request).value();
            Check(pump_until_settled(assets, ticket_missing), "idasset.p3.async.missing_settled",
                  "缺失文件作业由 pump_completions 结算");
            Check(ticket_missing.poll() == AssetRequestStatus::Failed
                      && ticket_missing.error() == AssetError::IoError,
                  "idasset.p3.async.missing_ticket_failed_io",
                  "文件不存在 → 票据 Failed 且 error=IoError");
            ticket_missing.reset();
        }

        // OwnerThreadOnly codec：异步路径显式拒绝且不调用回调
        owner_state.parse_count.store(0);
        RequestOptions owner_options{};
        owner_options.select.format_key = "wpn.owner.v1";
        auto owner_request = assets.request<Blob>("weapons/owner.wpo", owner_options);
        Check(static_cast<bool>(owner_request), "idasset.p3.async.owner_only_submit_ok",
              "OwnerThreadOnly codec 的异步请求提交成功（拒绝在结算时报告）");
        if (owner_request)
        {
            AssetRequest<Blob> ticket_owner = std::move(owner_request).value();
            Check(pump_until_settled(assets, ticket_owner), "idasset.p3.async.owner_only_settled",
                  "OwnerThreadOnly 请求结算");
            Check(ticket_owner.poll() == AssetRequestStatus::Failed
                      && ticket_owner.error() == AssetError::UnsupportedOperation,
                  "idasset.p3.async.owner_only_rejected_unsupported",
                  "默认 OwnerThreadOnly codec：异步工作线程拒绝并以 UnsupportedOperation 结算");
            Check(owner_state.parse_count.load() == 0,
                  "idasset.p3.async.owner_only_parse_not_called",
                  "OwnerThreadOnly 回调未在工作线程执行");
            ticket_owner.reset();
        }

        // 线程安全 adopt codec：工作线程解析并接管 16 字节对齐外部存储，owner 线程卸载时 destroy
        adopt_state.parse_count.store(0);
        adopt_state.destroy_count.store(0);
        adopt_state.parse_off_owner.store(false);
        adopt_state.destroy_on_owner.store(false);
        adopt_state.destroy_off_owner.store(false);
        RequestOptions adopt_options{};
        adopt_options.select.format_key = "wpn.adopt.v1";
        auto adopt_request = assets.request<Blob>("weapons/adopt.wpa", adopt_options);
        Check(static_cast<bool>(adopt_request), "idasset.p3.async.adopt_submit_ok",
              "线程安全 adopt codec 请求提交成功");
        if (adopt_request)
        {
            AssetRequest<Blob> ticket_adopt = std::move(adopt_request).value();
            const bool ready = pump_until(assets, [&ticket_adopt]()
            {
                return ticket_adopt.poll() == AssetRequestStatus::Ready;
            });
            Check(ready && adopt_state.parse_count.load() == 1 && adopt_state.parse_off_owner.load(),
                  "idasset.p3.async.adopt_worker_parse_ok",
                  "adopt parse 在工作线程执行并从外部存储接管载荷");
            auto lease_result = ticket_adopt.take();
            if (lease_result)
            {
                AssetLease<Blob> lease = std::move(lease_result).value();
                const std::span<const std::byte> view = lease.view().bytes;
                Check(reinterpret_cast<std::uintptr_t>(view.data()) % 16u == 0u && view.size() == 16
                          && view[0] == std::byte{ 'A' } && view[1] == std::byte{ '|' },
                      "idasset.p3.async.adopt_aligned_payload",
                      "adopt_payload 外部存储按 16 字节对齐并由租约暴露（A|adopt）");
                const ID::Asset::AssetHandle handle = lease.handle();
                Check(adopt_state.destroy_count.load() == 0, "idasset.p3.async.adopt_live_not_destroyed",
                      "异步结果被租约持有期间 destroy 尚未调用");
                lease.reset();
                Check(static_cast<bool>(assets.unload(handle)), "idasset.p3.async.adopt_unload_ok",
                      "卸载异步 adopt 槽位成功");
                Check(adopt_state.destroy_count.load() == 1 && adopt_state.destroy_on_owner.load()
                          && !adopt_state.destroy_off_owner.load(),
                      "idasset.p3.async.adopt_destroy_on_owner_once",
                      "成功异步结果的外部 destroy 在 owner 线程卸载修订时恰好调用一次");
            }
            else
            {
                Check(false, "idasset.p3.async.adopt_take_ok", "adopt 票据 take() 失败");
            }
        }

        // 空票与非法操作
        AssetRequest<Blob> empty;
        Check(!empty.is_valid() && empty.poll() == AssetRequestStatus::Invalid
                  && empty.error() == AssetError::InvalidHandle && !empty.handle().is_valid(),
              "idasset.p3.async.empty_ticket_state", "空票：is_valid=false、poll=Invalid、error=InvalidHandle");
        CheckErrorOf(empty.take(), AssetError::InvalidHandle,
                     "idasset.p3.async.empty_ticket_take", "空票 take() → InvalidHandle");
        empty.cancel();
        empty.reset();
        CheckErrorOf(assets.configure_async(async_config), AssetError::Busy,
                     "idasset.p3.async.configure_after_start_busy", "已冻结后 configure_async → Busy");

        end_session_checked("idasset.p3.async.session_end");
    }

    // ---- 用例：不同具名组同键合并（可控 gated codec，A→B 与 B→A 独立输入/会话） ----

    void run_gated_cross_group_order(bool a_first) noexcept
    {
        const char* const tag = a_first ? "ab" : "ba";
        const std::string case_prefix = std::string("idasset.p3.cross_group.") + tag + ".";
        const std::string root = TempPath(std::string("idasset/p3/order_") + tag);
        const char* const file_name = a_first ? "order_ab.wpg" : "order_ba.wpg";
        const std::string input_text = a_first ? "ab" : "ba";
        const std::string payload_text = "G|" + input_text;
        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok = write_text_file(root + "/" + file_name, input_text);
        Check(dirs_ok && fixtures_ok, case_prefix + "fixtures_written",
              "前置：写入独立输入夹具（受控顺序用例的输入与其它用例分开）");
        if (!begin_or_skip((case_prefix + "session").c_str()))
        {
            return;
        }
        GatedState gated{};
        AssetManager& assets = AssetManager::instance();
        ID::Asset::AsyncConfig async_config{};
        async_config.worker_threads = 2;
        async_config.max_inflight_jobs = 8;
        async_config.max_staging_bytes = 1u << 20;
        Check(static_cast<bool>(assets.configure_async(async_config)), case_prefix + "configure_async_ok",
              "配置 2 个工作线程成功");
        Check(register_gated_codec(assets, gated), case_prefix + "register_codec_ok",
              "注册可控 gated threadSafe codec（wpn.gated.v1）成功");
        Check(static_cast<bool>(assets.mount(root)), case_prefix + "mount_ok", "挂载独立夹具根成功");
        auto group_a_result = assets.create_group(AssetGroupDesc{ .name = a_first ? "order_ab_a" : "order_ba_a" });
        auto group_b_result = assets.create_group(AssetGroupDesc{ .name = a_first ? "order_ab_b" : "order_ba_b" });
        Check(static_cast<bool>(group_a_result) && static_cast<bool>(group_b_result), case_prefix + "create_groups_ok",
              "创建两个具名组成功（A/B）");
        if (group_a_result && group_b_result)
        {
            const AssetGroupId group_a = group_a_result.value();
            const AssetGroupId group_b = group_b_result.value();
            const AssetGroupId first_group = a_first ? group_a : group_b;
            const AssetGroupId second_group = a_first ? group_b : group_a;
            auto first_request = assets.request<Blob>(file_name, gated_options(first_group));
            auto second_request = assets.request<Blob>(file_name, gated_options(second_group));
            const bool submitted = static_cast<bool>(first_request) && static_cast<bool>(second_request);
            Check(submitted, case_prefix + "submit_two_ok",
                  a_first ? "按 A→B 顺序提交两个具名组同键请求成功"
                          : "按 B→A 顺序提交两个具名组同键请求成功");
            if (submitted)
            {
                AssetRequest<Blob> first_ticket = std::move(first_request).value();
                AssetRequest<Blob> second_ticket = std::move(second_request).value();
                const bool parse_entered = gated.wait_entered(1, 5000);
                Check(parse_entered, case_prefix + "gated_parse_entered",
                      "可控 parse 在 gate 上等待（提交两票前不放行，不依赖 sleep 或 worker 偶然先后）");
                Check(first_ticket.poll() == AssetRequestStatus::Pending
                          && second_ticket.poll() == AssetRequestStatus::Pending,
                      case_prefix + "pending_when_both_submitted",
                      "提交两票时尚未发布：两票均保持 Pending（未 pump 且 gate 未放行）");
                gated.open_gate();
                const bool both_ready = pump_until(assets, [&first_ticket, &second_ticket]()
                {
                    return first_ticket.poll() == AssetRequestStatus::Ready
                        && second_ticket.poll() == AssetRequestStatus::Ready;
                });
                Check(both_ready, case_prefix + "both_ready", "放行并 pump 后两票均 Ready");
                Check(gated.parse_count.load() == 1, case_prefix + "coalesced_single_parse",
                      "不同具名组同逻辑键同输入修订只解析一次（精确一次）");
                const ID::Asset::AssetHandle first_handle = first_ticket.handle();
                const ID::Asset::AssetHandle second_handle = second_ticket.handle();
                Check(first_handle.is_valid() && second_handle.is_valid() && first_handle == second_handle,
                      case_prefix + "shared_published_handle", "两个具名组请求共享同一发布句柄");
                auto first_lease_result = first_ticket.take();
                auto second_lease_result = second_ticket.take();
                Check(static_cast<bool>(first_lease_result) && static_cast<bool>(second_lease_result),
                      case_prefix + "take_both_ok", "两张票据各自 take() 成功");
                if (first_lease_result && second_lease_result)
                {
                    AssetLease<Blob> first_lease = std::move(first_lease_result).value();
                    AssetLease<Blob> second_lease = std::move(second_lease_result).value();
                    const std::span<const std::byte> first_view = first_lease.view().bytes;
                    const std::span<const std::byte> second_view = second_lease.view().bytes;
                    Check(first_view.size() == payload_text.size()
                              && std::memcmp(first_view.data(), payload_text.data(), payload_text.size()) == 0
                              && second_view.size() == payload_text.size()
                              && std::memcmp(second_view.data(), payload_text.data(), payload_text.size()) == 0,
                          case_prefix + "payload_ok", "两个组租约读到同一 canonical 载荷（G|...）");
                    first_lease.reset();
                    second_lease.reset();
                }
                if (first_handle.is_valid() && assets.contains(first_handle))
                {
                    (void)assets.release_group(group_a);
                    (void)assets.release_group(group_b);
                    if (assets.contains(first_handle))
                    {
                        (void)assets.unload(first_handle);
                    }
                }
            }
            else
            {
                gated.open_gate();
                if (first_request)
                {
                    first_request.value().reset();
                }
                if (second_request)
                {
                    second_request.value().reset();
                }
            }
        }
        gated.open_gate();
        end_session_checked((case_prefix + "session_end").c_str());
    }

    void CaseAsyncCrossGroupOrdering() noexcept
    {
        run_gated_cross_group_order(true);
        run_gated_cross_group_order(false);
    }

    // ---- 用例：两个具名组实际持有、按组释放与单归属迁移 ----

    void CaseAsyncCrossGroupHoldAndAttribution() noexcept
    {
        const std::string case_prefix = "idasset.p3.cross_group.hold.";
        const std::string root = TempPath("idasset/p3/hold");
        const std::string input_text = "hold";
        const std::string payload_text = "G|hold";
        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok = write_text_file(root + "/hold.wpg", input_text);
        Check(dirs_ok && fixtures_ok, case_prefix + "fixtures_written", "前置：写入持有/释放用例夹具");
        if (!begin_or_skip((case_prefix + "session").c_str()))
        {
            return;
        }
        GatedState gated{};
        AssetManager& assets = AssetManager::instance();
        ID::Asset::AsyncConfig async_config{};
        async_config.worker_threads = 2;
        async_config.max_inflight_jobs = 8;
        async_config.max_staging_bytes = 1u << 20;
        Check(static_cast<bool>(assets.configure_async(async_config)), case_prefix + "configure_async_ok",
              "配置 2 个工作线程成功");
        Check(register_gated_codec(assets, gated), case_prefix + "register_codec_ok",
              "注册可控 gated threadSafe codec（wpn.gated.v1）成功");
        Check(static_cast<bool>(assets.mount(root)), case_prefix + "mount_ok", "挂载夹具根成功");
        auto group_a_result = assets.create_group(AssetGroupDesc{ .name = "hold_a" });
        auto group_b_result = assets.create_group(AssetGroupDesc{ .name = "hold_b" });
        Check(static_cast<bool>(group_a_result) && static_cast<bool>(group_b_result), case_prefix + "create_groups_ok",
              "创建两个具名组 hold_a / hold_b 成功");
        if (group_a_result && group_b_result)
        {
            const AssetGroupId group_a = group_a_result.value();
            const AssetGroupId group_b = group_b_result.value();
            auto request_a = assets.request<Blob>("hold.wpg", gated_options(group_a));
            auto request_b = assets.request<Blob>("hold.wpg", gated_options(group_b));
            const bool submitted = static_cast<bool>(request_a) && static_cast<bool>(request_b);
            Check(submitted, case_prefix + "submit_two_ok", "两个具名组同键请求提交成功");
            if (submitted)
            {
                AssetRequest<Blob> ticket_a = std::move(request_a).value();
                AssetRequest<Blob> ticket_b = std::move(request_b).value();
                const bool parse_entered = gated.wait_entered(1, 5000);
                Check(parse_entered, case_prefix + "gated_parse_entered", "可控 parse 在 gate 上等待");
                gated.open_gate();
                const bool both_ready = pump_until(assets, [&ticket_a, &ticket_b]()
                {
                    return ticket_a.poll() == AssetRequestStatus::Ready
                        && ticket_b.poll() == AssetRequestStatus::Ready;
                });
                Check(both_ready, case_prefix + "both_ready", "两个具名组请求均 Ready");
                Check(gated.parse_count.load() == 1, case_prefix + "coalesced_single_parse",
                      "两个具名组同键请求只解析一次（精确一次）");
                auto lease_a_result = ticket_a.take();
                auto lease_b_result = ticket_b.take();
                Check(static_cast<bool>(lease_a_result) && static_cast<bool>(lease_b_result),
                      case_prefix + "take_both_ok", "两个组票据各自 take() 成功");
                if (lease_a_result && lease_b_result)
                {
                    AssetLease<Blob> lease_a = std::move(lease_a_result).value();
                    AssetLease<Blob> lease_b = std::move(lease_b_result).value();
                    const ID::Asset::AssetHandle handle = lease_a.handle();
                    Check(handle.is_valid() && handle == lease_b.handle(), case_prefix + "shared_handle",
                          "两个具名组共享同一发布句柄");

                    // 成员组逻辑记账：同一修订对每个成员组各计一次；多成员修订的 assign_group 拒绝隐式迁移
                    auto stats_a_1 = assets.group_stats(group_a);
                    auto stats_b_1 = assets.group_stats(group_b);
                    Check(stats_a_1 && stats_a_1.value().resident_bytes >= payload_text.size()
                              && stats_b_1 && stats_b_1.value().resident_bytes >= payload_text.size(),
                          case_prefix + "two_groups_each_accounted",
                          "两个具名组各为共享修订记入驻留字节（成员组逻辑计费）");
                    CheckErrorOf(assets.assign_group(handle, group_a), AssetError::Busy,
                                 case_prefix + "multi_member_assign_group_busy",
                                 "修订同时归属多个具名组时 assign_group → Busy（不隐式迁移其它组成员关系）");
                    auto stats_a_2 = assets.group_stats(group_a);
                    auto stats_b_2 = assets.group_stats(group_b);
                    Check(stats_a_2 && stats_b_2
                              && stats_a_1 && stats_b_1
                              && stats_a_2.value().resident_bytes == stats_a_1.value().resident_bytes
                              && stats_a_2.value().pending_requests == stats_a_1.value().pending_requests
                              && stats_b_2.value().resident_bytes == stats_b_1.value().resident_bytes
                              && stats_b_2.value().pending_requests == stats_b_1.value().pending_requests,
                          case_prefix + "multi_member_assign_keeps_accounting",
                          "多成员修订的 assign_group 失败不改变成员关系与组记账");
                    Check(lease_a.handle() == handle && lease_b.handle() == handle
                              && lease_a.view().bytes.size() == payload_text.size()
                              && std::memcmp(lease_a.view().bytes.data(), payload_text.data(),
                                  payload_text.size()) == 0
                              && lease_b.view().bytes.size() == payload_text.size()
                              && std::memcmp(lease_b.view().bytes.data(), payload_text.data(),
                                  payload_text.size()) == 0,
                          case_prefix + "leases_intact_after_assign_busy",
                          "多成员 assign_group Busy 不换句柄、不影响两组已有租约内容");

                    AssetGroupStats before_a{};
                    AssetGroupStats before_b{};
                    if (stats_a_2)
                    {
                        before_a = stats_a_2.value();
                    }
                    if (stats_b_2)
                    {
                        before_b = stats_b_2.value();
                    }
                    CheckErrorOf(assets.release_group(group_a), AssetError::Busy,
                                 case_prefix + "release_a_busy_with_lease",
                                 "仍有外部租约时 release_group(A) → Busy");
                    auto busy_a_stats = assets.group_stats(group_a);
                    auto busy_b_stats = assets.group_stats(group_b);
                    Check(busy_a_stats && busy_b_stats
                              && busy_a_stats.value().resident_bytes == before_a.resident_bytes
                              && busy_a_stats.value().pending_requests == before_a.pending_requests
                              && busy_b_stats.value().resident_bytes == before_b.resident_bytes
                              && busy_b_stats.value().pending_requests == before_b.pending_requests,
                          case_prefix + "release_a_busy_no_partial_change",
                          "Busy 的 release_group(A) 不产生部分改变：A/B 组记账保持不变");
                    CheckErrorOf(assets.release_group(group_b), AssetError::Busy,
                                 case_prefix + "release_b_busy_with_lease",
                                 "仍有外部租约时 release_group(B) 同样 Busy（不部分释放）");
                    {
                        auto acquired_after_busy = assets.acquire<Blob>(handle);
                        bool acquired_ok = false;
                        if (acquired_after_busy)
                        {
                            const std::span<const std::byte> acquired_view =
                                acquired_after_busy.value().view().bytes;
                            acquired_ok = acquired_view.size() == payload_text.size()
                                && std::memcmp(acquired_view.data(), payload_text.data(),
                                    payload_text.size()) == 0;
                            acquired_after_busy.value().reset();
                        }
                        Check(acquired_ok && assets.contains(handle),
                              case_prefix + "handle_valid_after_busy",
                              "Busy 后共享句柄仍 contains 且 acquire 读到同一修订");
                    }

                    // 两个外部租约均释放后释放 A：B 即使没借出 lease 仍持有，不抢卸物理数据
                    lease_a.reset();
                    lease_b.reset();
                    Check(static_cast<bool>(assets.release_group(group_a)),
                          case_prefix + "release_a_after_leases_ok",
                          "两个外部租约均释放后 release_group(A) 成功（移除 A 的持有）");
                    Check(assets.contains(handle), case_prefix + "b_still_holds_contains_after_release_a",
                          "释放 A 后 B 仍持有（即使未借出 lease）：contains 仍为 true");
                    {
                        auto acquired_b = assets.acquire<Blob>(handle);
                        bool b_ok = false;
                        if (acquired_b)
                        {
                            const std::span<const std::byte> acquired_view =
                                acquired_b.value().view().bytes;
                            b_ok = acquired_view.size() == payload_text.size()
                                && std::memcmp(acquired_view.data(), payload_text.data(),
                                    payload_text.size()) == 0;
                            acquired_b.value().reset();
                        }
                        Check(b_ok, case_prefix + "b_acquire_valid_after_release_a",
                              "释放 A 后 B 持有的物理数据仍可 acquire 并读到完整载荷（不随组释放抢卸）");
                    }
                    auto stats_b_after_a = assets.group_stats(group_b);
                    Check(stats_b_after_a && stats_b_after_a.value().resident_bytes >= payload_text.size(),
                          case_prefix + "b_stats_kept_after_release_a",
                          "释放 A 后 B 的驻留记账保持不变");
                    Check(static_cast<bool>(assets.release_group(group_b)),
                          case_prefix + "release_last_b_ok",
                          "释放最后一个持有组 B 成功并卸载物理数据");
                    Check(!assets.contains(handle), case_prefix + "handle_invalid_after_last_release_contains",
                          "释放最后 B 后句柄不再命中 contains");
                    CheckErrorOf(assets.acquire<Blob>(handle), AssetError::InvalidHandle,
                                 case_prefix + "handle_invalid_after_last_release_acquire",
                                 "释放最后 B 后旧句柄 acquire → InvalidHandle");
                    auto stats_b_final = assets.group_stats(group_b);
                    Check(stats_b_final && stats_b_final.value().resident_bytes == 0
                              && stats_b_final.value().pending_requests == 0,
                          case_prefix + "b_stats_zero_after_release",
                          "释放最后 B 后组驻留与在途计数归零");
                    if (handle.is_valid() && assets.contains(handle))
                    {
                        (void)assets.release_group(group_a);
                        (void)assets.release_group(group_b);
                        if (assets.contains(handle))
                        {
                            (void)assets.unload(handle);
                        }
                    }
                }
                else
                {
                    if (lease_a_result)
                    {
                        lease_a_result.value().reset();
                    }
                    if (lease_b_result)
                    {
                        lease_b_result.value().reset();
                    }
                }
            }
            else
            {
                gated.open_gate();
                if (request_a)
                {
                    request_a.value().reset();
                }
                if (request_b)
                {
                    request_b.value().reset();
                }
            }
        }
        gated.open_gate();
        end_session_checked((case_prefix + "session_end").c_str());
    }

    // ---- 用例：单票取消跨组不影响另一票 ----

    void CaseAsyncCrossGroupCancel() noexcept
    {
        const std::string case_prefix = "idasset.p3.cross_group.cancel.";
        const std::string root = TempPath("idasset/p3/cancel_cross");
        const std::string input_text = "cc";
        const std::string payload_text = "G|cc";
        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok = write_text_file(root + "/cancel_cross.wpg", input_text);
        Check(dirs_ok && fixtures_ok, case_prefix + "fixtures_written", "前置：写入跨组取消用例夹具");
        if (!begin_or_skip((case_prefix + "session").c_str()))
        {
            return;
        }
        GatedState gated{};
        AssetManager& assets = AssetManager::instance();
        ID::Asset::AsyncConfig async_config{};
        async_config.worker_threads = 2;
        async_config.max_inflight_jobs = 8;
        async_config.max_staging_bytes = 1u << 20;
        Check(static_cast<bool>(assets.configure_async(async_config)), case_prefix + "configure_async_ok",
              "配置 2 个工作线程成功");
        Check(register_gated_codec(assets, gated), case_prefix + "register_codec_ok",
              "注册可控 gated threadSafe codec（wpn.gated.v1）成功");
        Check(static_cast<bool>(assets.mount(root)), case_prefix + "mount_ok", "挂载夹具根成功");
        auto group_a_result = assets.create_group(AssetGroupDesc{ .name = "cancel_x_a" });
        auto group_b_result = assets.create_group(AssetGroupDesc{ .name = "cancel_x_b" });
        Check(static_cast<bool>(group_a_result) && static_cast<bool>(group_b_result), case_prefix + "create_groups_ok",
              "创建两个具名组 cancel_x_a / cancel_x_b 成功");
        if (group_a_result && group_b_result)
        {
            const AssetGroupId group_a = group_a_result.value();
            const AssetGroupId group_b = group_b_result.value();
            auto request_a = assets.request<Blob>("cancel_cross.wpg", gated_options(group_a));
            auto request_b = assets.request<Blob>("cancel_cross.wpg", gated_options(group_b));
            const bool submitted = static_cast<bool>(request_a) && static_cast<bool>(request_b);
            Check(submitted, case_prefix + "submit_two_ok", "跨具名组同键两票提交成功");
            if (submitted)
            {
                AssetRequest<Blob> ticket_a = std::move(request_a).value();
                AssetRequest<Blob> ticket_b = std::move(request_b).value();
                const bool parse_entered = gated.wait_entered(1, 5000);
                Check(parse_entered, case_prefix + "gated_parse_entered", "可控 parse 在 gate 上等待");
                Check(ticket_a.poll() == AssetRequestStatus::Pending
                          && ticket_b.poll() == AssetRequestStatus::Pending,
                      case_prefix + "pending_before_cancel", "取消前两票均 Pending（尚未发布）");
                ticket_a.cancel();
                Check(ticket_a.poll() == AssetRequestStatus::Cancelled
                          && ticket_a.error() == AssetError::Cancelled,
                      case_prefix + "cancelled_ticket_state", "取消 A 票后状态 Cancelled、错误码 Cancelled");
                Check(ticket_b.poll() == AssetRequestStatus::Pending,
                      case_prefix + "other_group_ticket_unaffected",
                      "取消组 A 的票不影响组 B 的另一张票（仍为 Pending）");
                gated.open_gate();
                const bool b_ready = pump_until(assets, [&ticket_b]()
                {
                    return ticket_b.poll() == AssetRequestStatus::Ready;
                });
                Check(b_ready, case_prefix + "other_group_ticket_ready",
                      "放行并 pump 后组 B 的票据 Ready");
                Check(gated.parse_count.load() == 1, case_prefix + "coalesced_single_parse",
                      "单票取消后共享作业仍只解析一次（不重复解析）");
                Check(ticket_b.handle().is_valid(), case_prefix + "other_group_ticket_handle_valid",
                      "组 B 票据取得有效发布句柄");
                const ID::Asset::AssetHandle handle = ticket_b.handle();
                auto lease_result = ticket_b.take();
                Check(static_cast<bool>(lease_result), case_prefix + "other_group_ticket_take_ok",
                      "组 B 票据 take() 成功");
                if (lease_result)
                {
                    AssetLease<Blob> lease = std::move(lease_result).value();
                    const std::span<const std::byte> view = lease.view().bytes;
                    Check(view.size() == payload_text.size()
                              && std::memcmp(view.data(), payload_text.data(), payload_text.size()) == 0,
                          case_prefix + "other_group_ticket_payload_ok",
                          "组 B 票据取回完整 canonical 载荷（G|cc）");
                    lease.reset();
                }
                CheckErrorOf(ticket_a.take(), AssetError::Cancelled,
                             case_prefix + "cancelled_ticket_take", "已取消票 take() → Cancelled");
                if (handle.is_valid() && assets.contains(handle))
                {
                    (void)assets.release_group(group_a);
                    (void)assets.release_group(group_b);
                    if (assets.contains(handle))
                    {
                        (void)assets.unload(handle);
                    }
                }
            }
            else
            {
                gated.open_gate();
                if (request_a)
                {
                    request_a.value().reset();
                }
                if (request_b)
                {
                    request_b.value().reset();
                }
            }
        }
        gated.open_gate();
        end_session_checked((case_prefix + "session_end").c_str());
    }

    // ---- 用例：组预算不足不窃取他组资源、单归属迁移与预算记账 ----

    void CaseGroupBudgetIsolation() noexcept
    {
        const std::string case_prefix = "idasset.p3.group.budget.";
        if (!begin_or_skip((case_prefix + "session").c_str()))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        auto other_group_result =
            assets.create_group(AssetGroupDesc{ .name = "budget_other", .max_resident_bytes = 8 });
        auto small_group_result =
            assets.create_group(AssetGroupDesc{ .name = "budget_small", .max_resident_bytes = 4 });
        auto target_group_result =
            assets.create_group(AssetGroupDesc{ .name = "budget_target", .max_resident_bytes = 8 });
        Check(static_cast<bool>(other_group_result) && static_cast<bool>(small_group_result)
                  && static_cast<bool>(target_group_result),
              case_prefix + "create_groups_ok", "创建 8 / 4 / 8 字节预算的三个具名组成功");
        const std::string content_a = "aaaaaaaa";
        const std::string content_b = "bbbbbbbb";
        auto blob_a = assets.load_memory<Blob>(as_bytes(content_a.data(), content_a.size()));
        auto blob_b = assets.load_memory<Blob>(as_bytes(content_b.data(), content_b.size()));
        Check(static_cast<bool>(blob_a) && static_cast<bool>(blob_b), case_prefix + "blobs_loaded",
              "前置：加载两个 8 字节 Blob");
        if (other_group_result && small_group_result && target_group_result && blob_a && blob_b)
        {
            const AssetGroupId other_group = other_group_result.value();
            const AssetGroupId small_group = small_group_result.value();
            const AssetGroupId target_group = target_group_result.value();
            AssetLease<Blob> lease_a = std::move(blob_a).value();
            AssetLease<Blob> lease_b = std::move(blob_b).value();
            const ID::Asset::AssetHandle handle_a = lease_a.handle();
            const ID::Asset::AssetHandle handle_b = lease_b.handle();
            lease_a.reset();
            lease_b.reset();        // 槽位仍驻留但无外部租约

            Check(static_cast<bool>(assets.assign_group(handle_b, other_group)),
                  case_prefix + "assign_b_to_other_ok", "把 B 归属到 8 字节预算组成功");
            auto other_stats_1 = assets.group_stats(other_group);
            Check(other_stats_1 && other_stats_1.value().resident_bytes == 8,
                  case_prefix + "other_stats_accounted", "他组驻留记为 8 字节");

            CheckErrorOf(assets.assign_group(handle_a, small_group), AssetError::OutOfBudget,
                         case_prefix + "small_group_over_budget_rejected",
                         "8 字节资源归入驻留上限 4 的组 → OutOfBudget");
            auto small_stats_1 = assets.group_stats(small_group);
            auto other_stats_2 = assets.group_stats(other_group);
            Check(small_stats_1 && small_stats_1.value().resident_bytes == 0
                      && other_stats_2 && other_stats_2.value().resident_bytes == 8,
                  case_prefix + "failed_assign_keeps_group_stats",
                  "预算不足失败不改变本组与他组驻留记账");
            {
                auto acquired_b = assets.acquire<Blob>(handle_b);
                bool b_ok = false;
                if (acquired_b)
                {
                    const std::span<const std::byte> view = acquired_b.value().view().bytes;
                    b_ok = view.size() == content_b.size()
                        && std::memcmp(view.data(), content_b.data(), content_b.size()) == 0;
                    acquired_b.value().reset();
                }
                Check(b_ok && assets.contains(handle_b), case_prefix + "other_group_resource_intact",
                      "预算不足不窃取他组资源：他组 Blob 仍 contains 且 acquire 内容完整");
                auto acquired_a = assets.acquire<Blob>(handle_a);
                bool a_ok = false;
                if (acquired_a)
                {
                    const std::span<const std::byte> view = acquired_a.value().view().bytes;
                    a_ok = view.size() == content_a.size()
                        && std::memcmp(view.data(), content_a.data(), content_a.size()) == 0;
                    acquired_a.value().reset();
                }
                Check(a_ok && assets.contains(handle_a), case_prefix + "rejected_resource_stays_in_default",
                      "被拒绝的归属请求不改动资源本身（仍在默认组且内容完整）");
            }

            // 真实单归属迁移与借用独立：持有外部租约时迁移仍成功、句柄与租约内容不变
            auto lease_hold_result = assets.acquire<Blob>(handle_b);
            Check(static_cast<bool>(lease_hold_result), case_prefix + "migration_lease_acquire_ok",
                  "前置：取得 B 的外部租约用于验证迁移与借用独立");
            Check(static_cast<bool>(assets.assign_group(handle_b, target_group)),
                  case_prefix + "attribution_migrate_ok",
                  "有外部租约时把单一归属的 B 从 other 组迁移到 target 组成功");
            auto other_stats_3 = assets.group_stats(other_group);
            auto target_stats_1 = assets.group_stats(target_group);
            Check(other_stats_3 && other_stats_3.value().resident_bytes == 0
                      && target_stats_1 && target_stats_1.value().resident_bytes == 8,
                  case_prefix + "attribution_moved_accounting",
                  "单归属迁移后原组归零、目标组记入 8 字节");
            Check(lease_hold_result && lease_hold_result.value().handle() == handle_b
                      && lease_hold_result.value().view().bytes.size() == content_b.size()
                      && std::memcmp(lease_hold_result.value().view().bytes.data(), content_b.data(),
                          content_b.size()) == 0,
                  case_prefix + "migration_keeps_handle_and_lease",
                  "单归属迁移不换句柄、不影响迁移前已取得的租约内容");
            CheckErrorOf(assets.assign_group(handle_b, small_group), AssetError::OutOfBudget,
                         case_prefix + "attribution_over_budget_rejected",
                         "把 B 迁移到预算 4 的组 → OutOfBudget");
            auto target_stats_2 = assets.group_stats(target_group);
            auto small_stats_2 = assets.group_stats(small_group);
            Check(target_stats_2 && target_stats_2.value().resident_bytes == 8
                      && small_stats_2 && small_stats_2.value().resident_bytes == 0,
                  case_prefix + "attribution_failure_keeps_owner",
                  "预算不足的迁移失败不改变归属组与他组记账");
            {
                auto acquired = assets.acquire<Blob>(handle_b);
                bool ok = false;
                if (acquired)
                {
                    const std::span<const std::byte> view = acquired.value().view().bytes;
                    ok = view.size() == content_b.size()
                        && std::memcmp(view.data(), content_b.data(), content_b.size()) == 0;
                    acquired.value().reset();
                }
                Check(ok && assets.contains(handle_b), case_prefix + "resource_valid_after_rejected_migration",
                      "迁移失败后目标资源仍 contains 且 acquire 内容完整（未被迁移或抢卸）");
            }
            if (lease_hold_result)
            {
                lease_hold_result.value().reset();
            }

            Check(static_cast<bool>(assets.release_group(target_group)), case_prefix + "release_target_ok",
                  "释放 target 组成功并卸载其成员");
            Check(!assets.contains(handle_b), case_prefix + "b_removed_after_target_release",
                  "target 组释放后 B 句柄失效");
            Check(static_cast<bool>(assets.unload(handle_a)), case_prefix + "unload_default_a_ok",
                  "卸载默认组 A 成功");
            Check(static_cast<bool>(assets.release_group(other_group))
                      && static_cast<bool>(assets.release_group(small_group)),
                  case_prefix + "release_empty_groups_ok", "释放空组 other / small 成功");
            auto final_other = assets.group_stats(other_group);
            Check(final_other && final_other.value().resident_bytes == 0
                      && final_other.value().pending_requests == 0,
                  case_prefix + "other_stats_zero_after_cleanup", "清理后他组驻留与在途计数归零");
        }
        end_session_checked((case_prefix + "session_end").c_str());
    }

    // ---- 用例：同键跨组在途合并按组配额分流（一组额度不足、另一组足额） ----

    void run_gated_budget_split(bool group1_first, bool with_existing_balance) noexcept
    {
        const std::string tag = std::string(group1_first ? "first_g1" : "first_g2")
            + (with_existing_balance ? "_existing_balance" : "_limit_below_output");
        const std::string case_prefix = "idasset.p3.group.budget.split." + tag + ".";
        const std::string root = TempPath("idasset/p3/budget_split_" + tag);
        const std::string input_text = "sp";
        const std::string payload_text = "G|" + input_text;
        const std::size_t payload_size = payload_text.size();
        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok = write_text_file(root + "/split.wpg", input_text);
        Check(dirs_ok && fixtures_ok, case_prefix + "fixtures_written",
              "前置：写入独立夹具 split.wpg（gated codec 输出 G|sp 共 4 字节）");
        if (!begin_or_skip((case_prefix + "session").c_str()))
        {
            return;
        }
        GatedState gated{};
        AssetManager& assets = AssetManager::instance();
        ID::Asset::AsyncConfig async_config{};
        async_config.worker_threads = 1;
        async_config.max_inflight_jobs = 8;
        async_config.max_staging_bytes = 1u << 20;
        Check(static_cast<bool>(assets.configure_async(async_config)), case_prefix + "configure_async_ok",
              "配置 1 个工作线程成功（两个具名组的同键请求合并为同一在途作业）");
        Check(register_gated_codec(assets, gated), case_prefix + "register_codec_ok",
              "注册可控 gated threadSafe codec（wpn.gated.v1）成功");
        Check(static_cast<bool>(assets.mount(root)), case_prefix + "mount_ok", "挂载独立夹具根成功");

        // 组一限额：直接低于输出 4 字节；或限额 5 字节但先有 2 字节驻留，剩余 3 字节不足以容纳输出
        const std::size_t group1_limit = with_existing_balance ? (payload_size + 1u) : (payload_size - 1u);
        const std::size_t prefilled_bytes = with_existing_balance ? 2u : 0u;
        const std::size_t group2_limit = payload_size + 4u;
        const std::string group1_name = tag + "_g1";
        const std::string group2_name = tag + "_g2";
        auto group1_result =
            assets.create_group(AssetGroupDesc{ .name = group1_name, .max_resident_bytes = group1_limit });
        auto group2_result =
            assets.create_group(AssetGroupDesc{ .name = group2_name, .max_resident_bytes = group2_limit });
        Check(static_cast<bool>(group1_result) && static_cast<bool>(group2_result), case_prefix + "create_groups_ok",
              with_existing_balance
                  ? "创建组一（限额 5，后被 2 字节既有驻留占去剩余额度）与组二（限额 8）成功"
                  : "创建组一（限额 3 < 输出 4）与组二（限额 8）成功");
        if (!group1_result || !group2_result)
        {
            end_session_checked((case_prefix + "session_end").c_str());
            return;
        }
        const AssetGroupId group1 = group1_result.value();
        const AssetGroupId group2 = group2_result.value();

        ID::Asset::AssetHandle prefill_handle{};
        if (with_existing_balance)
        {
            const std::string existing = "xy";
            auto prefill = assets.load_memory<Blob>(as_bytes(existing.data(), existing.size()));
            bool prefill_ok = static_cast<bool>(prefill);
            if (prefill)
            {
                AssetLease<Blob> prefill_lease = std::move(prefill).value();
                prefill_handle = prefill_lease.handle();
                prefill_lease.reset();          // 槽位驻留但无外部租约，便于之后按组释放
                prefill_ok = prefill_ok && static_cast<bool>(assets.assign_group(prefill_handle, group1));
            }
            auto prefill_stats = assets.group_stats(group1);
            Check(prefill_ok && prefill_stats && prefill_stats.value().resident_bytes == prefilled_bytes,
                  case_prefix + "existing_balance_prepared",
                  "组一已存在 2 字节驻留（无外部租约），剩余额度 3 字节小于输出 4 字节");
        }

        AssetRequest<Blob> ticket_group1;
        AssetRequest<Blob> ticket_group2;
        bool submitted = false;
        if (group1_first)
        {
            auto first_request = assets.request<Blob>("split.wpg", gated_options(group1));
            auto second_request = assets.request<Blob>("split.wpg", gated_options(group2));
            submitted = static_cast<bool>(first_request) && static_cast<bool>(second_request);
            if (first_request)
            {
                ticket_group1 = std::move(first_request).value();
            }
            if (second_request)
            {
                ticket_group2 = std::move(second_request).value();
            }
        }
        else
        {
            auto first_request = assets.request<Blob>("split.wpg", gated_options(group2));
            auto second_request = assets.request<Blob>("split.wpg", gated_options(group1));
            submitted = static_cast<bool>(first_request) && static_cast<bool>(second_request);
            if (first_request)
            {
                ticket_group2 = std::move(first_request).value();
            }
            if (second_request)
            {
                ticket_group1 = std::move(second_request).value();
            }
        }
        Check(submitted, case_prefix + "submit_two_ok",
              group1_first ? "按 组一→组二 顺序提交同键两票成功（合并为同一在途作业）"
                           : "按 组二→组一 顺序提交同键两票成功（合并为同一在途作业）");
        if (!submitted)
        {
            gated.open_gate();
            ticket_group1.reset();
            ticket_group2.reset();
            end_session_checked((case_prefix + "session_end").c_str());
            return;
        }

        const bool parse_entered = gated.wait_entered(1, 5000);
        Check(parse_entered, case_prefix + "gated_parse_entered",
              "可控 parse 在 gate 上等待（两票提交完成后尚未发布）");
        Check(ticket_group1.poll() == AssetRequestStatus::Pending
                  && ticket_group2.poll() == AssetRequestStatus::Pending,
              case_prefix + "both_pending_before_publish",
              "未放行且未 pump：组一与组二票据均为 Pending");
        auto pending_g1 = assets.group_stats(group1);
        auto pending_g2 = assets.group_stats(group2);
        Check(pending_g1 && pending_g2 && pending_g1.value().pending_requests == 1
                  && pending_g2.value().pending_requests == 1,
              case_prefix + "pending_counted_once_per_group",
              "同键合并作业对两个请求组各计 1 个在途作业（第二票并入不重复计数）");
        gated.open_gate();
        const bool settled = pump_until(assets, [&ticket_group1, &ticket_group2]()
        {
            return ticket_group1.poll() != AssetRequestStatus::Pending
                && ticket_group2.poll() != AssetRequestStatus::Pending;
        });
        Check(settled, case_prefix + "both_settled", "放行并 pump 后两票均已结算");
        Check(gated.parse_count.load() == 1, case_prefix + "coalesced_single_parse",
              "两个具名组同键在途请求合并为一次解析（精确一次）");
        Check(ticket_group1.poll() == AssetRequestStatus::Failed
                  && ticket_group1.error() == AssetError::OutOfBudget
                  && !ticket_group1.handle().is_valid(),
              case_prefix + "rejected_group_failed_out_of_budget",
              "额度不足组仅本票结算为 Failed、error=OutOfBudget、无句柄");
        CheckErrorOf(ticket_group1.take(), AssetError::OutOfBudget,
                     case_prefix + "rejected_group_take_out_of_budget",
                     "额度不足组票据 take() → OutOfBudget");
        Check(ticket_group2.poll() == AssetRequestStatus::Ready && ticket_group2.handle().is_valid(),
              case_prefix + "admitted_group_ready",
              "足额组票据 Ready 且取得有效发布句柄");

        auto lease_result = ticket_group2.take();
        Check(static_cast<bool>(lease_result), case_prefix + "admitted_group_take_ok",
              "足额组票据 take() 成功");
        ID::Asset::AssetHandle handle{};
        if (lease_result)
        {
            AssetLease<Blob> lease = std::move(lease_result).value();
            handle = lease.handle();
            const std::span<const std::byte> view = lease.view().bytes;
            Check(view.size() == payload_size
                      && std::memcmp(view.data(), payload_text.data(), payload_size) == 0,
                  case_prefix + "admitted_group_payload_ok",
                  "足额组租约读到真实 canonical 内容 G|sp");
            auto stats_g1 = assets.group_stats(group1);
            auto stats_g2 = assets.group_stats(group2);
            Check(stats_g1 && stats_g1.value().resident_bytes == prefilled_bytes
                      && stats_g1.value().pending_requests == 0,
                  case_prefix + "rejected_group_no_membership_no_leak",
                  "被拒绝组不是本修订成员且无预算泄漏：驻留仅保留既有量（不含本修订）、在途归零");
            Check(stats_g2 && stats_g2.value().resident_bytes == payload_size
                      && stats_g2.value().pending_requests == 0,
                  case_prefix + "admitted_group_accounted_once",
                  "足额组为该修订记入 4 字节驻留、在途归零");
            Check(static_cast<bool>(assets.release_group(group1)),
                  case_prefix + "rejected_group_release_ok_while_other_leased",
                  "足额组外部租约仍被持有时 release_group(被拒绝组) 成功：被拒绝组未成为本修订成员");
            if (with_existing_balance && prefill_handle.is_valid())
            {
                Check(!assets.contains(prefill_handle), case_prefix + "existing_balance_slot_released",
                      "既有余额槽位随被拒绝组释放被卸载");
            }
            auto stats_g1_after = assets.group_stats(group1);
            Check(stats_g1_after && stats_g1_after.value().resident_bytes == 0
                      && stats_g1_after.value().pending_requests == 0,
                  case_prefix + "rejected_group_stats_zero_after_release",
                  "被拒绝组释放后驻留与在途均为 0");
            auto acquired = assets.acquire<Blob>(handle);
            bool acquire_ok = false;
            if (acquired)
            {
                const std::span<const std::byte> acquired_view = acquired.value().view().bytes;
                acquire_ok = acquired_view.size() == payload_size
                    && std::memcmp(acquired_view.data(), payload_text.data(), payload_size) == 0;
                acquired.value().reset();
            }
            Check(acquire_ok && assets.contains(handle), case_prefix + "admitted_group_holding_intact",
                  "足额组持有不被破坏：释放被拒绝组后同一句柄仍 contains 且 acquire 读到完整内容");
            lease.reset();
        }
        if (handle.is_valid() && assets.contains(handle))
        {
            Check(static_cast<bool>(assets.release_group(group2)), case_prefix + "admitted_group_release_ok",
                  "租约释放后 release_group(足额组) 成功并卸载最后持有");
            Check(!assets.contains(handle), case_prefix + "handle_invalid_after_last_group_release",
                  "释放最后成员组后句柄不再命中 contains");
            CheckErrorOf(assets.acquire<Blob>(handle), AssetError::InvalidHandle,
                         case_prefix + "handle_invalid_after_last_group_release_acquire",
                         "释放最后成员组后旧句柄 acquire → InvalidHandle");
            auto stats_g2_final = assets.group_stats(group2);
            Check(stats_g2_final && stats_g2_final.value().resident_bytes == 0
                      && stats_g2_final.value().pending_requests == 0,
                  case_prefix + "admitted_group_stats_zero_after_release",
                  "足额组释放后驻留与在途归零");
        }
        else if (handle.is_valid())
        {
            (void)assets.unload(handle);
        }
        gated.open_gate();
        end_session_checked((case_prefix + "session_end").c_str());
    }

    void CaseAsyncGroupQuotaSplit() noexcept
    {
        run_gated_budget_split(true, false);
        run_gated_budget_split(false, false);
        run_gated_budget_split(true, true);
        run_gated_budget_split(false, true);
    }

    // ---- 用例：缓存复用按请求组逻辑配额（不足组不能白嫖；恰好足额组入组共享句柄） ----

    // 实际缓存策略与公开观测口径（静态核对生产实现得出，非本批运行结论）：
    // 1. 异步发布只在 `publish_staged_job` 命中缓存：仅当缓存修订 work_sequence 不旧于本作业
    //    （作业在修订提交前已入队）才复用；前一作业已结算后再提交的"后发新 job"取得更大工作序号，
    //    会删除旧缓存条目并提交新槽位（不同句柄），公开入口上不能靠"后发新 job"触发跨组复用。
    // 2. 本用例因此用同一文件的两个不合并作业（显式格式键 vs 空格式键自动选路，均解析为同一 gated
    //    codec，发布缓存键相同）在单工作线程 FIFO 下确定性触发复用分支：先提交的显式作业提交缓存修订，
    //    后提交的自动作业在发布阶段命中缓存。两个作业都在工作线程各自解析，复用证据取自句柄按位相同、
    //    组驻留记账与释放语义，不取解析次数。

    void run_cached_reuse_insufficient() noexcept
    {
        const std::string case_prefix = "idasset.p3.group.budget.reuse.insufficient.";
        const std::string root = TempPath("idasset/p3/reuse_insufficient");
        const std::string input_text = "ri";
        const std::string payload_text = "G|" + input_text;
        const std::size_t payload_size = payload_text.size();
        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok = write_text_file(root + "/reuse_ins.wpg", input_text);
        Check(dirs_ok && fixtures_ok, case_prefix + "fixtures_written",
              "前置：写入独立夹具 reuse_ins.wpg（gated codec 输出 G|ri 共 4 字节）");
        if (!begin_or_skip((case_prefix + "session").c_str()))
        {
            return;
        }
        GatedState gated{};
        AssetManager& assets = AssetManager::instance();
        ID::Asset::AsyncConfig async_config{};
        async_config.worker_threads = 1;
        async_config.max_inflight_jobs = 8;
        async_config.max_staging_bytes = 1u << 20;
        Check(static_cast<bool>(assets.configure_async(async_config)), case_prefix + "configure_async_ok",
              "配置 1 个工作线程成功（发布顺序与提交顺序一致）");
        Check(register_gated_codec(assets, gated), case_prefix + "register_codec_ok",
              "注册可控 gated threadSafe codec（wpn.gated.v1）成功");
        Check(static_cast<bool>(assets.mount(root)), case_prefix + "mount_ok", "挂载独立夹具根成功");
        auto group_a_result = assets.create_group(AssetGroupDesc{ .name = "reuse_ins_a" });
        auto group_c_result = assets.create_group(
            AssetGroupDesc{ .name = "reuse_ins_c", .max_resident_bytes = payload_size - 1u });
        Check(static_cast<bool>(group_a_result) && static_cast<bool>(group_c_result), case_prefix + "create_groups_ok",
              "创建发布组 A（无组级限额）与复用请求组 C（限额 3 < 输出 4）成功");
        if (!group_a_result || !group_c_result)
        {
            end_session_checked((case_prefix + "session_end").c_str());
            return;
        }
        const AssetGroupId group_a = group_a_result.value();
        const AssetGroupId group_c = group_c_result.value();

        auto publisher_request = assets.request<Blob>("reuse_ins.wpg", gated_options(group_a));
        const bool publisher_submitted = static_cast<bool>(publisher_request);
        Check(publisher_submitted, case_prefix + "publisher_submit_ok",
              "发布组 A 提交显式格式键请求成功（先进入 gated parse）");
        if (!publisher_submitted)
        {
            gated.open_gate();
            end_session_checked((case_prefix + "session_end").c_str());
            return;
        }
        AssetRequest<Blob> publisher_ticket = std::move(publisher_request).value();
        const bool parse_entered = gated.wait_entered(1, 5000);
        Check(parse_entered, case_prefix + "publisher_parse_entered",
              "可控 parse 在 gate 上等待（发布组在途、缓存修订尚未提交）");
        auto reuse_request = assets.request<Blob>("reuse_ins.wpg", gated_auto_options(group_c));
        const bool reuse_submitted = static_cast<bool>(reuse_request);
        Check(reuse_submitted, case_prefix + "reuse_submit_ok",
              "复用请求组 C 提交自动选路请求成功（请求格式键与前者不同，独立成作业）");
        if (!reuse_submitted)
        {
            gated.open_gate();
            publisher_ticket.reset();
            end_session_checked((case_prefix + "session_end").c_str());
            return;
        }
        AssetRequest<Blob> reuse_ticket = std::move(reuse_request).value();
        Check(publisher_ticket.poll() == AssetRequestStatus::Pending
                  && reuse_ticket.poll() == AssetRequestStatus::Pending,
              case_prefix + "both_pending_before_publish",
              "放行且未 pump 前两票均 Pending（缓存修订尚未发布）");
        auto pending_a = assets.group_stats(group_a);
        auto pending_c = assets.group_stats(group_c);
        Check(pending_a && pending_c && pending_a.value().pending_requests == 1
                  && pending_c.value().pending_requests == 1,
              case_prefix + "pending_counted_for_both_groups",
              "两个在途作业各对其请求组计 1 个在途请求");
        gated.open_gate();
        const bool settled = pump_until(assets, [&publisher_ticket, &reuse_ticket]()
        {
            return publisher_ticket.poll() != AssetRequestStatus::Pending
                && reuse_ticket.poll() != AssetRequestStatus::Pending;
        });
        Check(settled, case_prefix + "both_settled", "放行并 pump 后两票均已结算");
        Check(publisher_ticket.poll() == AssetRequestStatus::Ready && publisher_ticket.handle().is_valid(),
              case_prefix + "publisher_ready_with_cache_revision",
              "发布组 A 票据 Ready 并发布缓存修订");
        Check(reuse_ticket.poll() == AssetRequestStatus::Failed
                  && reuse_ticket.error() == AssetError::OutOfBudget
                  && !reuse_ticket.handle().is_valid(),
              case_prefix + "insufficient_reuse_rejected_out_of_budget",
              "复用组 C 额度不足：本票 Failed、error=OutOfBudget、无句柄（不得借复用白嫖）");
        CheckErrorOf(reuse_ticket.take(), AssetError::OutOfBudget,
                     case_prefix + "insufficient_reuse_take_out_of_budget",
                     "复用组 C 票据 take() → OutOfBudget");
        auto stats_a_1 = assets.group_stats(group_a);
        auto stats_c_1 = assets.group_stats(group_c);
        Check(stats_a_1 && stats_a_1.value().resident_bytes == payload_size
                  && stats_a_1.value().pending_requests == 0,
              case_prefix + "publisher_group_accounted_once",
              "发布组 A 为该修订记入 4 字节驻留、在途归零");
        Check(stats_c_1 && stats_c_1.value().resident_bytes == 0
                  && stats_c_1.value().pending_requests == 0,
              case_prefix + "insufficient_group_no_membership_no_leak",
              "额度不足组不是该修订成员且无预算泄漏（驻留 0、在途 0）");

        auto publisher_lease_result = publisher_ticket.take();
        Check(static_cast<bool>(publisher_lease_result), case_prefix + "publisher_take_ok",
              "发布组 A 票据 take() 成功");
        ID::Asset::AssetHandle handle{};
        if (publisher_lease_result)
        {
            AssetLease<Blob> lease = std::move(publisher_lease_result).value();
            handle = lease.handle();
            const std::span<const std::byte> view = lease.view().bytes;
            Check(view.size() == payload_size
                      && std::memcmp(view.data(), payload_text.data(), payload_size) == 0,
                  case_prefix + "publisher_payload_ok", "发布组 A 租约读到真实 canonical 内容 G|ri");
            Check(static_cast<bool>(assets.release_group(group_c)),
                  case_prefix + "insufficient_group_release_ok_while_publisher_leased",
                  "发布组外部租约仍被持有时 release_group(复用被拒组) 成功：该组未成为本修订成员");
            auto stats_c_2 = assets.group_stats(group_c);
            Check(stats_c_2 && stats_c_2.value().resident_bytes == 0
                      && stats_c_2.value().pending_requests == 0,
                  case_prefix + "insufficient_group_stats_still_zero",
                  "释放后被拒组驻留与在途仍为 0");
            auto acquired = assets.acquire<Blob>(handle);
            bool acquire_ok = false;
            if (acquired)
            {
                const std::span<const std::byte> acquired_view = acquired.value().view().bytes;
                acquire_ok = acquired_view.size() == payload_size
                    && std::memcmp(acquired_view.data(), payload_text.data(), payload_size) == 0;
                acquired.value().reset();
            }
            Check(acquire_ok && assets.contains(handle),
                  case_prefix + "publisher_revision_intact_after_rejected_reuse",
                  "被拒复用不改动已缓存修订：同一句柄仍 contains 且 acquire 读到完整内容");
            lease.reset();
        }
        if (handle.is_valid() && assets.contains(handle))
        {
            Check(static_cast<bool>(assets.release_group(group_a)), case_prefix + "publisher_release_ok",
                  "租约释放后 release_group(A) 成功并卸载最后持有");
            Check(!assets.contains(handle), case_prefix + "handle_invalid_after_release",
                  "释放 A 后句柄不再命中 contains");
            auto stats_a_final = assets.group_stats(group_a);
            Check(stats_a_final && stats_a_final.value().resident_bytes == 0
                      && stats_a_final.value().pending_requests == 0,
                  case_prefix + "publisher_group_stats_zero_after_release",
                  "释放后 A 组驻留与在途归零");
        }
        else if (handle.is_valid())
        {
            (void)assets.unload(handle);
        }
        gated.open_gate();
        end_session_checked((case_prefix + "session_end").c_str());
    }

    void run_cached_reuse_exact() noexcept
    {
        const std::string case_prefix = "idasset.p3.group.budget.reuse.exact.";
        const std::string root = TempPath("idasset/p3/reuse_exact");
        const std::string input_text = "re";
        const std::string payload_text = "G|" + input_text;
        const std::size_t payload_size = payload_text.size();
        const bool dirs_ok = ensure_directory(root);
        const bool fixtures_ok = write_text_file(root + "/reuse_exact.wpg", input_text);
        Check(dirs_ok && fixtures_ok, case_prefix + "fixtures_written",
              "前置：写入独立夹具 reuse_exact.wpg（gated codec 输出 G|re 共 4 字节）");
        if (!begin_or_skip((case_prefix + "session").c_str()))
        {
            return;
        }
        GatedState gated{};
        AssetManager& assets = AssetManager::instance();
        ID::Asset::AsyncConfig async_config{};
        async_config.worker_threads = 1;
        async_config.max_inflight_jobs = 8;
        async_config.max_staging_bytes = 1u << 20;
        Check(static_cast<bool>(assets.configure_async(async_config)), case_prefix + "configure_async_ok",
              "配置 1 个工作线程成功（发布顺序与提交顺序一致）");
        Check(register_gated_codec(assets, gated), case_prefix + "register_codec_ok",
              "注册可控 gated threadSafe codec（wpn.gated.v1）成功");
        Check(static_cast<bool>(assets.mount(root)), case_prefix + "mount_ok", "挂载独立夹具根成功");
        auto group_a_result = assets.create_group(AssetGroupDesc{ .name = "reuse_exact_a" });
        auto group_b_result = assets.create_group(
            AssetGroupDesc{ .name = "reuse_exact_b", .max_resident_bytes = payload_size });
        Check(static_cast<bool>(group_a_result) && static_cast<bool>(group_b_result), case_prefix + "create_groups_ok",
              "创建发布组 A（无组级限额）与复用请求组 B（限额恰好 4 == 输出字节数）成功");
        if (!group_a_result || !group_b_result)
        {
            end_session_checked((case_prefix + "session_end").c_str());
            return;
        }
        const AssetGroupId group_a = group_a_result.value();
        const AssetGroupId group_b = group_b_result.value();

        auto publisher_request = assets.request<Blob>("reuse_exact.wpg", gated_options(group_a));
        const bool publisher_submitted = static_cast<bool>(publisher_request);
        Check(publisher_submitted, case_prefix + "publisher_submit_ok",
              "发布组 A 提交显式格式键请求成功（先进入 gated parse）");
        if (!publisher_submitted)
        {
            gated.open_gate();
            end_session_checked((case_prefix + "session_end").c_str());
            return;
        }
        AssetRequest<Blob> publisher_ticket = std::move(publisher_request).value();
        const bool parse_entered = gated.wait_entered(1, 5000);
        Check(parse_entered, case_prefix + "publisher_parse_entered",
              "可控 parse 在 gate 上等待（发布组在途、缓存修订尚未提交）");
        auto reuse_first = assets.request<Blob>("reuse_exact.wpg", gated_auto_options(group_b));
        auto reuse_second = assets.request<Blob>("reuse_exact.wpg", gated_auto_options(group_b));
        const bool reuse_submitted = static_cast<bool>(reuse_first) && static_cast<bool>(reuse_second);
        Check(reuse_submitted, case_prefix + "reuse_submit_two_ok",
              "复用请求组 B 对同一文件提交两张自动选路请求成功（同键合并为一个复用作业）");
        if (!reuse_submitted)
        {
            gated.open_gate();
            publisher_ticket.reset();
            if (reuse_first)
            {
                reuse_first.value().reset();
            }
            if (reuse_second)
            {
                reuse_second.value().reset();
            }
            end_session_checked((case_prefix + "session_end").c_str());
            return;
        }
        AssetRequest<Blob> reuse_ticket_1 = std::move(reuse_first).value();
        AssetRequest<Blob> reuse_ticket_2 = std::move(reuse_second).value();
        Check(publisher_ticket.poll() == AssetRequestStatus::Pending
                  && reuse_ticket_1.poll() == AssetRequestStatus::Pending
                  && reuse_ticket_2.poll() == AssetRequestStatus::Pending,
              case_prefix + "all_pending_before_publish",
              "放行且未 pump 前三票均 Pending（缓存修订尚未发布）");
        auto pending_a = assets.group_stats(group_a);
        auto pending_b = assets.group_stats(group_b);
        Check(pending_a && pending_b && pending_a.value().pending_requests == 1
                  && pending_b.value().pending_requests == 1,
              case_prefix + "pending_counted_once_for_duplicate_group_requests",
              "同键合并共享一个作业：A/B 组各计 1 个在途请求（B 的两张同组票不双计）");
        gated.open_gate();
        const bool settled = pump_until(assets, [&publisher_ticket, &reuse_ticket_1, &reuse_ticket_2]()
        {
            return publisher_ticket.poll() != AssetRequestStatus::Pending
                && reuse_ticket_1.poll() != AssetRequestStatus::Pending
                && reuse_ticket_2.poll() != AssetRequestStatus::Pending;
        });
        Check(settled, case_prefix + "all_tickets_settled", "放行并 pump 后三票均已结算");
        Check(publisher_ticket.poll() == AssetRequestStatus::Ready
                  && reuse_ticket_1.poll() == AssetRequestStatus::Ready
                  && reuse_ticket_2.poll() == AssetRequestStatus::Ready,
              case_prefix + "all_three_ready",
              "发布组 A 与复用组 B 的两张票据均为 Ready（恰好足额组可入组）");
        const ID::Asset::AssetHandle handle_a = publisher_ticket.handle();
        const ID::Asset::AssetHandle handle_b1 = reuse_ticket_1.handle();
        const ID::Asset::AssetHandle handle_b2 = reuse_ticket_2.handle();
        Check(handle_a.is_valid() && handle_a == handle_b1 && handle_a == handle_b2,
              case_prefix + "cache_reuse_shares_same_live_handle",
              "缓存复用共享同一活修订句柄：A 票与 B 组两次请求句柄按位相同（不是新提交的新槽位）");
        auto stats_a = assets.group_stats(group_a);
        auto stats_b = assets.group_stats(group_b);
        Check(stats_a && stats_a.value().resident_bytes == payload_size
                  && stats_a.value().pending_requests == 0
                  && stats_b && stats_b.value().resident_bytes == payload_size
                  && stats_b.value().pending_requests == 0,
              case_prefix + "logical_quota_charged_once_per_group",
              "两成员组各逻辑计费一次 4 字节；B 重复同组请求不双计（不出现 8 字节），两组在途归零");

        auto lease_a_result = publisher_ticket.take();
        auto lease_b1_result = reuse_ticket_1.take();
        auto lease_b2_result = reuse_ticket_2.take();
        Check(static_cast<bool>(lease_a_result) && static_cast<bool>(lease_b1_result)
                  && static_cast<bool>(lease_b2_result),
              case_prefix + "take_all_three_ok", "三张票据各自 take() 成功");
        if (lease_a_result && lease_b1_result && lease_b2_result)
        {
            AssetLease<Blob> lease_a = std::move(lease_a_result).value();
            AssetLease<Blob> lease_b1 = std::move(lease_b1_result).value();
            AssetLease<Blob> lease_b2 = std::move(lease_b2_result).value();
            const std::span<const std::byte> view_a = lease_a.view().bytes;
            const std::span<const std::byte> view_b1 = lease_b1.view().bytes;
            const std::span<const std::byte> view_b2 = lease_b2.view().bytes;
            Check(lease_a.handle() == handle_a && lease_b1.handle() == handle_a
                      && lease_b2.handle() == handle_a
                      && view_a.size() == payload_size
                      && std::memcmp(view_a.data(), payload_text.data(), payload_size) == 0
                      && view_b1.size() == payload_size
                      && std::memcmp(view_b1.data(), payload_text.data(), payload_size) == 0
                      && view_b2.size() == payload_size
                      && std::memcmp(view_b2.data(), payload_text.data(), payload_size) == 0,
                  case_prefix + "all_leases_read_same_revision_payload",
                  "三个租约固定同一句柄并读到同一 canonical 内容 G|re");
            lease_a.reset();
            lease_b1.reset();
            lease_b2.reset();
        }
        if (handle_a.is_valid() && assets.contains(handle_a))
        {
            Check(static_cast<bool>(assets.release_group(group_a)), case_prefix + "release_a_ok",
                  "三份租约释放后 release_group(A) 成功（只撤 A 的成员关系）");
            Check(assets.contains(handle_a), case_prefix + "b_still_holds_after_release_a",
                  "释放组 A 后 B 仍持有：槽位与物理数据保留");
            auto acquired = assets.acquire<Blob>(handle_a);
            bool acquire_ok = false;
            if (acquired)
            {
                const std::span<const std::byte> acquired_view = acquired.value().view().bytes;
                acquire_ok = acquired_view.size() == payload_size
                    && std::memcmp(acquired_view.data(), payload_text.data(), payload_size) == 0;
                acquired.value().reset();
            }
            Check(acquire_ok, case_prefix + "b_acquire_valid_after_release_a",
                  "释放组 A 后仍能经同一句柄 acquire 到 B 持有的完整内容（G|re）");
            auto stats_b_after_a = assets.group_stats(group_b);
            Check(stats_b_after_a && stats_b_after_a.value().resident_bytes == payload_size,
                  case_prefix + "b_stats_kept_after_release_a", "释放 A 后 B 仍记入 4 字节驻留");
            Check(static_cast<bool>(assets.release_group(group_b)), case_prefix + "release_last_b_ok",
                  "释放最后成员组 B 成功并卸载物理数据");
            Check(!assets.contains(handle_a), case_prefix + "handle_invalid_after_last_release",
                  "最后回收：释放 B 后句柄不再命中 contains");
            CheckErrorOf(assets.acquire<Blob>(handle_a), AssetError::InvalidHandle,
                         case_prefix + "handle_invalid_after_last_release_acquire",
                         "最后回收：旧句柄 acquire → InvalidHandle");
            auto stats_b_final = assets.group_stats(group_b);
            auto stats_a_final = assets.group_stats(group_a);
            Check(stats_b_final && stats_b_final.value().resident_bytes == 0
                      && stats_b_final.value().pending_requests == 0
                      && stats_a_final && stats_a_final.value().resident_bytes == 0
                      && stats_a_final.value().pending_requests == 0,
                  case_prefix + "all_groups_zero_after_reclaim",
                  "最后回收后 A/B 两组驻留与在途均归零");
        }
        else if (handle_a.is_valid())
        {
            (void)assets.unload(handle_a);
        }
        gated.open_gate();
        end_session_checked((case_prefix + "session_end").c_str());
    }

    void CaseAsyncCacheReuseGroupQuota() noexcept
    {
        run_cached_reuse_insufficient();
        run_cached_reuse_exact();
    }

    // ---- 用例：关闭（Draining）与在途请求/票据/读批次 ----

    void CaseAsyncCloseDrain() noexcept
    {
        const std::string root = TempPath("idasset/p3/close");
        const bool dirs_ok = ensure_directory(root + "/weapons");
        const bool fixtures_ok =
            write_text_file(root + "/weapons/a.wpn", "a")
            && write_text_file(root + "/weapons/b.wpn", "b");
        Check(dirs_ok && fixtures_ok, "idasset.p3.close.fixtures_written", "前置：写入关闭用例夹具");

        // 1) Ready 未取走的票据阻止关闭并保持 Draining
        if (begin_or_skip("idasset.p3.close.ready.session"))
        {
            AsyncState state{};
            AssetManager& assets = AssetManager::instance();
            Check(register_async_codec(assets, state) && static_cast<bool>(assets.mount(root)),
                  "idasset.p3.close.ready.setup", "注册 async codec 并挂载夹具根");
            auto request = assets.request<Blob>("weapons/a.wpn", async_options());
            Check(static_cast<bool>(request), "idasset.p3.close.ready.submit_ok", "提交请求成功");
            if (request)
            {
                AssetRequest<Blob> ticket = std::move(request).value();
                const bool ready = pump_until(assets, [&ticket]()
                {
                    return ticket.poll() == AssetRequestStatus::Ready;
                });
                Check(ready, "idasset.p3.close.ready.ticket_ready", "前置：票据 Ready 且未 take");
                bool shutdown_result = true;
                const bool redirected = IdAssetTest::quiet_shutdown(shutdown_result);
                Check(redirected && !shutdown_result && ID::Asset::is_initialized()
                          && ticket.poll() == AssetRequestStatus::Ready,
                      "idasset.p3.close.ready.shutdown_blocked_by_ticket",
                      "存在 Ready 未取走票据：shutdown() 返回 false、仍初始化并保持 Draining");
                CheckErrorOf(assets.load_memory<Blob>(as_bytes("x", 1)), AssetError::Busy,
                             "idasset.p3.close.ready.load_busy",
                             "Draining 期间 load_memory → Busy");
                auto busy_request = assets.request<Blob>("weapons/a.wpn", async_options());
                CheckErrorOf(busy_request, AssetError::Busy,
                             "idasset.p3.close.ready.request_busy",
                             "Draining 期间新 request → Busy");
                ticket.reset();
                bool retry_result = false;
                const bool retry_redirected = IdAssetTest::quiet_shutdown(retry_result);
                Check(retry_redirected && retry_result && !ID::Asset::is_initialized(),
                      "idasset.p3.close.ready.shutdown_retry_completes",
                      "票据释放后重试 shutdown() 完成关闭并返回 true");
            }
            end_session_checked("idasset.p3.close.ready.session_end");
        }

        // 2) 在途请求在关闭时被取消排空
        if (begin_or_skip("idasset.p3.close.pending.session"))
        {
            AsyncState state{};
            AssetManager& assets = AssetManager::instance();
            Check(register_async_codec(assets, state) && static_cast<bool>(assets.mount(root)),
                  "idasset.p3.close.pending.setup", "注册 async codec 并挂载夹具根");
            auto request = assets.request<Blob>("weapons/b.wpn", async_options());
            Check(static_cast<bool>(request), "idasset.p3.close.pending.submit_ok", "提交请求成功");
            bool shutdown_result = false;
            const bool redirected = IdAssetTest::quiet_shutdown(shutdown_result);
            Check(redirected && shutdown_result && !ID::Asset::is_initialized(),
                  "idasset.p3.close.pending.shutdown_drains_inflight",
                  "无 Ready 票据时 shutdown() 取消在途作业、join 工作线程并完成关闭");
            if (request)
            {
                AssetRequest<Blob> ticket = std::move(request).value();
                Check(ticket.poll() == AssetRequestStatus::Cancelled
                          && ticket.error() == AssetError::Cancelled,
                      "idasset.p3.close.pending.ticket_cancelled",
                      "关闭排空后票据状态 Cancelled、error=Cancelled");
                CheckErrorOf(ticket.take(), AssetError::Cancelled,
                             "idasset.p3.close.pending.take_cancelled_after_close",
                             "已取消票据在关闭后仍可安全 query/take（返回 Cancelled）");
                ticket.reset();
            }
            end_session_checked("idasset.p3.close.pending.session_end");
        }

        // 3) 活动读批次阻止关闭
        if (begin_or_skip("idasset.p3.close.batch.session"))
        {
            AssetManager& assets = AssetManager::instance();
            auto loaded = assets.load_memory<Blob>(as_bytes("batch", 5));
            Check(static_cast<bool>(loaded), "idasset.p3.close.batch.load_ok", "前置：加载 Blob 并冻结");
            auto batch_result = assets.begin_read();
            Check(static_cast<bool>(batch_result), "idasset.p3.close.batch.begin_ok", "开启读批次成功");
            if (batch_result)
            {
                AssetReadBatch batch = std::move(batch_result).value();
                bool shutdown_result = true;
                const bool redirected = IdAssetTest::quiet_shutdown(shutdown_result);
                Check(redirected && !shutdown_result && ID::Asset::is_initialized(),
                      "idasset.p3.close.batch.shutdown_blocked_by_batch",
                      "活动读批次存在时 shutdown() 返回 false 并保持初始化（Draining）");
                batch.end();
                if (loaded)
                {
                    loaded.value().reset();
                }
                bool retry_result = false;
                const bool retry_redirected = IdAssetTest::quiet_shutdown(retry_result);
                Check(retry_redirected && retry_result && !ID::Asset::is_initialized(),
                      "idasset.p3.close.batch.shutdown_retry_completes",
                      "批次结束并释放租约后重试 shutdown() 完成关闭");
            }
            else if (loaded)
            {
                loaded.value().reset();
            }
            end_session_checked("idasset.p3.close.batch.session_end");
        }
    }

    // ---- 用例：帧内只读批次 ----

    void CaseReadBatch() noexcept
    {
        if (!begin_or_skip("idasset.p3.batch.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();

        CheckErrorOf(assets.begin_read(), AssetError::Busy,
                     "idasset.p3.batch.begin_before_start_busy",
                     "尚未 start/冻结时 begin_read() → Busy");

        const std::string blob_text = "batch-blob";
        const std::string text_text = "batch-text";
        auto blob_loaded = assets.load_memory<Blob>(as_bytes(blob_text.data(), blob_text.size()));
        auto text_loaded = assets.load_memory<Text>(as_bytes(text_text.data(), text_text.size()));
        Check(static_cast<bool>(blob_loaded) && static_cast<bool>(text_loaded),
              "idasset.p3.batch.setup_loads", "前置：加载 Blob 与 Text 各一份");
        if (!blob_loaded || !text_loaded)
        {
            if (blob_loaded) { blob_loaded.value().reset(); }
            if (text_loaded) { text_loaded.value().reset(); }
            end_session_checked("idasset.p3.batch.session_end");
            return;
        }
        AssetLease<Blob> blob_lease = std::move(blob_loaded).value();
        AssetLease<Text> text_lease = std::move(text_loaded).value();
        const ID::Asset::AssetHandle blob_handle = blob_lease.handle();
        const ID::Asset::AssetHandle text_handle = text_lease.handle();

        auto stale_loaded = assets.load_memory<Blob>(as_bytes("stale", 5));
        ID::Asset::AssetHandle stale_handle{};
        if (stale_loaded)
        {
            stale_handle = stale_loaded.value().handle();
            stale_loaded.value().reset();
            Check(static_cast<bool>(assets.unload(stale_handle)), "idasset.p3.batch.prepare_stale_handle",
                  "前置：卸载一个 Blob 得到陈旧句柄");
        }
        auto group_result = assets.create_group(AssetGroupDesc{ .name = "batch_group" });
        Check(static_cast<bool>(group_result), "idasset.p3.batch.create_group_ok", "创建批次用资源组成功");
        const AssetGroupId gid = group_result ? group_result.value() : static_cast<AssetGroupId>(0);

        AssetReadBatch empty_batch;
        CheckErrorOf(assets.resolve<Blob>(empty_batch, blob_handle), AssetError::InvalidData,
                     "idasset.p3.batch.resolve_without_batch_invalid",
                     "空令牌/未开启批次的 resolve → InvalidData");

        auto batch_result = assets.begin_read();
        Check(static_cast<bool>(batch_result), "idasset.p3.batch.begin_ok", "start 后开启只读批次成功");
        if (batch_result)
        {
            AssetReadBatch batch = std::move(batch_result).value();
            CheckErrorOf(assets.begin_read(), AssetError::Busy,
                         "idasset.p3.batch.second_batch_busy", "同一时刻第二个 begin_read() → Busy");

            auto resolved_blob = assets.resolve<Blob>(batch, blob_handle);
            Check(static_cast<bool>(resolved_blob)
                      && resolved_blob.value().bytes.size() == blob_text.size()
                      && std::memcmp(resolved_blob.value().bytes.data(), blob_text.data(),
                          blob_text.size()) == 0,
                  "idasset.p3.batch.resolve_blob_ok", "批次内 resolve<Blob> 返回借用视图且数据一致");
            CheckErrorOf(assets.resolve<Text>(batch, blob_handle), AssetError::TypeMismatch,
                         "idasset.p3.batch.resolve_wrong_type", "句柄类型与 T 不一致 → TypeMismatch");
            CheckErrorOf(assets.resolve<Blob>(batch, ID::Asset::AssetHandle{}), AssetError::InvalidHandle,
                         "idasset.p3.batch.resolve_invalid_handle", "无效哨兵句柄 → InvalidHandle");
            CheckErrorOf(assets.resolve<Blob>(batch, stale_handle), AssetError::InvalidHandle,
                         "idasset.p3.batch.resolve_stale_handle", "已卸载旧句柄 → InvalidHandle");
            CheckErrorOf(assets.resolve<Blob>(batch, text_handle), AssetError::TypeMismatch,
                         "idasset.p3.batch.resolve_text_as_blob", "Text 句柄按 Blob resolve → TypeMismatch");

            const ID::Asset::AssetHandle handles[4] = {
                blob_handle, ID::Asset::AssetHandle{}, text_handle, stale_handle,
            };
            ID::Asset::BlobView views[4] = {};
            AssetError errors[4] = {
                AssetError::Busy, AssetError::Busy, AssetError::Busy, AssetError::Busy,
            };
            const std::size_t successes = assets.resolve_batch<Blob>(batch,
                std::span<const ID::Asset::AssetHandle>(handles, 4),
                std::span<ID::Asset::BlobView>(views, 4),
                std::span<AssetError>(errors, 4));
            Check(successes == 1 && errors[0] == AssetError::None
                      && errors[1] == AssetError::InvalidHandle
                      && errors[2] == AssetError::TypeMismatch
                      && errors[3] == AssetError::InvalidHandle
                      && views[0].bytes.size() == blob_text.size(),
                  "idasset.p3.batch.resolve_batch_order_and_errors",
                  "resolve_batch 保持输入顺序、返回成功数 1 并逐项标错");

            // 输出缓冲长度不足：只写落在缓冲范围内的项，不越界改写缓冲外哨兵
            const ID::Asset::AssetHandle short_handles[2] = { blob_handle, blob_handle };
            ID::Asset::BlobView short_views[2] = {};
            const std::byte guard_byte = std::byte{ 0x5A };
            short_views[1].bytes = std::span<const std::byte>(&guard_byte, 1);
            AssetError short_errors[2] = { AssetError::Busy, AssetError::CapacityExceeded };
            const std::size_t short_successes = assets.resolve_batch<Blob>(batch,
                std::span<const ID::Asset::AssetHandle>(short_handles, 2),
                std::span<ID::Asset::BlobView>(short_views, 1),
                std::span<AssetError>(short_errors, 1));
            Check(short_errors[1] == AssetError::CapacityExceeded
                      && short_views[1].bytes.data() == &guard_byte
                      && short_views[1].bytes.size() == 1,
                  "idasset.p3.batch.resolve_batch_short_buffers_no_overrun",
                  "输出缓冲短于句柄数时只写缓冲范围内项，不越界改写范围外哨兵");
            (void)short_successes;

            // 批次活动期间结构性变化一律 Busy；assign_group 只改记账允许
            CheckErrorOf(assets.unload(blob_handle), AssetError::Busy,
                         "idasset.p3.batch.unload_busy", "批次活动期间 unload → Busy");
            CheckErrorOf(assets.clear(), AssetError::Busy,
                         "idasset.p3.batch.clear_busy", "批次活动期间 clear → Busy");
            CheckErrorOf(assets.pump_completions(), AssetError::Busy,
                         "idasset.p3.batch.pump_busy", "批次活动期间 pump_completions → Busy");
            CheckErrorOf(assets.reload(blob_handle, "missing.txt"), AssetError::Busy,
                         "idasset.p3.batch.reload_busy", "批次活动期间 reload → Busy");
            CheckErrorOf(assets.trim_to_budget(0), AssetError::Busy,
                         "idasset.p3.batch.trim_busy", "批次活动期间 trim_to_budget → Busy");
            CheckErrorOf(assets.release_group(gid), AssetError::Busy,
                         "idasset.p3.batch.release_group_busy", "批次活动期间 release_group → Busy");
            CheckErrorOf(assets.load_memory<Blob>(as_bytes("x", 1)), AssetError::Busy,
                         "idasset.p3.batch.sync_load_memory_busy",
                         "批次活动期间同步加载入口 → Busy");
            Check(static_cast<bool>(assets.assign_group(blob_handle, gid)),
                  "idasset.p3.batch.assign_group_allowed",
                  "批次活动期间 assign_group 只改记账：允许并成功");

            // 批次结束/令牌失效与移动语义
            AssetReadBatch moved = std::move(batch);
            Check(!batch.is_active() && moved.is_active(), "idasset.p3.batch.move_token_state",
                  "移动后源令牌非活动、目标令牌有效");
            moved.end();
            Check(!moved.is_active(), "idasset.p3.batch.end_closes", "end() 结束后令牌非活动");
            CheckErrorOf(assets.resolve<Blob>(moved, blob_handle), AssetError::InvalidData,
                         "idasset.p3.batch.resolve_after_end_invalid",
                         "已结束批次令牌 resolve → InvalidData");
            auto batch_again = assets.begin_read();
            Check(static_cast<bool>(batch_again), "idasset.p3.batch.reopen_after_end_ok",
                  "结束后可重新开启新批次（批次序号递增）");
            if (batch_again)
            {
                batch_again.value().end();
            }

            // 活动批次阻止关闭，批次结束后重试
            auto batch_for_shutdown = assets.begin_read();
            if (batch_for_shutdown)
            {
                AssetReadBatch token = std::move(batch_for_shutdown).value();
                bool shutdown_result = true;
                const bool redirected = IdAssetTest::quiet_shutdown(shutdown_result);
                Check(redirected && !shutdown_result && ID::Asset::is_initialized(),
                      "idasset.p3.batch.shutdown_blocked_by_batch_guard",
                      "活动读批次存在时 shutdown() 返回 false 并保持初始化");
                token.end();
            }
        }

        blob_lease.reset();
        text_lease.reset();
        bool final_shutdown = false;
        const bool final_redirected = IdAssetTest::quiet_shutdown(final_shutdown);
        Check(final_redirected && final_shutdown && !ID::Asset::is_initialized(),
              "idasset.p3.batch.shutdown_after_release_ok",
              "批次结束且租约释放后 shutdown() 完成关闭");
        end_session_checked("idasset.p3.batch.session_end");
    }

    // ---- 用例：热重载、资源组与按预算回收 ----

    void CaseReloadGroupsAndTrim() noexcept
    {
        const std::string root = TempPath("idasset/p3/reload");
        const bool dirs_ok = ensure_directory(root + "/data");
        const bool fixtures_ok = write_text_file(root + "/data/dyn.txt", "v1");
        Check(dirs_ok && fixtures_ok, "idasset.p3.reload.fixtures_written", "前置：写入热重载夹具");

        if (!begin_or_skip("idasset.p3.reload.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.p3.reload.mount_ok", "挂载热重载夹具根成功");
        auto group_result = assets.create_group(AssetGroupDesc{ .name = "reload_group" });
        Check(static_cast<bool>(group_result), "idasset.p3.reload.create_group_ok", "创建热重载用资源组成功");
        const AssetGroupId gid = group_result ? group_result.value() : static_cast<AssetGroupId>(0);

        auto loaded = assets.load<Text>("data/dyn.txt");
        Check(static_cast<bool>(loaded), "idasset.p3.reload.load_ok", "加载初版 Text 文件成功");
        if (loaded)
        {
            AssetLease<Text> old_lease = std::move(loaded).value();
            const ID::Asset::AssetHandle handle = old_lease.handle();
            Check(old_lease.view().text == "v1", "idasset.p3.reload.initial_content",
                  "初版租约内容为 v1");
            Check(static_cast<bool>(assets.assign_group(handle, gid)), "idasset.p3.reload.assign_group_ok",
                  "把槽位归属到 reload_group");
            auto stats_before = assets.group_stats(gid);
            Check(static_cast<bool>(stats_before) && stats_before.value().resident_bytes == 2,
                  "idasset.p3.reload.group_stats_initial", "初版 2 字节计入组驻留");

            Check(write_text_file(root + "/data/dyn.txt", "v2-long"), "idasset.p3.reload.rewrite_ok",
                  "前置：改写源文件为 v2-long");
            Check(static_cast<bool>(assets.reload(handle, "data/dyn.txt")), "idasset.p3.reload.reload_ok",
                  "reload 热替换同一槽位修订成功");
            Check(old_lease.view().text == "v1", "idasset.p3.reload.old_lease_keeps_old_revision",
                  "旧租约继续固定旧修订 v1，不被热替换改写");
            auto new_acquired = assets.acquire<Text>(handle);
            Check(static_cast<bool>(new_acquired) && new_acquired.value().view().text == "v2-long"
                      && new_acquired.value().handle() == handle,
                  "idasset.p3.reload.new_revision_same_handle",
                  "同一逻辑句柄 acquire 取得新修订 v2-long（句柄/代数不变）");
            auto stats_during = assets.group_stats(gid);
            Check(static_cast<bool>(stats_during)
                      && stats_during.value().resident_bytes == 2 + 7,
                  "idasset.p3.reload.old_revision_counts_in_group_budget",
                  "旧修订仍被旧租约借用期间与新版合计 9 字节计入组驻留与预算");
            if (new_acquired)
            {
                CheckErrorOf(assets.unload(handle), AssetError::Busy,
                             "idasset.p3.reload.unload_busy_with_lease",
                             "新租约存在时 unload → Busy，不强删活数据");
                new_acquired.value().reset();
            }
            old_lease.reset();
            (void)assets.pump_completions();
            auto stats_after = assets.group_stats(gid);
            Check(static_cast<bool>(stats_after) && stats_after.value().resident_bytes == 7,
                  "idasset.p3.reload.old_revision_reclaimed_on_safe_point",
                  "旧租约释放后安全点回收旧修订并扣减组驻留（剩 7 字节）");
            Check(static_cast<bool>(assets.unload(handle)), "idasset.p3.reload.unload_after_release_ok",
                  "租约全部释放后卸载槽位成功");
            auto stats_released = assets.group_stats(gid);
            Check(static_cast<bool>(stats_released) && stats_released.value().resident_bytes == 0,
                  "idasset.p3.reload.group_stats_zero_after_unload", "卸载后组驻留归零");
        }

        // 失败重载保留旧修订
        Check(write_text_file(root + "/data/dyn.txt", "v3"), "idasset.p3.reload.rewrite_v3_ok",
              "前置：源文件改为 v3");
        auto failed_loaded = assets.load<Text>("data/dyn.txt");
        Check(static_cast<bool>(failed_loaded), "idasset.p3.reload.failed_precondition_load_ok",
              "前置：加载 v3 成功");
        if (failed_loaded)
        {
            AssetLease<Text> lease = std::move(failed_loaded).value();
            const ID::Asset::AssetHandle handle = lease.handle();
            CheckErrorOf(assets.reload(handle, "data/missing.txt"), AssetError::IoError,
                         "idasset.p3.reload.missing_source_report_io",
                         "reload 源文件不存在 → IoError");
            Check(lease.view().text == "v3" && assets.contains(handle),
                  "idasset.p3.reload.failed_reload_keeps_old_revision",
                  "失败重载保留旧修订 v3 与槽位");
            auto still_old = assets.acquire<Text>(handle);
            Check(static_cast<bool>(still_old) && still_old.value().view().text == "v3",
                  "idasset.p3.reload.failed_reload_new_acquire_old",
                  "失败重载后新 acquire 仍取到旧修订 v3");
            if (still_old)
            {
                still_old.value().reset();
            }
            lease.reset();
            Check(static_cast<bool>(assets.unload(handle)), "idasset.p3.reload.failed_unload_ok",
                  "失败重载场景清理槽位成功");
        }

        // 资源组校验与按预算回收
        auto group_limited = assets.create_group(AssetGroupDesc{ .name = "group_8", .max_resident_bytes = 8 });
        Check(static_cast<bool>(group_limited), "idasset.p3.group.create_limited_ok", "创建驻留上限 8 字节的组");
        CheckErrorOf(assets.create_group(AssetGroupDesc{ .name = "bad name" }), AssetError::InvalidData,
                     "idasset.p3.group.invalid_name_rejected", "组名含空格非法 → InvalidData");
        CheckErrorOf(assets.create_group(AssetGroupDesc{ .name = "group_8" }), AssetError::InvalidData,
                     "idasset.p3.group.duplicate_name_rejected", "重复组名 → InvalidData");
        CheckErrorOf(assets.release_group(ID::Asset::kAssetGroupDefault), AssetError::InvalidData,
                     "idasset.p3.group.release_default_rejected", "默认组不可按组释放 → InvalidData");
        CheckErrorOf(assets.release_group(999), AssetError::InvalidData,
                     "idasset.p3.group.release_unknown_rejected", "未创建组 id → InvalidData");
        auto group_stats_default = assets.group_stats(ID::Asset::kAssetGroupDefault);
        CheckErrorOf(group_stats_default, AssetError::InvalidData,
                     "idasset.p3.group.stats_default_rejected", "默认组 group_stats → InvalidData");

        const std::string eight = "12345678";
        auto blob1 = assets.load_memory<Blob>(as_bytes(eight.data(), eight.size()));
        auto blob2 = assets.load_memory<Blob>(as_bytes(eight.data(), eight.size()));
        Check(static_cast<bool>(blob1) && static_cast<bool>(blob2), "idasset.p3.group.blobs_loaded",
              "前置：加载两个 8 字节 Blob");
        if (group_limited && blob1 && blob2)
        {
            const AssetGroupId limited = group_limited.value();
            AssetLease<Blob> lease1 = std::move(blob1).value();
            AssetLease<Blob> lease2 = std::move(blob2).value();
            const ID::Asset::AssetHandle handle1 = lease1.handle();
            const ID::Asset::AssetHandle handle2 = lease2.handle();
            Check(static_cast<bool>(assets.assign_group(handle1, limited)),
                  "idasset.p3.group.assign_first_ok", "第一个 8 字节 Blob 归入上限 8 的组成功");
            CheckErrorOf(assets.assign_group(handle2, limited), AssetError::OutOfBudget,
                         "idasset.p3.group.assign_second_over_budget",
                         "第二个 8 字节 Blob 归入同一组超组预算 → OutOfBudget");
            auto limited_stats = assets.group_stats(limited);
            Check(static_cast<bool>(limited_stats) && limited_stats.value().resident_bytes == 8,
                  "idasset.p3.group.assign_failed_keeps_stats", "分配失败不改变组驻留记账");
            CheckErrorOf(assets.release_group(limited), AssetError::Busy,
                         "idasset.p3.group.release_busy_with_lease",
                         "组内仍有外部租约 → release_group 返回 Busy 且不部分释放");
            Check(assets.contains(handle1) && assets.contains(handle2),
                  "idasset.p3.group.busy_release_keeps_members", "Busy 的 release_group 不卸载任何成员");
            lease1.reset();
            lease2.reset();
            Check(static_cast<bool>(assets.release_group(limited)), "idasset.p3.group.release_ok",
                  "成员租约释放后 release_group 成功");
            Check(!assets.contains(handle1) && assets.contains(handle2),
                  "idasset.p3.group.release_unloads_only_members",
                  "release_group 卸载该组成员槽位，不触碰默认组的其它资源");
            Check(static_cast<bool>(assets.unload(handle2)), "idasset.p3.group.unload_default_ok",
                  "默认组资源随后单独卸载成功");
            auto released_stats = assets.group_stats(limited);
            Check(static_cast<bool>(released_stats) && released_stats.value().resident_bytes == 0,
                  "idasset.p3.group.released_stats_zero", "按组释放后组驻留归零");
        }

        // trim_to_budget：不强删有租约数据，释放后回收达到目标
        auto trim1 = assets.load_memory<Blob>(as_bytes(eight.data(), eight.size()));
        auto trim2 = assets.load_memory<Blob>(as_bytes(eight.data(), eight.size()));
        Check(static_cast<bool>(trim1) && static_cast<bool>(trim2), "idasset.p3.trim.loads_ok",
              "前置：为按预算回收加载两个 Blob");
        if (trim1 && trim2)
        {
            AssetLease<Blob> held = std::move(trim1).value();
            const ID::Asset::AssetHandle held_handle = held.handle();
            std::move(trim2).value().reset();       // 槽位仍驻留但无外部租约
            CheckErrorOf(assets.trim_to_budget(0), AssetError::OutOfBudget,
                         "idasset.p3.trim.out_of_budget_with_leased",
                         "仍有外部租约持有数据时 trim_to_budget(0) → OutOfBudget");
            Check(assets.contains(held_handle), "idasset.p3.trim.keeps_leased_slot",
                  "trim_to_budget 不强删有租约的槽位");
            held.reset();
            Check(static_cast<bool>(assets.trim_to_budget(0)), "idasset.p3.trim.success_after_release",
                  "释放租约后 trim_to_budget(0) 回收全部可回收项成功");
            Check(!assets.contains(held_handle), "idasset.p3.trim.unloads_reclaimed_slot",
                  "回收后句柄不再命中");
        }

        end_session_checked("idasset.p3.reload.session_end");
    }
} // namespace

namespace ID::Bench
{
    void IdAssetP3CorrectnessTest() noexcept
    {
        ReportLine(std::string("config (IDAsset P3): 被测对象 = IDPlugin/IDAsset 公开异步请求/票据、读批次、热重载、"
                   "资源组与按预算回收（ID_ASSET_API_VERSION=") + std::to_string(ID_ASSET_API_VERSION)
                   + "）；线程/对齐语义按公开头断言；异步等待统一有界超时");
        ReportLine("config (IDAsset P3): 覆盖 = 同键合并（同组与不同具名组同逻辑键同输入修订均精确一次解析、"
                   "共享发布句柄；可控 gated codec 分别验证 A→B 与 B→A 提交先后）"
                   " + 两具名组持有/按组释放（外部租约 Busy 不部分改变；释放 A 不抢卸仍被 B 持有的数据；"
                   "释放最后 B 后句柄失效）+ 单归属 assign_group 迁移独立 + 单票取消跨组不影响另一票"
                   " + 组预算不足不窃取他组资源 + 同键跨组在途合并按组配额分流（限额低于输出或既有余额占用："
                   "仅不足组票 OutOfBudget、另一组 Ready 取真实内容、失败组无成员无泄漏、订阅顺序互换）"
                   " + 缓存复用按请求组首次入组再查逻辑配额（不足不得白嫖、恰好足额入组并共享同一活修订句柄、"
                   "重复同组请求不双计、释放 A 后 B 仍可 acquire、最后回收；复用证据取句柄相同与组记账，非解析次数）"
                   " + 待取走/取走两次/空票 + 取消（合并票/Ready 后/单票）"
                   " + 失败结算（validate/Io）+ OwnerThreadOnly 拒绝与 thread-safe 工作线程回调 + "
                   "adopt 对齐与 owner 线程 destroy + 关闭排空（Ready 票据/在途请求/活动批次）+ 读批次正反例与"
                   "结构性 Busy + 热重载旧租约与组预算 + 资源组/trim");
        ReportLine("config (IDAsset P3): 未覆盖项（预留句柄、依赖图等待图、异步内存来源、跨任务硬依赖环、流送）"
                   "按公开头未实现能力处理，不设用例、不记 Skip/Uncovered");

        CaseAsyncCoalescingAndCallbacks();
        CaseAsyncCrossGroupOrdering();
        CaseAsyncCrossGroupHoldAndAttribution();
        CaseAsyncCrossGroupCancel();
        CaseGroupBudgetIsolation();
        CaseAsyncGroupQuotaSplit();
        CaseAsyncCacheReuseGroupQuota();
        CaseAsyncCloseDrain();
        CaseReadBatch();
        CaseReloadGroupsAndTrim();
    }
} // namespace ID::Bench
