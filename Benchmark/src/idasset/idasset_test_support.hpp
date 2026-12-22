#pragma once

#include <string>
#include <string_view>

#include "IDAsset.hpp"
#include "benchmark_support.hpp"

/**
 *  IDAsset 测试域的私有辅助：在 stdout 重定向窗口内调用会写 IDLog 终端日志的生命周期入口，
 *  避免日志行污染控制台与官方报告的一致性（窗口内不产生本测试设施输出）。
 *
 *  依据：`ID::Asset::init()` 与 Draining 中的 `shutdown()` 会经本模块 IDLog 日志器写 INFO/WARN；
 *  `StdoutRedirect` 非 Windows 分支尚未实现，`Begin` 返回 false 时调用方按"环境不适用"记 Skip。
 */

namespace ID::Bench::IdAssetTest
{
    /**
     *  @brief 给失败明细附加本线程最近一次 `ID::Asset::last_error()` 文本，便于定位 init/前置失败原因
     *  @param prefix 失败说明前缀
     *  @return 形如 `<prefix>；ID::Asset::last_error="<text>"` 的文本
     *  @note 只用于失败路径（`Check(false, ...)` 或失败时的明细）；不得用于正常 PASS 明细或报告头，
     *        以免上一处失败的残留文本污染正常报告
     */
    inline std::string with_last_error(std::string_view prefix) noexcept
    {
        const char* const text = ID::Asset::last_error();
        std::string out(prefix);
        out += "；ID::Asset::last_error=\"";
        if (text != nullptr)
        {
            out += text;
        }
        out += "\"";
        return out;
    }

    inline bool quiet_init(bool& out_result) noexcept
    {
        const std::string capture_path = ID::Bench::TempPath("idasset-quiet-init.log");
        ID::Bench::StdoutRedirect redirect;
        if (!redirect.Begin(capture_path.c_str()))
        {
            return false;
        }
        out_result = ID::Asset::init();
        redirect.End();
        return true;
    }

    inline bool quiet_shutdown(bool& out_result) noexcept
    {
        const std::string capture_path = ID::Bench::TempPath("idasset-quiet-shutdown.log");
        ID::Bench::StdoutRedirect redirect;
        if (!redirect.Begin(capture_path.c_str()))
        {
            return false;
        }
        out_result = ID::Asset::shutdown();
        redirect.End();
        return true;
    }

    /**
     *  @brief 建立干净会话：先结束残留会话（若有，忽略其返回值），再静默 init
     *  @param out_redirected 接收重定向是否可用
     *  @return 重定向可用且 init() 返回 true 时返回 true
     */
    inline bool begin_session(bool& out_redirected) noexcept
    {
        bool ignored = false;
        (void)quiet_shutdown(ignored);
        bool result = false;
        out_redirected = quiet_init(result);
        return out_redirected && result;
    }

    /**
     *  @brief 结束会话（静默 shutdown）
     *  @param out_redirected 接收重定向是否可用
     *  @return 重定向可用且 shutdown() 返回 true 时返回 true（false 表示未关闭或仍有外部租约）
     */
    inline bool end_session(bool& out_redirected) noexcept
    {
        bool result = false;
        out_redirected = quiet_shutdown(result);
        return out_redirected && result;
    }
} // namespace ID::Bench::IdAssetTest
