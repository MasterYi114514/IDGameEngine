#pragma once

#include "Core/Core.hpp"
#include "IDLog.hpp"

/**
 *  IDRendererOpenGL 的生命周期钩子（模块私有头，只被 `src/IDRendererOpenGL.cpp` 与
 *  `src/Log/Log.cpp` 包含，不进公开 include）。
 *
 *  每个钩子都由 `ID::RendererOpenGL::init()` / `ID::RendererOpenGL::shutdown()` 按固定顺序调用，
 *  不依赖静态初始化；声明与实现的对应关系写在每个钩子上方，避免出现"只声明不定义"的接口。
 */
namespace ID::RendererOpenGL::LifeCycle
{
    namespace OnInit
    {
        ID_FORCEINLINE void IDLog_init() noexcept { ::ID::Log::init(); }

        // 在 Log/Log.cpp 里实现；返回 false 表示日志器未就绪
        bool IDRendererOpenGL_logger_init() noexcept;
    } // namespace OnInit

    namespace OnShutdown
    {
        // 在 Log/Log.cpp 里实现：销毁本模块自己的日志器句柄并清空日志器指针。
        // 必须幂等，以便 `shutdown()` 与 `init()` 的失败回滚路径可调用它；当前的 `init()` 失败回滚
        // 由 `IDRendererOpenGL_logger_init()` 在取不到指针时自行销毁句柄，不调用本钩子
        void IDRendererOpenGL_logger_shutdown() noexcept;
    } // namespace OnShutdown
} // namespace ID::RendererOpenGL::LifeCycle

namespace ID::RendererOpenGL::Detail
{
    /**
     *  @brief 写入本线程的错误文本缓冲
     *  @param text 诊断文本；`nullptr` 按空串处理
     *  @note 只做定长字节拷贝，不格式化、不取日志器：日志器未就绪时错误文本通道照常可用
     *  @note 实现见 `src/IDRendererOpenGL.cpp`
     */
    void set_error_text(const char* text) noexcept;
} // namespace ID::RendererOpenGL::Detail
