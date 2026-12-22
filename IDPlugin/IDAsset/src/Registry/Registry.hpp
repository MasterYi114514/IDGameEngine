#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetType.hpp"
#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Codec/AssetRegistry.hpp"

/**
 *  IDAsset 内部：类型/布局/编解码器注册表（不进公开 include 路径）。
 *
 *  - 内置类型在 `init` 时预注册：`id.blob` = 1、`id.text` = 2、`id.mesh` = 6、`id.model` = 7、
 *    `id.material` = 9，媒体内置类型 `id.document` = 3、`id.data_table` = 4、`id.texture` = 8、
 *    `id.audio_clip` = 26 由 `register_media_builtins` 登记，各带默认布局 `default`（索引 0）；
 *  - 运行时注册只在冻结之前允许，且拒绝内置类型键/内置 codec 身份；冻结时把自动 TypeCode 在扩展区
 *    0x800..0xFFE 按注册顺序分配，跳过已被显式占用的编号；可用编号不足时整体失败，不留下部分分配；
 *  - 内置 registrar 走 `registry_register_builtin_codec`：结构与冲突校验与公开路径相同，只是允许使用
 *    库自有保留身份；若误走公开 `registry_register_codec`，保留身份校验会拒绝内置 codec；
 *  - `CodecDesc` 的 `abi_version` / `struct_size` 在读取其它字段前校验，不匹配返回 `UnsupportedVersion`；
 *  - 查找全部按名称/编号线性扫描；注册表条目数有固定上限，热路径不访问本表（查询走类型池）。
 */

namespace ID::Asset::Detail
{
    struct LayoutRecord
    {
        bool            used            = false;
        char            layout_key[kMaxKeyBytes + 1] = {};
        std::uint16_t   layout_index    = 0;
        std::uint32_t   view_version    = 1;
        std::size_t     alignment       = 1;
    };

    struct TypeRecord
    {
        bool            used                        = false;
        AssetTypeUINT   type_code                   = 0;        // 0 = 冻结时自动分配
        char            type_key[kMaxKeyBytes + 1]  = {};
        char            default_layout_key[kMaxKeyBytes + 1] = {};
        std::uint8_t    layout_count                = 0;
        LayoutRecord    layouts[kMaxLayoutsPerType] = {};
    };

    struct CodecRecord
    {
        bool            used                            = false;
        char            type_key[kMaxKeyBytes + 1]      = {};
        char            layout_key[kMaxKeyBytes + 1]    = {};
        char            format_key[kMaxKeyBytes + 1]    = {};
        char            codec_id[kMaxCodecIdBytes + 1]  = {};
        char            extension[kMaxExtensionBytes + 1] = {};
        std::uint32_t   codec_version                   = 1;
        std::uint32_t   schema_version                  = 1;
        std::size_t     alignment                       = 1;
        bool            is_full_file                    = true;
        bool            is_thread_safe                  = false;    // 内置 codec 由注册表初始化置 true；自定义默认 false
        void*           user                            = nullptr;
        ProbeFn         probe                           = nullptr;
        ParseFn         parse                           = nullptr;
        DeserializeFn   deserialize                     = nullptr;
        SerializeFn     serialize                       = nullptr;
        ValidateFn      validate                        = nullptr;
    };

    struct Registry
    {
        bool            is_frozen   = false;
        std::uint32_t   type_count  = 0;
        std::uint32_t   codec_count = 0;
        TypeRecord*     types       = nullptr;
        CodecRecord*    codecs      = nullptr;
    };

    bool registry_initialize(Registry& registry) noexcept;
    void registry_destroy(Registry& registry) noexcept;

    /**
     *  @brief 冻结注册表：为 type_code == 0 的类型按注册顺序分配扩展编号
     *  @return 成功或已冻结返回 None；扩展编号耗尽返回 CapacityExceeded（不修改任何条目）
     */
    AssetError registry_freeze(Registry& registry) noexcept;

    AssetError registry_register_type(Registry& registry, const TypeDesc& desc) noexcept;
    AssetError registry_register_layout(Registry& registry, const LayoutDesc& desc) noexcept;
    AssetError registry_register_codec(Registry& registry, const CodecDesc& desc) noexcept;

    /**
     *  @brief 内置 registrar 专用 codec 登记入口（仅注册表初始化期间使用）
     *  @return 校验与冲突规则同 `registry_register_codec`，但不把内置 codec 身份视作保留冲突；
     *          仍校验 `CodecDesc` 的 ABI 标识、键/扩展名/对齐/版本/回调、类型与布局存在、同键重复与容量
     *  @note 消费者路径必须使用 `registry_register_codec`；本入口只允许 `BuiltinFormats` 等内置 registrar 调用
     */
    AssetError registry_register_builtin_codec(Registry& registry, const CodecDesc& desc) noexcept;

    const TypeRecord* find_type_by_code(const Registry& registry, std::uint32_t type_code) noexcept;
    const TypeRecord* find_type_by_key(const Registry& registry, std::string_view type_key) noexcept;
    const LayoutRecord* find_layout_by_key(const TypeRecord& type, std::string_view layout_key) noexcept;
    const LayoutRecord* find_layout_by_index(const TypeRecord& type, std::uint16_t layout_index) noexcept;
    const LayoutRecord* find_default_layout(const TypeRecord& type) noexcept;
    const CodecRecord* find_codec(const Registry& registry, std::string_view type_key,
                                  std::string_view layout_key, std::string_view format_key) noexcept;

    inline std::string_view record_text(const char* text) noexcept
    {
        return text != nullptr ? std::string_view(text) : std::string_view{};
    }
} // namespace ID::Asset::Detail
