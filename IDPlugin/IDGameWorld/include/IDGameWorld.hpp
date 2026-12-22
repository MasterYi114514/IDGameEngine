#pragma once

#include "IDGameWorldCore.hpp"

/**
 *  IDGameWorld 的聚合入口：当前只管理本模块的日志器与生命周期。
 *
 *  游戏世界业务接口（世界、实体、场景一类类型与函数）**尚未编写**，本头此刻只声明四个生命周期入口；
 *  业务公开头落地时按插件方案新增，不在本头做全量伞包含。
 *  `init()` 与 `shutdown()` 必须串行调用，IDLog 的生命周期须覆盖本模块的日志使用期。
 */
namespace ID::GameWorld
{
    /**
     *  @brief 初始化 IDGameWorld
     *  @return 成功或已初始化时返回 true；失败时返回 false，原因见 `last_error()`，可重试
     *  @note 幂等；`init()` 与 `shutdown()` 必须串行调用
     *  @note IDLog 的生命周期必须覆盖本模块的日志使用期：未就绪时失败诊断只走 `last_error()`
     */
    ID_GAMEWORLD_API bool init();

    /**
     *  @brief 关闭 IDGameWorld 并释放本模块自己的资源
     *  @return 关闭完成或本就未初始化时返回 true
     *  @note 幂等；只销毁本模块自己的日志器句柄，**不**调用 `::ID::Log::shutdown()`，IDLog 的生命周期属于上层
     */
    ID_GAMEWORLD_API bool shutdown() noexcept;

    // 查询本模块是否已初始化（原子读）
    ID_GAMEWORLD_API bool is_initialized() noexcept;

    /**
     *  @brief 取本线程最近一次失败文本，日志器未就绪时也可用
     *  @return 初始为空串，最多保留 511 字节；成功不会清空，指针在本线程下次写入或线程退出前有效
     */
    ID_GAMEWORLD_API const char* last_error() noexcept;
} // namespace ID::GameWorld
