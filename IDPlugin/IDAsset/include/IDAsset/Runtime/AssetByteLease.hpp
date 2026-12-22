#pragma once

#include <cstddef>
#include <span>
#include <utility>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"

/**
 *  无类型只读字节租约（`AssetByteLease`）：运行时注册路径（`load_as` / `load_memory_as` /
 *  `acquire_bytes`）的强持有句柄。
 *
 *  - 与 `AssetLease<T>` 同口径：只移 RAII、固定一个不可变修订、`view()` 只允许左值取得；
 *  - 不携带编译期视图类型，返回该修订的 canonical bytes 范围；类型/布局/版本由取得该租约时的
 *    键选择与加载路径校验，不会绕过；
 *  - 析构与 `reset()` 只调用导出的 `Detail::release_lease`（单次原子递减），修订销毁仍在所有者线程。
 */

namespace ID::Asset
{
    class AssetManager;

    class ID_ASSET_API AssetByteLease
    {
    public:
        AssetByteLease() noexcept = default;

        ~AssetByteLease() noexcept
        {
            release();
        }

        AssetByteLease(const AssetByteLease&) = delete;
        AssetByteLease& operator=(const AssetByteLease&) = delete;

        AssetByteLease(AssetByteLease&& other) noexcept
            : m_handle(other.m_handle),
              m_revision(other.m_revision),
              m_view(other.m_view)
        {
            other.m_handle = AssetHandle{};
            other.m_revision = nullptr;
            other.m_view = {};
        }

        AssetByteLease& operator=(AssetByteLease&& other) noexcept
        {
            if (this != &other)
            {
                release();
                m_handle = other.m_handle;
                m_revision = other.m_revision;
                m_view = other.m_view;
                other.m_handle = AssetHandle{};
                other.m_revision = nullptr;
                other.m_view = {};
            }
            return *this;
        }

        [[nodiscard]] bool is_valid() const noexcept
        {
            return m_revision != nullptr;
        }

        [[nodiscard]] AssetHandle handle() const noexcept
        {
            return m_handle;
        }

        /**
         *  @brief 借用该修订的 canonical bytes 只读范围；借用不得超过租约寿命
         *  @note 右值租约取视图被删除，防止悬垂借用
         */
        [[nodiscard]] std::span<const std::byte> view() const & noexcept
        {
            return m_view;
        }

        std::span<const std::byte> view() const && = delete;

        /**
         *  @brief 取得指向同一不可变修订的新租约
         *  @return 成功返回新租约；空租约 / 槽位不再指向该修订返回 InvalidHandle；未初始化返回
         *          NotInitialized；Draining 返回 Busy
         *  @note 所有者线程调用
         */
        [[nodiscard]] Result<AssetByteLease> clone() const noexcept;

        void reset() noexcept
        {
            release();
        }

    private:
        friend class AssetManager;

        AssetByteLease(AssetHandle handle, const Detail::LeasePayload& payload) noexcept
            : m_handle(handle),
              m_revision(payload.revision),
              m_view(static_cast<const std::byte*>(payload.data), payload.size)
        {
        }

        void release() noexcept
        {
            if (m_revision != nullptr)
            {
                Detail::release_lease(m_revision);
                m_revision = nullptr;
                m_handle = AssetHandle{};
                m_view = {};
            }
        }

        AssetHandle                     m_handle;
        const void*                     m_revision  = nullptr;
        std::span<const std::byte>      m_view{};
    };
} // namespace ID::Asset
