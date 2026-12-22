#include "IDGameWorldECS.hpp"

#include <atomic>
#include <cstddef>

#include "IDGameWorldECSLifeCycle.hpp"
#include "Log/Log.hpp"

/**
 *  IDGameWorldECS 的生命周期实现：初始化状态、线程本地错误文本通道与四个公开生命周期入口。
 *
 *  不变量：
 *  1. `g_is_initialized` 是唯一的初始化状态，仅由 `init()` / `shutdown()` 按串行前提写入，
 *     `is_initialized()` 只读；内存序统一 relaxed（单写者 + 只读查询，不发布其它数据）。
 *  2. 错误文本通道线程本地、定长 512 字节（最多 511 字节正文 + 终止符），只做字节拷贝：
 *     不格式化、不取日志器，因此日志器未就绪时失败诊断照常可用；成功路径不清空它。
 *  3. 日志器未就绪的失败回滚只写错误文本并返回 false，不调用日志宏，也不关闭共享的 IDLog。
 *  4. `shutdown()` 只销毁本模块自己的日志器句柄，不调用 `::ID::Log::shutdown()`。
 */
namespace ID::GameWorldECS
{
    namespace
    {
        constexpr std::size_t kErrorTextCapacity = 512;
        std::atomic<bool> g_is_initialized{ false };
        thread_local char g_error_text[kErrorTextCapacity] = {};

        // 日志器未就绪时只写错误文本，不调用日志宏，也不关闭共享的 IDLog。
        ID_NOINLINE ID_COLD bool rollback_init_logger_failed() noexcept
        {
            Detail::set_error_text("ID::GameWorldECS::init: 本模块日志器未就绪，初始化已停止");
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
        if (!LifeCycle::OnInit::IDGameWorldECS_logger_init())
        {
            return rollback_init_logger_failed();
        }

        // 其它需初始化的资源（游戏世界 ECS 业务尚未编写，当前无）

        g_is_initialized.store(true, std::memory_order_relaxed);

        IDGAMEWORLDECS_LOG_INFO("ID::GameWorldECS::init: 游戏世界 ECS 子系统已初始化");

        return true;
    }

    bool shutdown() noexcept
    {
        if (!g_is_initialized.load(std::memory_order_relaxed))
        {
            return true;
        }

        // 其它需销毁的资源（游戏世界 ECS 业务尚未编写，当前无）

        LifeCycle::OnShutdown::IDGameWorldECS_logger_shutdown();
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
} // namespace ID::GameWorldECS
