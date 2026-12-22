#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "IDAsset/Runtime/AssetRequest.hpp"
#include "Runtime/Async/AsyncTypes.hpp"

/**
 *  IDAsset 内部：异步请求引擎（工作线程池 + 有界工作队列 + 有界完成队列 + 在途作业表）
 *  （不进公开 include 路径）。
 *
 *  线程与所有权：
 *  - 本文件全部函数由所有者线程调用（提交、排完成、关闭排空、查询在途数）；
 *  - 工作线程只在“取作业 → 读文件/选路/解码/暂存 → 推完成队列”循环内运行，不触碰槽表、缓存、
 *    预算计数与在途链；工作队列与完成队列由引擎互斥量保护，入队/出队建立 happens-before；
 *  - 完成队列容量 = 在途作业上限（在途作业在结算前不会离开在途表），工作队列与完成队列预分配、
 *    推入不分配；
 *  - 暂存字节预算用原子计数在解码完成后校验（不做事前预留）：超限时作业标记 OutOfBudget，
 *    由所有者结算时释放暂存；这是本批的明确边界。
 */

namespace ID::Asset::Detail
{
    struct AsyncEngine;
    struct RequestRecord;

    /**
     *  一次性文件请求的提交描述（所有者提交时构造，仅调用期间有效）。
     */
    struct AsyncJobSpec
    {
        std::string_view    relative_path{};
        std::uint32_t       type_code{0};
        std::uint16_t       layout_index{0};
        std::uint32_t       view_version{0};
        std::uint32_t       group{0};
        std::size_t         max_bytes{0};
        std::string_view    variant{};
        std::string_view    format_key{};           // 请求的显式格式键；空 = 自动选路
        const CodecDesc*    policy_codec{nullptr};  // 静态策略路径；注册表路径为 nullptr
        std::size_t         source_budget{0};       // 所有者快照的单次来源上限
    };

    /**
     *  @brief 创建异步引擎（不分配队列、不创建线程；线程延迟到第一次提交）
     *  @return 成功返回引擎指针；分配失败返回 nullptr
     */
    AsyncEngine* async_engine_create() noexcept;

    /**
     *  @brief 销毁异步引擎（要求已 drain 且工作线程已 join、队列与在途表为空）
     */
    void async_engine_destroy(AsyncEngine* engine) noexcept;

    /**
     *  @brief 保存异步配置（仅线程未创建时允许；校验取值）
     *  @return 合法且未启动返回 true；取值越界或线程已启动返回 false
     */
    bool async_engine_configure(AsyncEngine* engine, const AsyncConfig& config) noexcept;

    /**
     *  @brief 提交一个文件请求：分配工作序号、同键合并或入队新作业
     *  @param engine 异步引擎
     *  @param state Manager 状态（所有者；用于在途表、组在途计数与冻结状态指针）
     *  @param spec 提交描述（字符串在调用期间被复制进作业；`group` 是本票请求组）
     *  @param out_record 成功时写入票据记录（引用计数 2：票据 1 + 订阅表 1）
     *  @param out_merged 成功合并到既有作业时为 true（未新建作业）
     *  @return 成功返回 None；需新建作业且在途作业数达到上限、或该组尚未计入本作业时组在途请求
     *          达到上限 → CapacityExceeded；内存或工作线程创建失败 → OutOfBudget
     *  @note 所有者线程调用；首次提交可能创建固定数量工作线程；组不进入同键合并键，合并只对
     *        首次计入该作业的组检查并增加组在途计数
     */
    AssetError async_engine_submit(AsyncEngine* engine, ManagerState& state, const AsyncJobSpec& spec,
                                   RequestRecord** out_record, bool& out_merged) noexcept;

    /**
     *  @brief 非阻塞排完成队列并在安全点结算（发布 / 失败 / 取消），最多处理 max_items 项（0 = 全部）
     *  @return 本次处理的完成数
     *  @note 所有者线程调用；不等待工作线程、不做 I/O；存在活动读批次时不发布（由调用方先行拒绝）
     */
    std::uint32_t async_engine_pump(AsyncEngine* engine, ManagerState& state, std::size_t max_items) noexcept;

    /**
     *  @brief 关闭排空（幂等）：取消全部在途作业、停止并 join 工作线程、按取消结算全部完成队列
     *  @note 所有者线程调用；阻塞到工作线程当前作业结束；不发布任何结果
     */
    void async_engine_drain(AsyncEngine* engine, ManagerState& state) noexcept;

    /**
     *  @brief 当前在途作业数（所有者线程调用）
     */
    std::uint32_t async_engine_inflight(const AsyncEngine* engine) noexcept;
} // namespace ID::Asset::Detail
