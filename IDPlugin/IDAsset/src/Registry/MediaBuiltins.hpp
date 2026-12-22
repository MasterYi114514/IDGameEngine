#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Core/AssetType.hpp"
#include "Registry/Registry.hpp"
#include "Storage/Idas.hpp"

/**
 *  IDAsset 内部：媒体类型（Texture / AudioClip / Document / DataTable）的内置注册钩子、能力清单与
 *  默认 IDAS v1 读写辅助（不进公开 include 路径）。
 *
 *  单一集成入口是 `register_media_builtins(Registry&)`：它在注册表冻结之前登记 4 个内置类型
 *  （`id.texture`=8、`id.audio_clip`=26、`id.document`=3、`id.data_table`=4）、各自的默认布局
 *  `default`（视图版本 1）与全部媒体源格式 codec；重复调用幂等（已存在的类型/布局/codec 跳过）。
 *
 *  集成接入点（均属于 Runtime / Registry 的所有者，本模块只提供函数）：
 *  1. `src/Registry/Registry.cpp` 的 `registry_initialize` 末尾调用 `register_media_builtins(registry)`；
 *     不要在这些基础公共步骤之外预建这 4 个类型，否则默认布局对齐与契约不符会返回 `InvalidData`；
 *  2. `src/Runtime/ManagerLoad.cpp` 的 IDAS 默认读路径：把“只允许 Blob/Text”的类型判定扩展到
 *     `is_media_type_key` + `kLayoutKeyDefault`，并对 DATA 块调用 `media_validate_canonical_payload`
 *     （或整体改用 `media_decode_idas_file`）做严格规范校验；原始读取回退（`BuiltinRaw`）必须仍然只
 *     覆盖 Blob/Text，媒体类型键没有匹配 codec 时返回 `UnknownFormat`，不得静默退化为 Blob；
 *  3. `src/Runtime/ManagerSave.cpp` 的默认格式判定：把“Blob/Text 默认布局 → `idas.v1`”扩展到
 *     `is_media_type_key` 的默认布局，写出走既有 `build_idas_default_file`（或 `media_build_idas_file`）；
 *  4. 公开 `AssetType` 枚举可同步补上 3/4/8/26 的枚举项（`AssetTraits` 已按同一编号接线，不依赖它）；
 *  5. `CMakeLists.txt` 由构建负责人确认：`src/` 已 GLOB 收源，无需新增 include 根（`StbImageImport.cpp`
 *     用相对路径包含自带 vendor 头，不联网、不依赖系统库）；Linux 链接若缺少 libm 需由构建侧处理。
 *
 *  尚未集成前，`load<Texture>` 等调用因类型未注册返回 `UnknownFormat`；本模块不提供绕过注册表的
 *  旁路入口。能力清单列出当前真实实现的格式与读写方向，未实现的 P4 可选格式（EXR/DDS/KTX2、
 *  FLAC/MP3/Vorbis/Opus、带编码帧的流模式、DataTable JSON）不在表中，查询它们返回空指针。
 */

namespace ID::Asset::Detail
{
    /**
     *  单个媒体源格式的能力描述（只读常量，用于按能力查询与集成核对）。
     */
    struct MediaFormatCapability
    {
        std::string_view    format_key{};
        std::string_view    type_key{};
        std::string_view    extension{};            // 主扩展名；空 = 仅按显式格式键选择
        std::uint32_t       codec_version   = 1;
        std::uint32_t       schema_version  = 1;
        bool                can_probe = false;      // 有界前缀探测可用
        bool                can_parse = false;      // 可直接解析源格式
        bool                can_serialize = false;  // 可导出源格式（写出该格式文件）
        bool                has_validate = false;   // 提供规范载荷校验回调
    };

    /**
     *  @brief 登记 4 个媒体内置类型、默认布局与全部媒体源格式 codec（仅注册表冻结前；幂等）
     *  @param registry 类型/布局/codec 注册表
     *  @return 成功 None；键/编号/对齐与既有条目冲突 `InvalidData`；数量超限 `CapacityExceeded`
     *  @note 可重复调用：已存在的类型、默认布局与同 (type, layout, format) 的 codec 直接跳过
     */
    AssetError register_media_builtins(Registry& registry) noexcept;

    /**
     *  @brief 判断类型键是否是本模块的媒体内置类型键
     */
    bool is_media_type_key(std::string_view type_key) noexcept;

    /**
     *  @brief 判断 codec 身份是否是媒体内置格式 codec（保留身份，消费者注册同名视为冲突）
     */
    bool is_media_codec_id(std::string_view codec_id) noexcept;

    /**
     *  @brief 取内置媒体类型编号对应的类型键
     *  @return 合法媒体类型编号返回类型键；其它编号返回空视图
     */
    std::string_view media_type_key_of_code(std::uint32_t type_code) noexcept;

    /**
     *  @brief 对一段规范载荷做媒体类型的严格校验（IDAS 读路径与 codec `validate` 共用）
     *  @param type_code 内置媒体类型编号
     *  @param payload DATA 块（规范载荷）字节
     *  @return 成功 None；类型编号不是媒体类型 `UnsupportedOperation`；内容非法 `InvalidData`；超配额 `OutOfBudget`
     */
    AssetError media_validate_canonical_payload(std::uint32_t type_code, ByteView payload) noexcept;

    /**
     *  @brief 把媒体类型的规范载荷按默认 IDAS v1 容器写出（`new[]` 分配，调用方 `delete[]`）
     *  @param type_code 内置媒体类型编号
     *  @param variant 变体键（可为空）
     *  @param revision 写入 META 的修订号（0 非法）
     *  @param asset_id 写入头部的 128 位 ID
     *  @param canonical_payload 已构造的规范载荷；写出前按 `media_validate_canonical_payload` 严格校验
     *  @return 成功 None 并写入 out_bytes/out_size；校验或 META 非法 `InvalidData`；分配失败 `OutOfBudget`
     */
    AssetError media_build_idas_file(std::uint32_t type_code, std::string_view variant, std::uint32_t revision,
        const AssetId& asset_id, ByteView canonical_payload, std::byte*& out_bytes, std::size_t& out_size) noexcept;

    /**
     *  @brief 解码媒体类型的默认 IDAS v1 文件并做类型/布局/格式与规范载荷的严格校验
     *  @param type_code 期望的内置媒体类型编号
     *  @param file_bytes 完整文件字节
     *  @param out 成功时写入 META、AssetId、Schema 版本与 DATA 块视图（视图指向输入缓冲内部）
     *  @return 成功 None；容器或载荷非法 `InvalidData`；类型/布局/格式不符 `TypeMismatch` / `LayoutMismatch` /
     *          `UnknownFormat`；版本不支持 `UnsupportedVersion`；类型编号不是媒体类型 `UnsupportedOperation`
     */
    AssetError media_decode_idas_file(std::uint32_t type_code, ByteView file_bytes, IdasDecoded& out) noexcept;

    /**
     *  @brief 当前已实现的媒体源格式能力清单（按类型/格式固定顺序）
     */
    std::span<const MediaFormatCapability> media_format_capabilities() noexcept;

    /**
     *  @brief 按格式键查询能力描述
     *  @return 已实现的格式返回条目指针；未知或未实现的格式键返回 nullptr
     */
    const MediaFormatCapability* media_find_format_capability(std::string_view format_key) noexcept;
} // namespace ID::Asset::Detail
