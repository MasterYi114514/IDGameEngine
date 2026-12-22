#pragma once

#include "IDPhysicsCore.hpp"
#include "IDPhysics/RigidBody/RigidBodyManager.hpp"

/**
 *  IDPhysics 的聚合入口：刚体管理器及碰撞体数据类型不依赖日志器初始化。
 *  `init()` 与 `shutdown()` 必须串行调用，IDLog 的生命周期须覆盖本模块的日志使用期。
 */
namespace ID::Physics
{
    /**
     *  @brief 初始化 IDPhysics
     *  @return 成功或已初始化时返回 true；失败时返回 false，原因见 `last_error()`，可重试
     */
    ID_PHYSICS_API bool init();

    /**
     *  @brief 关闭 IDPhysics 并释放资源
     *  @return 关闭完成或本就未初始化时返回 true
     */
    ID_PHYSICS_API bool shutdown() noexcept;

    // 查询本模块是否已初始化
    ID_PHYSICS_API bool is_initialized() noexcept;

    /**
     *  @brief 取本线程最近一次失败文本，日志器未就绪时也可用
     *  @return 初始为空串，最多保留 511 字节；成功不会清空，指针在本线程下次写入或退出前有效
     */
    ID_PHYSICS_API const char* last_error() noexcept;
} // namespace ID::Physics
