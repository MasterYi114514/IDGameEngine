#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "Registry/Registry.hpp"

/**
 *  IDAsset 内部：内置类型格式的固定注册入口与选路辅助（不进公开 include 路径）。
 *
 *  - 内置格式只在 `registry_initialize` 时经 `register_builtin_formats` 显式注册：不引入静态初始化、
 *    全局状态或隐式注册副作用；新增内置格式族时增加一个 `BuiltinFormatRegistrar` 并在固定表中登记，
 *    未接入的格式（glTF/GLB、PNG 等）不预留残缺解析器；
 *  - 格式键进入缓存键与 IDAS META.format，codec 身份进入缓存键；都不是 TypeCode，也不依赖函数地址；
 *  - 内置 IDAS 容器封装格式（mesh.v1 / model.v1 / material.v1）的文件以 IDAS 魔数开头，允许
 *    `AssetManager` 选路时按魔数优先选中；消费者自定义完整文件格式仍受"与 IDAS 魔数冲突即歧义"约束；
 *  - 无扩展名（或扩展名无候选）时的自动选路依赖内置有界前缀 probe：只有 auto 格式 codec
 *    （Mesh 的 `stl.v1`、Mesh/Model 的 `obj.v1`）注册 probe，`stl-ascii.v1`、`stl-binary.v1`、
 *    `obj-merge.v1` 不注册（只按显式格式键选择），避免 auto 与显式格式在探测候选中互相争抢；
 *    选路经 `probe_builtin_format_prefix` 传入有界前缀（最多 512 字节）与输入总长度，不改公开
 *    `ProbeFn` / `CodecDesc` ABI：二进制 STL 只在声明三角数非零且受检精确满足
 *    `84 + 50 × N == 总字节数` 等结构证据充分时匹配，零三角与长度不符交回完整解析器或返回
 *    `UnknownFormat`；ASCII STL/OBJ 只用有界 token 骨架，前缀不足交扩展名唯一内置默认候选的
 *    完整解析器，有反证（文本格式遇二进制字节）仍拒绝；glTF JSON 的 `{` 属弱标识，不抢占
 *    结构证据充分的内置格式，GLB 与 IDAS 的真实容器强标识仍让位；
 *  - 外链（OBJ `mtllib`）读取上下文由 `bind_builtin_format_context` 绑定为当前 Manager 的挂载表，
 *    只更新内置 codec 的 `user` 字段，不覆盖消费者注册的 codec。
 */

namespace ID::Asset::Detail
{
    struct ManagerState;

    /**
     *  内置格式候选的有界前缀选路判定（不进公开 ABI；由 `ManagerLoad` 传入真实输入总长度）：
     *  - `None`：前缀不足以判定或内容未知；扩展名命中的唯一内置默认候选交给完整解析器；
     *  - `Reject`：前缀已有反证（文本格式遇到二进制字节）；
     *  - `WeakMatch`：仅弱前缀标识（glTF JSON 的 `{`），不抢占结构证据充分的内置格式；
     *  - `Match`：结构或强标识证据充分（二进制 STL 受检长度、GLB 魔数、ASCII STL/OBJ 骨架）。
     */
    enum class BuiltinProbeVerdict : std::uint8_t
    {
        None        = 0,
        Reject      = 1,
        WeakMatch   = 2,
        Match       = 3,
    };

    /**
     *  @brief 内置格式 codec 的有界前缀选路判定（不读超过 prefix.size 字节、无堆、无状态）
     *  @param codec_id 内置格式 codec 身份（如 `kCodecStlV1` / `kCodecObjV1` / glTF 等）
     *  @param probe 该 codec 已注册的 `ProbeFn`（obj/stl 之外的内置格式沿用其前缀判定）
     *  @param prefix 输入前部有界前缀（最多 512 字节，可短于总长度）
     *  @param total_bytes 输入总字节数（二进制 STL 用它做 `84 + 50 × N` 精确核对）
     *  @return 判定强度；`None` 不代表格式非法，由完整解析器或扩展名回退决定
     *  @note 只读；不写入全局状态，可在工作线程调用；`probe` 的 user 仅用于外链读取，不在此传入
     */
    BuiltinProbeVerdict probe_builtin_format_prefix(std::string_view codec_id, ProbeFn probe,
        ByteView prefix, std::size_t total_bytes) noexcept;

