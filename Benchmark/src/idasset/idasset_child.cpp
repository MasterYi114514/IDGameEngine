#include "benchmark_idasset.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <utility>

#include "IDAsset.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Types/Blob.hpp"
#include "idasset/idasset_test_support.hpp"

/**
 *  IDAsset 耗尽/代数类用例的子进程入口（`--idasset-child=<case>`）。
 *
 *  为什么隔离进程：容量耗尽与代数退役会改变本模块装载期的代数下界（跨 `shutdown`/`init` 保留），
 *  且配置上限只在本会话有效；在独立子进程中执行这些场景可保证它们不影响主进程的其它用例与性能样本，
 *  同时以"真实子进程退出码 + 落盘捕获内容"判定，而不是假定同进程状态一定被清理干净。
 *
 *  契约约束：本入口不打开 Benchmark 会话、不写官方报告；只通过 IDAsset 公开接口取证，
 *  不使用任何私有状态或测试后门（容量与代数上限来自公开 `ManagerConfig`）。
 */

namespace
{
    using ID::Asset::AssetError;
    using ID::Asset::AssetHandle;
    using ID::Asset::AssetLease;
    using ID::Asset::AssetManager;
    using ID::Asset::Blob;
    using ID::Asset::ManagerConfig;

    int g_child_pass = 0;
    int g_child_fail = 0;

    void ChildCheck(bool ok, const char* name) noexcept
    {
        if (ok)
        {
            ++g_child_pass;
            std::fprintf(stdout, "PASS %s\n", name);
        }
        else
        {
            ++g_child_fail;
            std::fprintf(stdout, "FAIL %s\n", name);
        }
    }

    // init 失败时把 ID::Asset::last_error 文本写进失败捕获（只在失败路径输出，不污染正常行）
    void ChildCheckInitFailure(const char* name) noexcept
    {
        ++g_child_fail;
        const std::string detail = ID::Bench::IdAssetTest::with_last_error("init() 返回 false");
        std::fprintf(stdout, "FAIL %s (%s)\n", name, detail.c_str());
    }

    template <typename T>
    void ChildCheckError(const ID::Asset::Result<T>& result, AssetError expected, const char* name) noexcept
    {
        const bool ok = !result && result.error() == expected;
        if (ok)
        {
            ++g_child_pass;
            std::fprintf(stdout, "PASS %s\n", name);
        }
        else
        {
            ++g_child_fail;
            std::fprintf(stdout, "FAIL %s (actual=%s expected=%s)\n", name,
                         ID::Asset::asset_error_name(result.error()),
                         ID::Asset::asset_error_name(expected));
        }
    }

    struct LoadedOne
    {
        AssetHandle     handle{};
        AssetError      error   = AssetError::None;
        bool            ok      = false;
    };

    // 加载单字节 Blob 并释放返回的初始租约（槽仍存活、可由 handle 再 acquire/unload）
    LoadedOne LoadOneAndRelease(std::byte value) noexcept
    {
        LoadedOne out{};
        const std::byte payload[] = { value };
        auto loaded = AssetManager::instance().load_memory<Blob>(std::span<const std::byte>(payload, 1));
        if (!loaded)
        {
            out.error = loaded.error();
            return out;
        }

        AssetLease<Blob> lease = std::move(loaded).value();
        out.handle = lease.handle();
        lease.reset();
        out.ok = true;
        return out;
    }

    int FinishChild(const char* case_name) noexcept
    {
        std::fprintf(stdout, "RESULT %s pass=%d fail=%d\n", case_name, g_child_pass, g_child_fail);
        std::fflush(stdout);
        return (g_child_fail == 0) ? 0 : 1;
    }

    int RunSlotsCapacity() noexcept
    {
        if (!ID::Asset::init())
        {
            ChildCheckInitFailure("slots.init");
            return FinishChild("slots_capacity");
        }

        AssetManager& assets = AssetManager::instance();
        ManagerConfig config{};
        config.max_slots_per_type = 2;
        ChildCheck(static_cast<bool>(assets.configure(config)), "slots.configure.max_slots_2");
        ChildCheck(static_cast<bool>(assets.start()), "slots.start");

        const LoadedOne first = LoadOneAndRelease(std::byte{ 0x11 });
        const LoadedOne second = LoadOneAndRelease(std::byte{ 0x22 });
        ChildCheck(first.ok && second.ok, "slots.first_two_loaded");
        if (!first.ok || !second.ok)
        {
            (void)ID::Asset::shutdown();
            return FinishChild("slots_capacity");
        }

        const std::byte third_payload[] = { std::byte{ 0x33 } };
        auto third = assets.load_memory<Blob>(std::span<const std::byte>(third_payload, 1));
        ChildCheckError(third, AssetError::CapacityExceeded, "slots.third_capacity_exceeded");

        ChildCheck(assets.contains(first.handle) && assets.is_ready(second.handle), "slots.contains_both_live");

        ChildCheck(static_cast<bool>(assets.unload(first.handle)), "slots.unload_first");
        ChildCheck(!assets.contains(first.handle), "slots.first_stale_after_unload");

        const LoadedOne reused = LoadOneAndRelease(std::byte{ 0x44 });
        ChildCheck(reused.ok, "slots.load_after_unload_ok");
        if (reused.ok)
        {
            ChildCheck(ID::Asset::slot_of(reused.handle) == ID::Asset::slot_of(first.handle),
                       "slots.free_slot_reused");
            ChildCheck(ID::Asset::generation_of(reused.handle) == ID::Asset::generation_of(first.handle) + 1u,
                       "slots.reused_slot_generation_advanced");
            ChildCheck(static_cast<bool>(assets.unload(reused.handle)), "slots.unload_reused");
        }

        ChildCheck(static_cast<bool>(assets.unload(second.handle)), "slots.unload_second");
        ChildCheck(static_cast<bool>(assets.clear()), "slots.clear_after_unload");

        ChildCheck(ID::Asset::shutdown(), "slots.shutdown");
        return FinishChild("slots_capacity");
    }

