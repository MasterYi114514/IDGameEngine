#pragma once

#include <string_view>
#include <type_traits>

/**
 *  单次加载的选路选项（跨模块 POD；与 P0 的 `LoadOptions` 分开，不改变既有结构体布局）。
 *
 *  - `format_key` 非空时显式请求该格式；找不到返回 UnknownFormat，明确标识与探测冲突返回 AmbiguousFormat，
 *    不会偷偷回退到其它解析器或原始读取；
 *  - `variant` 是目标变体键（空 = 默认变体）；进入缓存键与 META 的 variant；
 *  - 两个字段只在本次调用期间由调用方保证有效，库会复制进缓存键。
 */

namespace ID::Asset
{
    struct SelectOptions
    {
        std::string_view    format_key{};     // 空 = 自动选路（IDAS 标识 / 扩展名 + 探测 / 内置原始读取）
        std::string_view    variant{};        // 空 = 默认变体
    };

    static_assert(std::is_trivially_copyable_v<SelectOptions>, "SelectOptions 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<SelectOptions>, "SelectOptions 必须标准布局");
} // namespace ID::Asset
