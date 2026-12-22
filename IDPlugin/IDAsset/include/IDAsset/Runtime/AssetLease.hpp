#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Core/AssetTraits.hpp"

/**
 *  资源租约（AssetLease）与跨模块租约桥（Detail）。
 *
 *  不变量：
 *  1. `AssetLease<T>` 是只移 RAII 强持有：一份租约固定一个不可变修订，不因槽位后续变化而换修订；
 *     `view()` 只允许从左值取得，借用不得超过租约寿命。
 *  2. 释放动作在本模块内完成：析构（与 `reset()`）只调用导出函数 `Detail::release_lease`，递减修订的
 *     强引用计数；修订内存与节点的实际销毁始终由所有者线程在 `unload` / `clear` / `shutdown` 中完成，
 *     跨 DLL 时不发生任何越模块释放。
 *  3. 租约析构可在任意线程调用（只做一次原子递减）；`acquire` / `clone` 只能在所有者线程调用。
 *  4. `Detail::LeasePayload` / `LeaseOutcome` / `LoadOutcome` 是跨模块传递的 POD（不承载逻辑、
 *     不含 STL 对象），字段只在同一接口版本内有效。
 */

namespace ID::Asset
{
    class AssetManager;

    namespace Detail
    {
        /**
         *  不可变修订的只读描述（跨模块 POD）。
         *  revision 是不透明指针，只在 retain_lease / release_lease 之间传递；
         *  data/size 是去除类型策略首部（如 UTF-8 BOM）后的只读数据范围。
         */
        struct LeasePayload
        {
            const void* revision    = nullptr;
            const void* data        = nullptr;
            std::size_t size        = 0;
        };

        struct LeaseOutcome
        {
            LeasePayload    payload{};
            AssetError      error   = AssetError::None;
        };

        struct LoadOutcome
        {
            LeasePayload    payload{};
            AssetHandle     handle{};       // 仅 error == None 时有效
            AssetError      error   = AssetError::None;
        };

        static_assert(std::is_trivially_copyable_v<LeasePayload> && std::is_standard_layout_v<LeasePayload>,
                      "LeasePayload 必须是跨模块按值传递的 POD");
        static_assert(std::is_trivially_copyable_v<LeaseOutcome> && std::is_standard_layout_v<LeaseOutcome>,
                      "LeaseOutcome 必须是跨模块按值传递的 POD");
        static_assert(std::is_trivially_copyable_v<LoadOutcome> && std::is_standard_layout_v<LoadOutcome>,
                      "LoadOutcome 必须是跨模块按值传递的 POD");

        /**
         *  @brief 释放一份强持有：只递减修订的强引用计数，不销毁修订
         *  @param revision 不透明修订指针；nullptr 为无操作
         *  @note 可由任意线程调用（单次原子递减）；实际销毁在所有者线程的 unload/clear/shutdown
         *  @note 由 `AssetLease<T>` 的析构与 `reset()` 调用，消费者不应直接调用
         */
        ID_ASSET_API void release_lease(const void* revision) noexcept;

        /**
         *  @brief 取得一份新的强持有（`acquire<T>` 与 `AssetLease<T>::clone` 共用）
         *  @param handle 目标资源句柄
         *  @param expected_revision 非空时还要求槽位仍指向同一修订（clone 固定修订）；acquire 传 nullptr
         *  @param expected_type 期望的类型编号
         *  @param expected_layout 期望的布局索引
         *  @param expected_view_version 期望的视图版本
         *  @return 成功返回修订与数据范围；失败返回错误码（NotInitialized / Busy / InvalidHandle /
         *          TypeMismatch / LayoutMismatch，判定顺序同此顺序，类型不匹配先于槽位存活检查）
         *  @note 所有者线程调用；成功后调用方负责配对一次 release_lease
         */
        ID_ASSET_API LeaseOutcome retain_lease(AssetHandle handle, const void* expected_revision,
            std::uint32_t expected_type, std::uint32_t expected_layout, std::uint32_t expected_view_version) noexcept;

