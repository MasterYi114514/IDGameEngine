#include "IDPhysics.hpp"

#include <atomic>
#include <cstddef>

#include "IDPhysicsLifeCycle.hpp"
#include "Log/Log.hpp"

namespace ID::Physics
{
    namespace
    {
        constexpr std::size_t kErrorTextCapacity = 512;
        std::atomic<bool> g_is_initialized{ false };
        thread_local char g_error_text[kErrorTextCapacity] = {};

        // 日志器未就绪时只写错误文本，不调用日志宏，也不关闭共享的 IDLog。
        ID_NOINLINE ID_COLD bool rollback_init_logger_failed() noexcept
        {
            Detail::set_error_text("ID::Physics::init: 本模块日志器未就绪，初始化已停止");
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
        if (!LifeCycle::OnInit::IDPhysics_logger_init())
        {
            return rollback_init_logger_failed();
        }

        // 其它需初始化的资源

        g_is_initialized.store(true, std::memory_order_relaxed);

        IDPHYSICS_LOG_INFO("ID::Physics::init: 物理子系统已初始化");

        return true;
    }

    bool shutdown() noexcept
    {
        if (!g_is_initialized.load(std::memory_order_relaxed))
        {
            return true;
        }

        // 其它需销毁的资源

        LifeCycle::OnShutdown::IDPhysics_logger_shutdown();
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
} // namespace ID::Physics
