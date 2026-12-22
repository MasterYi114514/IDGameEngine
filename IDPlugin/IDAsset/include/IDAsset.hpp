#pragma once

#include "IDAssetCore.hpp"

/**
 *  IDAsset 的聚合入口：本模块的生命周期入口与失败诊断通道。
 *
 *  资产能力（AssetManager、句柄、租约与 Blob/Text 等）按概念拆分为独立公开头
 *  （`IDAsset/Core/…`、`IDAsset/Runtime/…`、`IDAsset/Types/…`），本文件只保留聚合入口职责，
 *  不做全量伞包含；消费者按需包含对应公开头。
 *
 *  `init()` 与 `shutdown()` 必须串行调用，IDLog 的生命周期必须覆盖本模块的日志使用期；
 *  两个入口都不调用 `::ID::Log::shutdown()`——IDLog 的生命周期属于上层。
 *
 *  关停语义：存在外部租约时 `shutdown()` 返回 false 并进入 Draining——此时 `is_initialized()`
 *  仍为 true、新的加载与持有被拒绝（`Busy`）；租约全部释放后重试 `shutdown()` 才完成关闭。
 */
namespace ID::Asset
{
    /**
     *  @brief 初始化 IDAsset，建立空的管理器状态
     *  @return 成功或已初始化时返回 true；日志器或管理器状态初始化失败时返回 false，原因见
     *          `last_error()`，可重试
     *  @note 幂等；`init()` 与 `shutdown()` 必须串行调用，不得并发
     *  @note IDLog 的生命周期必须覆盖本模块的日志使用期：本入口先调 `::ID::Log::init()`，再创建本模块
     *        日志器，最后分配管理器状态；任一步失败都逆序回滚已完成的步骤
     *  @note 不隐式创建任何资源或挂载；配置、挂载与加载由 Manager 显式调用
     */
    ID_ASSET_API bool init();

    /**
     *  @brief 关闭 IDAsset 并释放本模块资源
     *  @return 关闭完成或本就未初始化时返回 true；仍有外部租约持有资产时返回 false，进入 Draining：
     *          `is_initialized()` 仍为 true、拒绝新加载与持有（`Busy`），租约全部释放后重试本入口
     *          才会完成关闭并返回 true；失败原因见 `last_error()`
     *  @note 幂等；不调用 `::ID::Log::shutdown()`——IDLog 的生命周期属于上层
     *  @note 仍在 Draining 时再次 `init()` 按幂等返回 true，但不会退出 Draining；必须完成关闭后重新初始化
     */
    ID_ASSET_API bool shutdown() noexcept;

    /**
     *  @brief 查询本模块是否已初始化
     *  @return 已初始化（含 Draining 等待租约释放期间）返回 true；读的是原子标志，可在其它线程查询
     */
    ID_ASSET_API bool is_initialized() noexcept;

    /**
     *  @brief 取本线程最近一次失败文本，日志器未就绪时也可用
     *  @return 初始为空串，最多保留 511 字节；成功不会清空；指针指向线程本地缓冲，
     *          在本线程下次写入或线程退出前有效
     *  @note 线程本地：只反映调用线程自己的失败，调用方不得跨线程使用返回的指针
     */
    ID_ASSET_API const char* last_error() noexcept;
} // namespace ID::Asset
