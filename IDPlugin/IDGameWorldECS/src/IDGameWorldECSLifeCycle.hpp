#pragma once

#include "Core/Core.hpp"
#include "IDLog.hpp"

/**
 *  IDGameWorldECS 的生命周期钩子（模块私有头，只被本插件的 `src/IDGameWorldECS.cpp` 与
 *  `src/Log/Log.cpp` 包含，不进公开 include）。
 *
 *  每个钩子都由 `ID::GameWorldECS::init()` / `ID::GameWorldECS::shutdown()` 按固定顺序调用，
 *  不依赖静态初始化，也不依赖链接顺序；声明与实现的对应关系写在每个钩子上方，避免出现
 *  "只声明不定义"的接口。
 */
namespace ID::GameWorldECS::LifeCycle
{
    namespace OnInit
    {
        // 头内实现：日志插件必须先于任何模块日志就绪，因此与其它 OnInit 项并列，不散落到业务文件
        ID_FORCEINLINE void IDLog_init() noexcept { ::ID::Log::init(); }

        // 在 Log/Log.cpp 里实现；返回 false 表示日志器未就绪
        bool IDGameWorldECS_logger_init() noexcept;
    } // namespace OnInit

    namespace OnShutdown
    {
        // 在 Log/Log.cpp 里实现：销毁本模块自己的日志器句柄并清空日志器指针。
        // 必须幂等，以便 `shutdown()` 与 `init()` 的失败回滚路径可调用它（无效句柄时只置空指针）；
        // 当前 `init()` 的失败回滚路径不调用它：`IDGameWorldECS_logger_init()` 在 `get_logger`
        // 返回空指针时已自行 `destroy_logger` 并返回 false
        void IDGameWorldECS_logger_shutdown() noexcept;
    } // namespace OnShutdown
} // namespace ID::GameWorldECS::LifeCycle

namespace ID::GameWorldECS::Detail
{
    /**
     *  @brief 写入本线程的错误文本缓冲
     *  @param text 诊断文本，UTF-8；`nullptr` 按空串处理
     *  @note 只做定长字节拷贝（最多 511 字节 + 终止符），不格式化、不取日志器：
     *        日志器未就绪时错误文本通道照常可用
     *  @note 按字节拷贝，不做编码转换
     *  @note 实现见 `src/IDGameWorldECS.cpp`
     */
    void set_error_text(const char* text) noexcept;
} // namespace ID::GameWorldECS::Detail
