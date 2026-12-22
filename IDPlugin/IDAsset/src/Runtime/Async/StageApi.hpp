#pragma once

#include <cstddef>
#include <cstdint>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Codec/AssetCodec.hpp"
#include "Runtime/ManagerState.hpp"
#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：异步/同步热重载共用的“只读文件 → 选路 → 解码 → 私有暂存”入口
 *  （不进公开 include 路径）。
 *
 *  职责切分：
 *  - 本文件只声明 `stage_file_payload`；实现必须位于 `src/Runtime/ManagerLoad.cpp`（集成接线），
 *    复用该 TU 现有的 `extract_extension` / `resolve_registry_keys` / `resolve_codec` /
 *    `materialize_payload` / `build_canonical_source_path` / `compute_fingerprint` 与
 *    `Storage::read_bounded_file`，不复制任何解析逻辑；
 *  - 本函数不发布槽位、不读写缓存、不改预算/组计数、不改任何 ManagerState 字段；它只读
 *    `state.mounts` / `state.mount_count` / `state.registry` / `state.max_source_bytes`（start 冻结后不变），
 *    并按 `input.source_budget` 做单次来源字节上限，**不得**读取会变化的 `state.resident_bytes`；
 *  - 所有者线程（`reload`）与 IDAsset 工作线程（异步请求）都可能调用：必须线程安全（只读冻结数据，
 *    所有可写输出写入调用方提供的 `out`）；
 *  - 线程模式：工作线程调用时必须把 `allow_owner_only_callbacks` 置 false；此时命中未声明
 *    `CodecDesc::is_thread_safe` 的自定义 codec（probe/parse/deserialize/validate 任一回调需要执行）
 *    直接返回 `UnsupportedOperation`，不在工作线程调用任何 `OwnerThreadOnly` 回调、也不在工作线程
 *    执行其 `destroy`；库内置格式 codec 已标记线程安全，可在线程上执行。所有者线程调用时置 true；
 *  - 失败路径释放已取得的输入缓冲与暂存，不留下部分对象；成功时 `out.storage` 的所有权归调用方，
 *    由调用方在所有者线程发布或释放（含外部 `destroy` 回调）。
 */

namespace ID::Asset::Detail
{
    /**
     *  暂存输入：全部字段由调用方（所有者提交快照或同步热重载）在调用期间保持有效。
     */
    struct StageInput
    {
        const char*         relative_path     = nullptr;    // NUL 结尾的相对路径（已通过 is_valid_relative_path）
        std::uint32_t       type_code         = 0;
        std::uint16_t       layout_index      = 0;
        std::uint32_t       view_version      = 0;
        const char*         variant           = nullptr;    // 已校验的变体键；可为 ""（空串）
        const char*         format_key        = nullptr;    // 请求的显式格式键；可为 ""（自动选路）
        const CodecDesc*    policy_codec      = nullptr;    // 静态策略路径；运行时注册路径为 nullptr
        std::size_t         source_budget     = 0;          // 所有者快照的单次来源字节上限
        bool                allow_owner_only_callbacks = true;  // false = 工作线程：拒绝 OwnerThreadOnly 自定义回调
    };

    /**
     *  暂存结果：成功时 storage 为待发布载荷；缓存/选路字段为规范化文本（失败时未定义，仅 error 有效）。
     */
    struct StageResult
    {
        PayloadStorage      storage{};
        char                source_path[Storage::kMaxResolvedPathBytes + 2] = {};
        std::uint32_t       source_path_length = 0;
        char                type_key[kMaxKeyBytes + 1] = {};
        char                layout_key[kMaxKeyBytes + 1] = {};
        char                format_key[kMaxKeyBytes + 1] = {};
        char                codec_id[kMaxCodecIdBytes + 1] = {};
        std::uint32_t       codec_version       = 0;
        std::uint64_t       source_fingerprint  = 0;
        std::size_t         source_size         = 0;
        std::uint32_t       matched_mount       = 0;
        AssetError          error               = AssetError::None;
    };

    /**
     *  @brief 读取挂载根下的文件、选路并解码为私有暂存（不发布、不读写缓存、不改预算）
     *  @param state 已冻结的 Manager 状态（只读挂载表与注册表）
     *  @param input 暂存输入
     *  @param out 成功时写入暂存载荷与缓存/选路字段；失败时写入 error
     *  @return 成功返回 None 并填充 out；失败返回 load 路径同口径的错误码（路径策略 → InvalidData、
     *          未挂载/找不到/读失败 → IoError、单次字节预算 → OutOfBudget、选路/解码错误同 load）
     *  @note 实现位于 `src/Runtime/ManagerLoad.cpp`；所有者线程与工作线程均可能调用
     */
    AssetError stage_file_payload(const ManagerState& state, const StageInput& input, StageResult& out) noexcept;
} // namespace ID::Asset::Detail
