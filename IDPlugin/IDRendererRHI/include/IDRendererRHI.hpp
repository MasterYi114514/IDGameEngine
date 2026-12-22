#pragma once

#include "IDRendererRHICore.hpp"

/**
 *  IDRendererRHI 的聚合入口头：公开面由本插件的生命周期入口与失败诊断通道组成。
 *
 *  RHI 渲染业务接口尚未编写，不在本头声明。本头不做全量伞包含：后续业务公开头按概念拆出并各自自包含，
 *  需要时再逐个包含；包含本头不等于拿到全部能力。本头只包含导出宏与版本宏头 `IDRendererRHICore.hpp`，
 *  因此包含它不需要任何上游插件的 include 路径。
 *
 *  线程与生命周期前提：
 *  - `init()` 与 `shutdown()` 必须串行调用，不得并发；
 *  - IDLog 的生命周期必须覆盖本模块的日志使用期：本模块只创建与销毁自己的日志器句柄，
 *    不调用 `ID::Log::shutdown()`；
 *  - `is_initialized()` 是原子读，`last_error()` 按线程各自一份，两者可在任意线程观察。
 *
 *  命名与命名空间：公开类型与函数统一放在顶层命名空间 `ID::RendererRHI`（插件短名去掉 `ID` 前缀），
 *  细分命名空间仍位于该命名空间内部。
 */
namespace ID::RendererRHI
{
    /**
     *  @brief 初始化 IDRendererRHI
     *  @return 已初始化或初始化成功时返回 true；失败返回 false，原因见 `last_error()`，可重试
     *  @note 幂等：已初始化时不重复初始化，也不会清空 `last_error()`
     *  @note 与 `shutdown()` 必须串行调用；IDLog 的生命周期必须覆盖本模块的日志使用期
     *  @note 失败时不置初始化标志、不产生业务日志，也不关闭共享的 IDLog
     */
    ID_RENDERERRHI_API bool init();

    /**
     *  @brief 关闭 IDRendererRHI 并释放本模块自己的资源
     *  @return 关闭完成或本就未初始化时返回 true
     *  @note 幂等：未初始化时为无操作；返回后可再次 `init()`
     *  @note 不调用 `::ID::Log::shutdown()`：IDLog 的生命周期属于上层，本模块只销毁自己的日志器句柄
     *  @note 与 `init()` 必须串行调用
     */
    ID_RENDERERRHI_API bool shutdown() noexcept;

    /**
     *  @brief 查询本模块是否已初始化
     *  @return 已初始化返回 true，否则 false
     *  @note 原子读，可在任意线程观察；不授予生命周期持有权
     */
    ID_RENDERERRHI_API bool is_initialized() noexcept;

    /**
     *  @brief 取本线程最近一次失败文本，日志器未就绪时也可用
     *  @return 非 `nullptr`；初始为空串，最多保留 511 字节（超长文本被截断），成功不清空
     *  @note 每线程一份：指针在本线程下次写入或线程退出前有效，调用方不得跨线程保存或代为释放
     */
    ID_RENDERERRHI_API const char* last_error() noexcept;
} // namespace ID::RendererRHI