    int RunGenerationRetire() noexcept
    {
        if (!ID::Asset::init())
        {
            ChildCheckInitFailure("retire.init");
            return FinishChild("generation_retire");
        }

        AssetManager& assets = AssetManager::instance();
        ManagerConfig config{};
        config.max_slots_per_type = 2;
        config.max_generation = 2;
        ChildCheck(static_cast<bool>(assets.configure(config)), "retire.configure");
        ChildCheck(static_cast<bool>(assets.start()), "retire.start");

        // 槽 0：代数 1 → 卸载推进到 2 → 再分配代数 2 → 卸载时达到上限并永久退役
        const LoadedOne first = LoadOneAndRelease(std::byte{ 0x51 });
        ChildCheck(first.ok && ID::Asset::generation_of(first.handle) == 1u, "retire.slot0_gen1");
        if (!first.ok)
        {
            (void)ID::Asset::shutdown();
            return FinishChild("generation_retire");
        }
        const std::uint32_t slot0 = ID::Asset::slot_of(first.handle);
        ChildCheck(static_cast<bool>(assets.unload(first.handle)), "retire.slot0_unload_gen1");

        const LoadedOne second = LoadOneAndRelease(std::byte{ 0x52 });
        ChildCheck(second.ok && ID::Asset::slot_of(second.handle) == slot0
                       && ID::Asset::generation_of(second.handle) == 2u,
                   "retire.slot0_gen2_reused");
        if (!second.ok)
        {
            (void)ID::Asset::shutdown();
            return FinishChild("generation_retire");
        }
        ChildCheck(static_cast<bool>(assets.unload(second.handle)), "retire.slot0_retired_on_unload");
        ChildCheck(!assets.contains(first.handle) && !assets.contains(second.handle),
                   "retire.slot0_handles_stale");
        ChildCheckError(assets.acquire<Blob>(second.handle), AssetError::InvalidHandle,
                        "retire.slot0_acquire_invalid_handle");

        // 新槽（槽 1）从本会话下界开始：代数 1 → 2，再卸载退役
        const LoadedOne third = LoadOneAndRelease(std::byte{ 0x53 });
        ChildCheck(third.ok && ID::Asset::slot_of(third.handle) != slot0
                       && ID::Asset::generation_of(third.handle) == 1u,
                   "retire.slot1_gen1");
        if (third.ok)
        {
            const std::uint32_t slot1 = ID::Asset::slot_of(third.handle);
            ChildCheck(static_cast<bool>(assets.unload(third.handle)), "retire.slot1_unload_gen1");
            const LoadedOne fourth = LoadOneAndRelease(std::byte{ 0x54 });
            ChildCheck(fourth.ok && ID::Asset::slot_of(fourth.handle) == slot1
                           && ID::Asset::generation_of(fourth.handle) == 2u,
                       "retire.slot1_gen2_reused");
            if (fourth.ok)
            {
                ChildCheck(static_cast<bool>(assets.unload(fourth.handle)), "retire.slot1_retired_on_unload");
            }
            else
            {
                ChildCheck(!fourth.ok && fourth.error == AssetError::CapacityExceeded,
                           "retire.slot1_reload_capacity_exceeded");
            }
        }

        // 两个槽都已退役：容量计数包含退役槽，下一次加载必须 CapacityExceeded，绝不回绕复用
        const LoadedOne fifth = LoadOneAndRelease(std::byte{ 0x55 });
        ChildCheck(!fifth.ok && fifth.error == AssetError::CapacityExceeded,
                   "retire.all_slots_retired_capacity_exceeded");

        ChildCheck(ID::Asset::shutdown(), "retire.shutdown");
        return FinishChild("generation_retire");
    }

