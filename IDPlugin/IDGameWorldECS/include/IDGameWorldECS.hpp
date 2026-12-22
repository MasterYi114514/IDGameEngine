#pragma once

#include "IDGameWorldECSCore.hpp"

/**
 *  IDGameWorldECS 的聚合入口：当前只提供本模块的生命周期入口与错误文本查询，游戏世界 ECS 的业务接口
 *  尚未编写。
 *
 *  `init()` 与 `shutdown()` 必须串行调用，不得并发；IDLog 的生命周期必须覆盖本模块的日志使用期。
 *  这里不做全量伞包含：后续业务公开头由需要它们的消费者自行包含，不因"入口头"把全部模块拉进来。
 */
namespace ID::GameWorldECS
{
    /**
     *  @brief 初始化本模块：建立本模块的日志器并置初始化标志
     *  @return 成功或已初始化时返回 true；失败时返回 false，原因见 `last_error()`，可重试
     *  @note 幂等；与 `shutdown()` 必须串行调用，二者不得并发
     *  @note 先调用 `::ID::Log::init()`，再创建本模块的日志器；日志器未就绪时返回 false，
     *        既不置初始化标志，也不关闭共享的 IDLog
     *  @note IDLog 的生命周期必须覆盖本模块的日志使用期：`::ID::Log::shutdown()` 之后不得再调用
     *        本模块的任何日志宏（未定义行为）
     */
    ID_GAMEWORLDECS_API bool init();

    /**
     *  @brief 关闭本模块：销毁本模块自己的日志器句柄并清初始化标志
     *  @return 关闭完成或本就未初始化时返回 true
     *  @note 幂等；与 `init()` 必须串行调用，二者不得并发
     *  @note **不**调用 `::ID::Log::shutdown()`：IDLog 的生命周期属于上层，本模块只销毁自己的句柄
     *        并清空日志器指针
     *  @note 关闭后可再次 `init()` 重新初始化
     */
    ID_GAMEWORLDECS_API bool shutdown() noexcept;

    /**
     *  @brief 查询本模块是否已初始化
     *  @return 已初始化返回 true，否则返回 false
     *  @note 原子读，可在任意线程调用
     */
    ID_GAMEWORLDECS_API bool is_initialized() noexcept;

    /**
     *  @brief 取本线程最近一次失败文本
     *  @return 指向本线程错误文本缓冲的指针；初始为空串，成功调用不会清空它；日志器未就绪时也可用
     *  @note 文本为线程本地：每个线程只看到自己写入的最近一次失败；最多保留 511 字节，超长部分截断
     *  @note 指针在本线程下次写入错误文本或线程退出前有效；调用方不得跨线程保存或释放它
     */
    ID_GAMEWORLDECS_API const char* last_error() noexcept;
} // namespace ID::GameWorldECS
