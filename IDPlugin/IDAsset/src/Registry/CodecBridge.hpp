#pragma once

#include <cstddef>
#include <cstdint>

#include "IDAsset/Codec/AssetCodec.hpp"
#include "Runtime/ManagerState.hpp"

/**
 *  IDAsset 内部：`AssetBuilder` / `AssetWriter` 的实现状态与跨 TU 访问桥（不进公开 include 路径）。
 *
 *  公开类只持有 `void* m_impl`；库内调用点把栈上的 `BuilderState` / `WriterState` 地址传入，
 *  回调结束后由库读取结果并释放状态；不跨过回调边界保存状态地址。
 *
 *  预算限额（先限额再分配）：
 *  - `BuilderState::max_payload_bytes` 由加载请求的单次来源字节预算给出；
 *  - `WriterState::max_bytes` 由 Manager 配置的 `ManagerConfig::max_source_bytes` 给出；
 *  - 两个字段都在 set_payload / adopt_payload / write 的分配与扩容之前检查，超出返回 OutOfBudget。
 */

namespace ID::Asset::Detail
{
    struct BuilderState
    {
        std::size_t     required_alignment  = 1;
        std::size_t     max_payload_bytes   = static_cast<std::size_t>(-1);    // 单次载荷字节上限
        bool            has_payload         = false;
        PayloadStorage  storage{};
    };

    struct WriterState
    {
        std::byte*      data        = nullptr;
        std::size_t     size        = 0;
        std::size_t     capacity    = 0;
        std::size_t     max_bytes   = static_cast<std::size_t>(-1);    // 单次输出字节上限
        bool            is_failed   = false;
    };

    void release_writer_state(WriterState& state) noexcept;

    struct CodecBridgeAccess
    {
        static AssetBuilder make_builder(BuilderState& state) noexcept
        {
            return AssetBuilder{ &state };
        }

        static AssetWriter make_writer(WriterState& state) noexcept
        {
            return AssetWriter{ &state };
        }

        static BuilderState& builder_state(AssetBuilder& builder) noexcept
        {
            return *static_cast<BuilderState*>(builder.m_impl);
        }

        static const BuilderState& builder_state(const AssetBuilder& builder) noexcept
        {
            return *static_cast<const BuilderState*>(builder.m_impl);
        }

        static WriterState& writer_state(AssetWriter& writer) noexcept
        {
            return *static_cast<WriterState*>(writer.m_impl);
        }

        static const WriterState& writer_state(const AssetWriter& writer) noexcept
        {
            return *static_cast<const WriterState*>(writer.m_impl);
        }
    };
} // namespace ID::Asset::Detail