    int RunGenerationRestart() noexcept
    {
        if (!ID::Asset::init())
        {
            ChildCheckInitFailure("restart.init1");
            return FinishChild("generation_restart");
        }

        AssetManager& assets = AssetManager::instance();
        ManagerConfig first_config{};
        first_config.max_slots_per_type = 4;
        first_config.max_generation = 3;
        ChildCheck(static_cast<bool>(assets.configure(first_config)), "restart.configure.session1");
        ChildCheck(static_cast<bool>(assets.start()), "restart.start.session1");

        const LoadedOne first = LoadOneAndRelease(std::byte{ 0x61 });
        ChildCheck(first.ok && ID::Asset::generation_of(first.handle) == 1u, "restart.session1_gen1");
        ChildCheck(ID::Asset::shutdown(), "restart.shutdown.session1");
        if (!first.ok)
        {
            return FinishChild("generation_restart");
        }

        // 会话 2：下界 = 已发出最大值 + 1 = 2；旧句柄不得命中新会话槽位
        if (!ID::Asset::init())
        {
            ChildCheckInitFailure("restart.init2");
            return FinishChild("generation_restart");
        }
        ChildCheck(true, "restart.init2");
        const LoadedOne second = LoadOneAndRelease(std::byte{ 0x62 });
        ChildCheck(second.ok && ID::Asset::generation_of(second.handle) == 2u, "restart.session2_gen2");
        ChildCheck(!assets.contains(first.handle), "restart.old_handle_contains_false");
        ChildCheckError(assets.acquire<Blob>(first.handle), AssetError::InvalidHandle,
                        "restart.old_handle_acquire_invalid");
        ChildCheckError(assets.unload(first.handle), AssetError::InvalidHandle,
                        "restart.old_handle_unload_invalid");
        if (second.ok)
        {
            ChildCheck(static_cast<bool>(assets.unload(second.handle)), "restart.session2_unload");
            const LoadedOne third = LoadOneAndRelease(std::byte{ 0x63 });
            ChildCheck(third.ok && ID::Asset::generation_of(third.handle) == 3u, "restart.session2_gen3");
            if (third.ok)
            {
                ChildCheck(static_cast<bool>(assets.unload(third.handle)), "restart.session2_unload_gen3");
            }
        }
        ChildCheck(ID::Asset::shutdown(), "restart.shutdown.session2");

        // 会话 3：下界 4 高于配置上限 3 → 拒绝发号（逐个候选退役）并报告 CapacityExceeded，不回绕
        if (!ID::Asset::init())
        {
            ChildCheckInitFailure("restart.init3");
            return FinishChild("generation_restart");
        }
        ChildCheck(true, "restart.init3");
        ManagerConfig limited{};
        limited.max_slots_per_type = 4;
        limited.max_generation = 3;
        ChildCheck(static_cast<bool>(assets.configure(limited)), "restart.configure.session3_limit3");
        const LoadedOne refused = LoadOneAndRelease(std::byte{ 0x64 });
        ChildCheck(!refused.ok && refused.error == AssetError::CapacityExceeded,
                   "restart.floor_above_limit_refused");
        ChildCheck(ID::Asset::shutdown(), "restart.shutdown.session3");

        // 会话 4：把上限提升到新下界 4 后可恢复发号，代数继续单调（不是回绕到小值）
        if (!ID::Asset::init())
        {
            ChildCheckInitFailure("restart.init4");
            return FinishChild("generation_restart");
        }
        ChildCheck(true, "restart.init4");
        ManagerConfig raised{};
        raised.max_slots_per_type = 4;
        raised.max_generation = 4;
        ChildCheck(static_cast<bool>(assets.configure(raised)), "restart.configure.session4_limit4");
        const LoadedOne recovered = LoadOneAndRelease(std::byte{ 0x65 });
        ChildCheck(recovered.ok && ID::Asset::generation_of(recovered.handle) == 4u, "restart.session4_gen4");
        if (recovered.ok)
        {
            ChildCheck(!assets.contains(second.handle) && !assets.contains(first.handle),
                       "restart.old_handles_stale_after_recovery");
            ChildCheck(static_cast<bool>(assets.unload(recovered.handle)), "restart.session4_unload");
        }
        ChildCheck(ID::Asset::shutdown(), "restart.shutdown.session4");
        return FinishChild("generation_restart");
    }
} // namespace

namespace ID::Bench
{
    int RunIdAssetChildCase(const char* case_name) noexcept
    {
        if (case_name == nullptr)
        {
            return 2;
        }
        if (std::strcmp(case_name, "slots_capacity") == 0)
        {
            return RunSlotsCapacity();
        }
        if (std::strcmp(case_name, "generation_retire") == 0)
        {
            return RunGenerationRetire();
        }
        if (std::strcmp(case_name, "generation_restart") == 0)
        {
            return RunGenerationRestart();
        }
        std::fprintf(stdout, "UNKNOWN_CASE %s\n", case_name);
        std::fflush(stdout);
        return 2;
    }
} // namespace ID::Bench
