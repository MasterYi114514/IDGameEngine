#include "IDAsset/Runtime/AssetManager.hpp"

#include "Registry/Registry.hpp"
#include "Runtime/ManagerState.hpp"

/**
 *  IDAsset 内部：`register_type` / `register_layout` / `register_codec` 的入口实现。
 *
 *  只在未冻结（`start` 之前、且未进入 Draining）允许注册；校验与冲突判定在 Registry 内完成，
 *  失败不改变注册表。错误码：未初始化 NotInitialized、已冻结/Draining Busy、非法键/冲突 InvalidData、
 *  数量超限 CapacityExceeded、仅覆盖 IDAS 载荷未实现 UnsupportedOperation。
 */

namespace ID::Asset
{
    namespace
    {
        void set_registry_error_text(const char* operation, AssetError error) noexcept
        {
            if (error == AssetError::NotInitialized)
            {
                Detail::set_error_text("ID::Asset::register_*: Manager 未初始化");
            }
            else if (error == AssetError::Busy)
            {
                Detail::set_error_text("ID::Asset::register_*: 注册表已冻结（start 之后或 Draining），拒绝注册");
            }
            else if (error == AssetError::CapacityExceeded)
            {
                Detail::set_error_text("ID::Asset::register_*: 注册数量达到上限");
            }
            else if (error == AssetError::UnsupportedOperation)
            {
                Detail::set_error_text("ID::Asset::register_*: 仅覆盖 IDAS 类型载荷当前未实现（UnsupportedOperation）");
            }
            else if (error == AssetError::UnsupportedVersion)
            {
                Detail::set_error_text("ID::Asset::register_codec: CodecDesc 的 ABI 版本或结构大小与当前库不一致（UnsupportedVersion）");
            }
            else
            {
                (void)operation;
                Detail::set_error_text("ID::Asset::register_*: 注册描述非法或与已有条目冲突（InvalidData）");
            }
        }
    } // namespace

    Result<void> AssetManager::register_type(const TypeDesc& desc) noexcept
    {
        if (m_state == nullptr)
        {
            set_registry_error_text("register_type", AssetError::NotInitialized);
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (state.is_draining || state.registry == nullptr)
        {
            set_registry_error_text("register_type", AssetError::Busy);
            return AssetError::Busy;
        }
        const AssetError error = Detail::registry_register_type(*state.registry, desc);
        if (error != AssetError::None)
        {
            set_registry_error_text("register_type", error);
            return error;
        }
        return Result<void>::success();
    }

    Result<void> AssetManager::register_layout(const LayoutDesc& desc) noexcept
    {
        if (m_state == nullptr)
        {
            set_registry_error_text("register_layout", AssetError::NotInitialized);
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (state.is_draining || state.registry == nullptr)
        {
            set_registry_error_text("register_layout", AssetError::Busy);
            return AssetError::Busy;
        }
        const AssetError error = Detail::registry_register_layout(*state.registry, desc);
        if (error != AssetError::None)
        {
            set_registry_error_text("register_layout", error);
            return error;
        }
        return Result<void>::success();
    }

    Result<void> AssetManager::register_codec(const CodecDesc& desc) noexcept
    {
        if (m_state == nullptr)
        {
            set_registry_error_text("register_codec", AssetError::NotInitialized);
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (state.is_draining || state.registry == nullptr)
        {
            set_registry_error_text("register_codec", AssetError::Busy);
            return AssetError::Busy;
        }
        const AssetError error = Detail::registry_register_codec(*state.registry, desc);
        if (error != AssetError::None)
        {
            set_registry_error_text("register_codec", error);
            return error;
        }
        return Result<void>::success();
    }
} // namespace ID::Asset
