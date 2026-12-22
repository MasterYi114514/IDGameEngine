#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"

/**
 *  帧内只读批次（`AssetReadBatch`）：所有者线程开启一个短生命周期批次，把已就绪槽位的只读视图
 *  借给本帧消费，期间禁止任何结构性变化。
 *
 *  不变量：
 *  1. 批次由 `AssetManager::begin_read()` 在 `start()` 之后开启，同一时刻只允许一个活动批次；
 *     `AssetReadBatch` 是只移 RAII 令牌，析构、`end()` 或移动到另一令牌结束时关闭批次。
 *  2. 批次活动期间，槽表、页表、修订与缓存不得发生结构变化：`pump_completions` / `reload` /
 *     `unload` / `clear` / `trim_to_budget` / `release_group` 以及同步加载入口返回 `Busy`；
 *     `resolve` / `resolve_batch` 因此可以不加引用计数、不加锁地借用已就绪视图（借用寿命 =
 *     批次生命期与所有者调用顺序）。
 *  3. `resolve` / `resolve_batch` 只做句柄解码、页/槽查找与就绪/布局校验：不分配、不加锁、
 *     不读写文件、不增减引用计数、不写日志；逐项失败只回紧凑错误码。
 *  4. 所有 `AssetReadBatch` 成员函数与批次内 `resolve` 都限所有者线程；跨线程、跨帧长期消费必须
 *     改用 `AssetLease<T>`。
 *  5. 存在活动批次时 `shutdown()` 不完成关闭（返回 `false` 并保持 Draining）；批次结束后重试。
 */

namespace ID::Asset
{
    class AssetManager;
    class AssetReadBatch;

    namespace Detail
    {
        struct ReadBatchAccess;

        /**
         *  单次批次内解析的结果（跨模块 POD）：成功时 data/size 指向已发布修订的只读数据。
         */
        struct ResolvePayload
        {
            const void*     data    = nullptr;
            std::size_t     size    = 0;
            AssetError      error   = AssetError::None;
        };

        static_assert(std::is_trivially_copyable_v<ResolvePayload>, "ResolvePayload 必须是跨模块 POD");
        static_assert(std::is_standard_layout_v<ResolvePayload>, "ResolvePayload 必须标准布局");

        /**
         *  @brief 在活动读批次内解析一个已就绪槽位的只读载荷（不增减引用、不加锁、不分配）
         *  @param batch 活动读批次令牌
         *  @param handle 目标资源句柄
         *  @param type_code 期望的类型编号
         *  @param layout_index 期望的布局索引
         *  @param view_version 期望的视图版本
         *  @return 成功返回数据范围；失败返回错误码：Manager 未初始化 → `NotInitialized`；令牌不属于
         *          当前活动批次（未开启、已结束或来自其它管理器）→ `InvalidData`；哨兵/保留类型/代数为 0/
         *          未分配页/未存活/代数不符 → `InvalidHandle`；句柄类型与期望不一致 → `TypeMismatch`；
         *          布局索引或视图版本不一致 → `LayoutMismatch`
         *  @note 所有者线程调用；由 `AssetManager::resolve<T>` / `resolve_batch<T>` 包装为视图
         */
        ID_ASSET_API ResolvePayload resolve_read(const AssetReadBatch& batch, AssetHandle handle,
            std::uint32_t type_code, std::uint16_t layout_index, std::uint32_t view_version) noexcept;

        /**
         *  @brief 结束一个读批次（幂等；由 `AssetReadBatch` 的析构与 `end()` 调用）
         *  @param owner 开启批次的 `AssetManager` 地址（不透明）
         *  @param epoch 批次序号令牌
         *  @note 所有者线程调用；令牌不匹配或管理器已关闭时无操作
         */
        ID_ASSET_API void end_read_batch(void* owner, std::uint64_t epoch) noexcept;
    } // namespace Detail

    /**
     *  只移 RAII 读批次令牌：活动期间禁止结构性变化；默认构造为空令牌。
     */
    class ID_ASSET_API AssetReadBatch
    {
    public:
        AssetReadBatch() noexcept = default;

        ~AssetReadBatch() noexcept
        {
            end();
        }

        AssetReadBatch(const AssetReadBatch&) = delete;
        AssetReadBatch& operator=(const AssetReadBatch&) = delete;

        AssetReadBatch(AssetReadBatch&& other) noexcept
            : m_owner(other.m_owner),
              m_epoch(other.m_epoch)
        {
            other.m_owner = nullptr;
            other.m_epoch = 0;
        }

        AssetReadBatch& operator=(AssetReadBatch&& other) noexcept
        {
            if (this != &other)
            {
                end();
                m_owner = other.m_owner;
                m_epoch = other.m_epoch;
                other.m_owner = nullptr;
                other.m_epoch = 0;
            }
            return *this;
        }

        /**
         *  @brief 令牌是否仍对应一个活动批次
         */
        [[nodiscard]] bool is_active() const noexcept
        {
            return m_owner != nullptr;
        }

        /**
         *  @brief 提前结束批次并把令牌置空（可重复调用）
         *  @note 所有者线程调用；结束批次不隐式发布任何待完成结果
         */
        void end() noexcept
        {
            if (m_owner != nullptr)
            {
                Detail::end_read_batch(m_owner, m_epoch);
                m_owner = nullptr;
                m_epoch = 0;
            }
        }

    private:
        friend class AssetManager;
        friend struct Detail::ReadBatchAccess;

        AssetReadBatch(void* owner, std::uint64_t epoch) noexcept
            : m_owner(owner),
              m_epoch(epoch)
        {
        }

        void*           m_owner = nullptr;      // 开启批次的 AssetManager（不透明）
        std::uint64_t   m_epoch = 0;            // 批次序号令牌
    };

    namespace Detail
    {
        struct ReadBatchAccess
        {
            static void* owner(const AssetReadBatch& batch) noexcept
            {
                return batch.m_owner;
            }

            static std::uint64_t epoch(const AssetReadBatch& batch) noexcept
            {
                return batch.m_epoch;
            }
        };
    } // namespace Detail
} // namespace ID::Asset
