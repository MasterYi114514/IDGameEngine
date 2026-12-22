#include "IDGameWorld.hpp"

#include <atomic>
#include <cstddef>

#include "IDGameWorldLifeCycle.hpp"
#include "Log/Log.hpp"

/**
 *  IDGameWorld 的生命周期入口与错误文本通道：当前只管理本模块的日志器。
 *
 *  不变量：
 *  1. `g_is_initialized` 是唯一的初始化标志，只由 `init()` / `shutdown()` 串行改写；
 *  2. `g_error_text` 是本线程的诊断缓冲（最多 511 字节文本 + 结尾 NUL），只做定长字节拷贝，
 *     不格式化、不取日志器，因此日志器未就绪时失败诊断照常可读；
 *  3. 日志器初始化失败走 `ID_NOINLINE ID_COLD` 冷路径：只写错误文本并返回 `false`，
 *     不调用日志宏，也不关闭共享的 IDLog；
 *  4. 游戏世界业务实现尚未编写，本翻译单元不读取渲染依赖组派生的编译宏。
 */
namespace ID::GameWorld
{
    namespace
    {
        constexpr std::size_t kErrorTextCapacity = 512;
        std::atomic<bool> g_is_initialized{ false };
        thread_local char g_error_text[kErrorTextCapacity] = {};

        // 日志器未就绪时只写错误文本，不调用日志宏，也不关闭共享的 IDLog。
        ID_NOINLINE ID_COLD bool rollback_init_logger_failed() noexcept
        {
            Detail::set_error_text("ID::GameWorld::init: 本模块日志器未就绪，初始化已停止");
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
        if (!LifeCycle::OnInit::IDGameWorld_logger_init())
        {
            return rollback_init_logger_failed();
        }

        // 其它需初始化的资源

        g_is_initialized.store(true, std::memory_order_relaxed);

        IDGAMEWORLD_LOG_INFO("ID::GameWorld::init: 游戏世界子系统已初始化");

        return true;
    }

    bool shutdown() noexcept
    {
        if (!g_is_initialized.load(std::memory_order_relaxed))
        {
            return true;
        }

        // 其它需销毁的资源

        LifeCycle::OnShutdown::IDGameWorld_logger_shutdown();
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
} // namespace ID::GameWorld
