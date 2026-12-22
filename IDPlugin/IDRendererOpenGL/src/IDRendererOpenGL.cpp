#include "IDRendererOpenGL.hpp"

#include <atomic>
#include <cstddef>

#include "IDRendererOpenGLLifeCycle.hpp"
#include "Log/Log.hpp"

/**
 *  IDRendererOpenGL 的基础配置实现：本模块的初始化/关闭顺序与错误文本通道。
 *
 *  不变量：
 *  1. 模块状态只有两份：`g_is_initialized`（原子标志，可跨线程读）与线程本地的错误文本缓冲。
 *  2. `init()` 顺序固定：已初始化快速返回 → `IDLog_init()` → `IDRendererOpenGL_logger_init()`
 *     → 其它资源初始化 → 置已初始化标志 → 成功 `INFO`；日志器未就绪时经冷路径回滚，
 *     不置标志，也不关闭共享的 IDLog。
 *  3. `shutdown()` 只销毁本模块自己的日志器句柄，不调用 `::ID::Log::shutdown()`。
 *  4. 错误文本只做定长字节拷贝，不格式化、不取日志器，因此日志器未就绪时诊断照常可用；
 *     成功路径不清空该文本。
 *
 *  当前只落地基础配置：OpenGL 渲染的业务实现尚未编写。
 */
namespace ID::RendererOpenGL
{
    namespace
    {
        constexpr std::size_t kErrorTextCapacity = 512;
        std::atomic<bool> g_is_initialized{ false };
        thread_local char g_error_text[kErrorTextCapacity] = {};

        // 日志器未就绪时只写错误文本，不调用日志宏，也不关闭共享的 IDLog。
        ID_NOINLINE ID_COLD bool rollback_init_logger_failed() noexcept
        {
            Detail::set_error_text("ID::RendererOpenGL::init: 本模块日志器未就绪，初始化已停止");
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
        if (!LifeCycle::OnInit::IDRendererOpenGL_logger_init())
        {
            return rollback_init_logger_failed();
        }

        // 其它需初始化的资源

        g_is_initialized.store(true, std::memory_order_relaxed);

        IDRENDEREROPENGL_LOG_INFO("ID::RendererOpenGL::init: OpenGL 渲染子系统已初始化");

        return true;
    }

    bool shutdown() noexcept
    {
        if (!g_is_initialized.load(std::memory_order_relaxed))
        {
            return true;
        }

        // 其它需销毁的资源

        LifeCycle::OnShutdown::IDRendererOpenGL_logger_shutdown();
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
} // namespace ID::RendererOpenGL
