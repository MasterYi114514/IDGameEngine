#pragma once

#include <utility>

#include "IDLog.hpp"

/**
 *  IDAsset 的模块私有日志封装：日志器声明与全部日志宏（不进公开 include）。
 *
 *  不变量：
 *  1. 整个模块只有一个日志器指针，由 `LifeCycle::OnInit::IDAsset_logger_init()` 写入；
 *     就绪后只读，不传给其它模块。
 *  2. 六个级别宏与断言宏是唯一入口：格式串与参数原样转发，宏体不做格式化、不做级别判断。
 *  3. 取用前判空：日志器未就绪（`init()` 失败或已 `shutdown()`）时静默丢弃该条，
 *     既不影响返回值，也不影响错误文本通道。
 *  4. 格式串仍是调用点的字面量：转换在宏展开处完成，编译期格式检查照旧生效。
 *  5. 热路径不写日志；诊断只落在失败冷路径。
 */
namespace ID::Asset
{
    extern Log::Logger* IDAsset_logger;

    namespace Detail
    {
        template <typename... Args>
        void log_trace(fmt::format_string<Args...> format, Args&&... args)
        {
            if (IDAsset_logger != nullptr) [[likely]]
            {
                IDAsset_logger->trace(format, std::forward<Args>(args)...);
            }
        }

        template <typename... Args>
        void log_debug(fmt::format_string<Args...> format, Args&&... args)
        {
            if (IDAsset_logger != nullptr) [[likely]]
            {
                IDAsset_logger->debug(format, std::forward<Args>(args)...);
            }
        }

        template <typename... Args>
        void log_info(fmt::format_string<Args...> format, Args&&... args)
        {
            if (IDAsset_logger != nullptr) [[likely]]
            {
                IDAsset_logger->info(format, std::forward<Args>(args)...);
            }
        }

        template <typename... Args>
        void log_warn(fmt::format_string<Args...> format, Args&&... args)
        {
            if (IDAsset_logger != nullptr) [[likely]]
            {
                IDAsset_logger->warn(format, std::forward<Args>(args)...);
            }
        }

        template <typename... Args>
        void log_error(fmt::format_string<Args...> format, Args&&... args)
        {
            if (IDAsset_logger != nullptr) [[likely]]
            {
                IDAsset_logger->error(format, std::forward<Args>(args)...);
            }
        }

        template <typename... Args>
        void log_fatal(fmt::format_string<Args...> format, Args&&... args)
        {
            if (IDAsset_logger != nullptr) [[likely]]
            {
                IDAsset_logger->fatal(format, std::forward<Args>(args)...);
            }
        }
    } // namespace Detail
} // namespace ID::Asset

#define IDASSET_LOG_TRACE(...)   ::ID::Asset::Detail::log_trace(__VA_ARGS__)
#define IDASSET_LOG_DEBUG(...)   ::ID::Asset::Detail::log_debug(__VA_ARGS__)
#define IDASSET_LOG_INFO(...)    ::ID::Asset::Detail::log_info(__VA_ARGS__)
#define IDASSET_LOG_WARN(...)    ::ID::Asset::Detail::log_warn(__VA_ARGS__)
#define IDASSET_LOG_ERROR(...)   ::ID::Asset::Detail::log_error(__VA_ARGS__)
#define IDASSET_LOG_FATAL(...)   ::ID::Asset::Detail::log_fatal(__VA_ARGS__)

#ifdef IDASSET_DEBUG
    #define IDASSET_LOG_ASSERT(cond, ...) do { if (!(cond)) { ::ID::Asset::Detail::log_error(__VA_ARGS__); } } while(0)
#else
    #define IDASSET_LOG_ASSERT(cond, ...)
#endif
