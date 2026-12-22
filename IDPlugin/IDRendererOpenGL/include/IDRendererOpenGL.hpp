#pragma once

#include "IDRendererOpenGLCore.hpp"

/**
 *  IDRendererOpenGL 的聚合入口头：当前只提供本模块的基础配置（日志器与生命周期），
 *  OpenGL 渲染的业务接口尚未编写。
 *
 *  设计约束：
 *  - 本头只包含本插件的 Core 头（版本宏与导出宏），**不做全量伞包含**；后续业务头按概念拆分，
 *    一个头承载一个职责面，需要哪些就单独包含哪些，包含本头不等于拿到全部能力；
 *  - 窗口创建与 OpenGL 上下文由 `IDWindow` 负责，本插件消费 `IDWindow`，不另接 GLFW；
 *  - 上游 `IDLog` / `IDMath` / `IDWindow` 一律 PRIVATE 链接；后续公开头若使用 `IDMath` 的类型，
 *    消费者须自行依赖并包含 `IDMath`。
 */
namespace ID::RendererOpenGL
{
    /**
     *  @brief 初始化 IDRendererOpenGL
     *  @return 成功或已初始化时返回 true；失败返回 false，原因见 `last_error()`，可重试
     *  @note 幂等；与 `shutdown()` 必须串行调用，不得并发
     *  @note IDLog 的生命周期必须覆盖本模块的日志使用期；日志器未就绪时不置初始化标志
     */
    ID_RENDEREROPENGL_API bool init();

    /**
     *  @brief 关闭 IDRendererOpenGL 并释放本模块资源
     *  @return 关闭完成或本就未初始化时返回 true
     *  @note 幂等；与 `init()` 必须串行调用，不得并发
     *  @note 只销毁本模块自己的日志器句柄，**不**调用 `::ID::Log::shutdown()`：IDLog 的生命周期属于上层
     */
    ID_RENDEREROPENGL_API bool shutdown() noexcept;

    /**
     *  @brief 查询本模块是否已初始化
     *  @return 已初始化返回 true，否则返回 false
     *  @note 原子读；可在其它线程观察，但不构成与 `init()` / `shutdown()` 的同步手段
     */
    ID_RENDEREROPENGL_API bool is_initialized() noexcept;

    /**
     *  @brief 取本线程最近一次失败文本
     *  @return 初始为空串，最多保留 511 字节；成功不会清空；指针在本线程下次写入或线程退出前有效
     *  @note 线程本地：每个线程各持一份，读到的是调用线程自己的最近一次失败
     *  @note 只做定长字节拷贝，不格式化、不取日志器：日志器未就绪时也可用
     */
    ID_RENDEREROPENGL_API const char* last_error() noexcept;
} // namespace ID::RendererOpenGL
