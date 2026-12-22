#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetType.hpp"
#include "IDAsset/Codec/AssetCodec.hpp"

/**
 *  类型、布局与编解码器的运行时注册契约（冷路径，只在 start / 首次加载冻结之前允许）。
 *
 *  - `TypeDesc` 把一个稳定 TypeKey 绑定到 TypeCode；`type_code = 0` 表示在注册表冻结时按注册顺序
 *    在扩展区 0x800..0xFFE 自动分配；显式声明的编号必须在合法类型编号范围内、且不得与其它类型冲突；
 *    内置类型在 `init` 时已预注册：`id.blob` = 1、`id.text` = 2；
 *  - `LayoutDesc` 为一个类型注册布局键、视图版本与载荷对齐；每个类型的布局索引按注册顺序从 0 分配，
 *    内置类型的默认布局索引为 0；布局数量与类型/编解码器数量都有固定上限，超限返回 CapacityExceeded；
 *  - `register_codec` 的校验与冲突规则见 `CodecDesc` 文档；注册冻结后新增策略返回 Busy，
 *    首版要求完整关闭再初始化；
 *  - 注册表以名称而非函数地址作为持久/缓存身份；同一 (TypeKey, LayoutKey, FormatKey) 不允许歧义。
 */

namespace ID::Asset
{
    inline constexpr std::uint32_t  kMaxRegisteredTypes = 128;
    inline constexpr std::uint32_t  kMaxLayoutsPerType  = 8;
    inline constexpr std::uint32_t  kMaxRegisteredCodecs = 128;

    /**
     *  类型注册描述（跨模块 POD；字符串在调用期间复制）。
     */
    struct TypeDesc
    {
        std::string_view    type_key{};
        std::uint16_t       type_code              = 0;         // 0 = 冻结时自动分配扩展编号
        std::string_view    default_layout_key{};               // 空 = "default"
    };

    static_assert(std::is_trivially_copyable_v<TypeDesc>, "TypeDesc 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<TypeDesc>, "TypeDesc 必须标准布局");

    /**
     *  布局注册描述（跨模块 POD；字符串在调用期间复制）。
     */
    struct LayoutDesc
    {
        std::string_view    type_key{};
        std::string_view    layout_key{};
        std::uint32_t       view_version    = 1;
        std::size_t         alignment       = 1;                // 1..4096 的二次幂
    };

    static_assert(std::is_trivially_copyable_v<LayoutDesc>, "LayoutDesc 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<LayoutDesc>, "LayoutDesc 必须标准布局");
} // namespace ID::Asset
