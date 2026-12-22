#include "IDRendererRHI.hpp"

#include <atomic>
#include <cstddef>

#include "IDRendererRHILifeCycle.hpp"
#include "Log/Log.hpp"

/**
 *  IDRendererRHI 的生命周期入口实现：初始化与关闭顺序、错误文本通道、日志器就绪失败回滚。
 *
 *  不变量：
 *  1. `g_is_initialized` 是唯一的初始化状态，按 `relaxed` 读写；
 *  2. `g_error_text` 每线程一份、定长 512 字节，写入只做定长字节拷贝，不格式化、不取日志器，
 *     因此日志器未就绪时错误文本通道照常可用；成功路径不清空该文本；
 *  3. `init()` 顺序固定：已初始化快速返回 → `IDLog_init()` → 本模块日志器初始化 → 其它资源
 *     → 置标志 → 成功 `INFO`；本模块日志器初始化失败时只写错误文本并返回 `false`，不调用日志宏，
 *     也不关闭共享的 `IDLog`；
 *  4. `shutdown()` 只销毁本模块自己的日志器句柄，不调用 `::ID::Log::shutdown()`。
 */
namespace ID::RendererRHI
{
    namespace
    {
        constexpr std::size_t kErrorTextCapacity = 512;
        std::atomic<bool> g_is_initialized{ false };
        thread_local char g_error_text[kErrorTextCapacity] = {};

        // 日志器未就绪时只写错误文本，不调用日志宏，也不关闭共享的 IDLog。
        ID_NOINLINE ID_COLD bool rollback_init_logger_failed() noexcept
        {
            Detail::set_error_text("ID::RendererRHI::init: 本模块日志器未就绪，初始化已停止");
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
        if (!LifeCycle::OnInit::IDRendererRHI_logger_init())
        {
            return rollback_init_logger_failed();
        }

        // 其它需初始化的资源

        g_is_initialized.store(true, std::memory_order_relaxed);

        IDRENDERERRHI_LOG_INFO("ID::RendererRHI::init: RHI 渲染子系统已初始化");

        return true;
    }

    bool shutdown() noexcept
    {
        if (!g_is_initialized.load(std::memory_order_relaxed))
        {
            return true;
        }

        // 其它需销毁的资源

        LifeCycle::OnShutdown::IDRendererRHI_logger_shutdown();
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
} // namespace ID::RendererRHI
