#include "IDAsset.hpp"

#include <atomic>
#include <cstddef>

#include "IDAssetLifeCycle.hpp"
#include "Log/Log.hpp"
#include "Runtime/ManagerState.hpp"

/**
 *  IDAsset 的生命周期入口与错误文本通道。
 *
 *  不变量：
 *  1. `g_is_initialized` 是唯一的初始化标志：只在 `init()` 的成功路径置 true、在 `shutdown()` 成功完成时
 *     清 false；查询端只做一次原子读。Draining 期间它保持 true，直到租约释放后 `shutdown()` 重试成功。
 *  2. 错误文本缓冲是线程本地的定长数组（512 字节，最多保留 511 字节）：只做字节拷贝，不格式化、
 *     不取日志器，因此日志器未就绪时诊断通道照常可用；成功路径不清空它。
 *  3. `init()` 的失败回滚逆序进行：日志器初始化失败走只写错误文本的冷路径；管理器初始化失败则先
 *     关闭本模块日志器，保留 manager_initialize 写入的真实失败原因（分配失败或注册表/内置格式注册失败）
 *     并返回 false。两条路径都不调用 `::ID::Log::shutdown()`——IDLog 的生命周期属于上层。
 *  4. `shutdown()` 先请求管理器进入关闭流程：存在外部租约时返回 false（Draining，保持已初始化并拒绝
 *     新加载），租约释放后重试才销毁管理器状态、关闭本模块日志器并清标志。
 */

namespace ID::Asset
{
    namespace
    {
        constexpr std::size_t kErrorTextCapacity = 512;
        std::atomic<bool> g_is_initialized{ false };
        thread_local char g_error_text[kErrorTextCapacity] = {};

        // 日志器未就绪时只写错误文本，不调用日志宏，也不关闭共享的 IDLog。
        ID_NOINLINE ID_COLD bool rollback_init_logger_failed() noexcept
        {
            Detail::set_error_text("ID::Asset::init: 本模块日志器未就绪，初始化已停止");
            return false;
        }

        // 管理器初始化失败：真实原因（分配失败或注册表/内置格式注册失败）已由 manager_initialize
        // 写入错误文本，这里不得覆盖为笼统的状态分配失败。
        ID_NOINLINE ID_COLD bool rollback_init_manager_failed() noexcept
        {
            return false;
        }
    } // namespace

    namespace Detail
    {
        void set_error_text(const char* text) noexcept
        {
            std::size_t length = 0;
            if (text != nullptr)
            {
                while (length + 1 < kErrorTextCapacity && text[length] != '\0')
                {
                    g_error_text[length] = text[length];
                    ++length;
                }
            }
            g_error_text[length] = '\0';
        }
    } // namespace Detail

    bool init()
    {
        if (g_is_initialized.load(std::memory_order_relaxed))
        {
            return true;
        }

        LifeCycle::OnInit::IDLog_init();
        if (!LifeCycle::OnInit::IDAsset_logger_init())
        {
            return rollback_init_logger_failed();
        }

        if (!Detail::manager_initialize())
        {
            LifeCycle::OnShutdown::IDAsset_logger_shutdown();
            return rollback_init_manager_failed();
        }

        g_is_initialized.store(true, std::memory_order_relaxed);

        IDASSET_LOG_INFO("ID::Asset::init: 资产子系统已初始化");

        return true;
    }

    bool shutdown() noexcept
    {
        if (!g_is_initialized.load(std::memory_order_relaxed))
        {
            return true;
        }

        if (!Detail::manager_try_shutdown())
        {
            // Draining：仍有外部租约。保持已初始化状态并拒绝新加载，租约释放后重试
            Detail::set_error_text("ID::Asset::shutdown: 仍有外部租约持有资产，已进入 Draining 并拒绝新加载；释放租约后重试");
            IDASSET_LOG_WARN("ID::Asset::shutdown: 仍有外部租约，已进入 Draining，拒绝新加载");
            return false;
        }

        IDASSET_LOG_INFO("ID::Asset::shutdown: 资产子系统已关闭");

        LifeCycle::OnShutdown::IDAsset_logger_shutdown();
        g_is_initialized.store(false, std::memory_order_relaxed);
        return true;
    }

    bool is_initialized() noexcept
    {
        return g_is_initialized.load(std::memory_order_relaxed);
    }

    const char* last_error() noexcept
    {
        return g_error_text;
    }
} // namespace ID::Asset