        /**
         *  @brief 对已发布槽位取得一份不校验期望类型/布局的新强持有（通用字节租约使用）
         *  @param handle 目标资源句柄
         *  @param expected_revision 非空时还要求槽位仍指向同一修订；acquire 传 nullptr
         *  @return 成功返回修订与只读数据范围；失败返回错误码（NotInitialized / Busy / InvalidHandle）
         *  @note 只供 `AssetByteLease` 与 Manager 的通用读取入口使用；字符串键与类型/布局匹配由调用方
         *        在取得句柄前完成，本函数不替代 `retain_lease` 的类型/布局校验
         */
        ID_ASSET_API LeaseOutcome retain_lease_any(AssetHandle handle, const void* expected_revision) noexcept;
    } // namespace Detail

    /**
     *  只移 RAII 强持有：固定一个不可变修订。
     *  @tparam T 已由 `AssetTraits<T>` 接入的语义资源类型（例如 `Blob`、`Text`）
     */
    template <IsAssetType T>
    class AssetLease
    {
    public:
        using View = typename AssetTraits<T>::View;

        /**
         *  @brief 构造空租约（不持有任何修订）；`is_valid()` 为 false，析构无操作
         */
        AssetLease() noexcept = default;

        /**
         *  @brief 释放持有的强引用（若持有），不销毁修订内存
         */
        ~AssetLease() noexcept
        {
            release();
        }

        AssetLease(const AssetLease&) = delete;
        AssetLease& operator=(const AssetLease&) = delete;

        /**
         *  @brief 移动转移持有并把源置为空租约
         */
        AssetLease(AssetLease&& other) noexcept
            : m_handle(other.m_handle),
              m_revision(other.m_revision),
              m_view(other.m_view)
        {
            other.m_handle = AssetHandle{};
            other.m_revision = nullptr;
            other.m_view = View{};
        }

        AssetLease& operator=(AssetLease&& other) noexcept
        {
            if (this != &other)
            {
                release();
                m_handle = other.m_handle;
                m_revision = other.m_revision;
                m_view = other.m_view;
                other.m_handle = AssetHandle{};
                other.m_revision = nullptr;
                other.m_view = View{};
            }
            return *this;
        }

        /**
         *  @brief 是否持有一个有效修订
         */
        [[nodiscard]] bool is_valid() const noexcept
        {
            return m_revision != nullptr;
        }

        /**
         *  @brief 取得该租约签发时的资源句柄；空租约为无效句柄
         */
        [[nodiscard]] AssetHandle handle() const noexcept
        {
            return m_handle;
        }

        /**
         *  @brief 借用只读视图；只允许从左值租约取得，且借用不得超过租约寿命
         *  @return 指向不可变修订数据的视图（`BlobView` / `TextView`）
         *  @note 右值租约取视图被删除，防止 `load<T>(...).value().view()` 一类悬垂借用
         */
        [[nodiscard]] const View& view() const & noexcept
        {
            return m_view;
        }

        const View& view() const && = delete;

        /**
         *  @brief 克隆一份指向同一不可变修订的强持有
         *  @return 成功返回新租约（新租约独立析构）；空租约返回 InvalidHandle；Manager 未初始化返回
         *          NotInitialized；关停进行中（Draining）返回 Busy；槽位不再指向该修订返回 InvalidHandle
         *  @note 所有者线程调用；不影响原租约
         */
        [[nodiscard]] Result<AssetLease<T>> clone() const noexcept
        {
            if (m_revision == nullptr)
            {
                return AssetError::InvalidHandle;
            }

            const Detail::LeaseOutcome outcome = Detail::retain_lease(m_handle, m_revision,
                to_asset_type_uint(AssetTraits<T>::kType), AssetTraits<T>::kLayoutIndex, AssetTraits<T>::kViewVersion);
            if (outcome.error != AssetError::None)
            {
                return outcome.error;
            }
            return AssetLease<T>(m_handle, outcome.payload);
        }

        /**
         *  @brief 提前释放持有的强引用并把本租约置为空租约
         */
        void reset() noexcept
        {
            release();
        }

    private:
        friend class AssetManager;

        AssetLease(AssetHandle handle, const Detail::LeasePayload& payload) noexcept
            : m_handle(handle),
              m_revision(payload.revision),
              m_view(AssetTraits<T>::make_view(payload.data, payload.size))
        {
        }

        void release() noexcept
        {
            if (m_revision != nullptr)
            {
                Detail::release_lease(m_revision);
                m_revision = nullptr;
                m_handle = AssetHandle{};
                m_view = View{};
            }
        }

        AssetHandle     m_handle;
        const void*     m_revision  = nullptr;
        View            m_view{};
    };
} // namespace ID::Asset