    // 内置源格式与持久载荷格式键（进入缓存键与 IDAS META.format；不是 TypeCode）
    inline constexpr std::string_view kFormatMeshV1         = "mesh.v1";
    inline constexpr std::string_view kFormatModelV1        = "model.v1";
    inline constexpr std::string_view kFormatMaterialV1     = "material.v1";
    inline constexpr std::string_view kFormatObjV1          = "obj.v1";
    inline constexpr std::string_view kFormatObjMergeV1     = "obj-merge.v1";
    inline constexpr std::string_view kFormatStlV1          = "stl.v1";
    inline constexpr std::string_view kFormatStlAsciiV1     = "stl-ascii.v1";
    inline constexpr std::string_view kFormatStlBinaryV1    = "stl-binary.v1";
    inline constexpr std::string_view kFormatMtlV1          = "mtl.v1";

    // 内置 codec 身份（进入缓存键；不是函数地址）
    inline constexpr std::string_view kCodecMeshV1          = "idasset.mesh.v1";
    inline constexpr std::string_view kCodecModelV1         = "idasset.model.v1";
    inline constexpr std::string_view kCodecMaterialV1      = "idasset.material.v1";
    inline constexpr std::string_view kCodecObjV1           = "idasset.obj.v1";
    inline constexpr std::string_view kCodecObjMergeV1      = "idasset.obj.merge.v1";
    inline constexpr std::string_view kCodecStlV1           = "idasset.stl.v1";
    inline constexpr std::string_view kCodecStlAsciiV1      = "idasset.stl.ascii.v1";
    inline constexpr std::string_view kCodecStlBinaryV1     = "idasset.stl.binary.v1";
    inline constexpr std::string_view kCodecModelObjV1      = "idasset.model.obj.v1";
    inline constexpr std::string_view kCodecMtlV1           = "idasset.mtl.v1";

    /**
     *  每个内置格式族的注册函数签名：只写传入的 registry，返回首个错误码。
     */
    using BuiltinFormatRegistrar = AssetError (*)(Registry& registry) noexcept;

    AssetError register_builtin_mesh_formats(Registry& registry) noexcept;
    AssetError register_builtin_model_formats(Registry& registry) noexcept;
    AssetError register_builtin_material_formats(Registry& registry) noexcept;

    /**
     *  @brief 注册当前已交付的全部内置格式（由 `registry_initialize` 调用）
     *  @return 全部成功返回 None；失败返回首个错误码（调用方按初始化失败回滚）
     */
    AssetError register_builtin_formats(Registry& registry) noexcept;

    /**
     *  @brief 该类型键的内置 IDAS 容器载荷格式键（mesh.v1 / model.v1 / material.v1）；其它类型返回空
     */
    std::string_view builtin_idas_format_key(std::string_view type_key) noexcept;

    /**
     *  @brief 该 codec 身份是否为内置 IDAS 容器封装 codec（文件以 IDAS 魔数开头）
     */
    bool is_builtin_idas_codec(std::string_view codec_id) noexcept;

    /**
     *  @brief 该 codec 身份是否为内置格式 codec（保留身份，消费者注册同名视为冲突）
     */
    bool is_builtin_format_codec_id(std::string_view codec_id) noexcept;

    /**
     *  @brief 把 Manager 状态绑定为内置 codec 的外链读取上下文（只改内置 codec 的 user）
     *  @param registry 目标注册表；codecs 为空时为无操作
     *  @param state 当前 Manager 状态（挂载表所有者）；可为 nullptr
     */
    void bind_builtin_format_context(Registry& registry, ManagerState* state) noexcept;
} // namespace ID::Asset::Detail
