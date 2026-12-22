#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Storage/AssetFormat.hpp"

/**
 *  写出选项（跨模块 POD）。只在本次 save 调用期间有效。
 *
 *  - `format_key` 空表示使用该类型/布局的默认持久格式（内置 `Blob` / `Text` 为 `idas.v1`）；
 *    自定义类型必须给出已注册（或静态策略提供）的格式键；
 *  - `variant` 进入 META / 序列化上下文；
 *  - `asset_id` 写入 IDAS 头部与序列化上下文；
 *  - `revision` 写入 META / 序列化上下文（0 视为非法，返回 InvalidData）；
 *  - `dependencies` 写入 META 的 `dependencies` 数组（最多 `kMaxDependencies` 项），
 *    每项 `id` 与 `type_key` 长度 1..kMaxDependencyFieldBytes 字节。
 */

namespace ID::Asset
{
    struct SaveOptions
    {
        std::string_view                format_key{};
        std::string_view                variant{};
        AssetId                         asset_id{};
        std::uint32_t                   revision        = 1;
        std::span<const DependencyDesc> dependencies{};
    };

    static_assert(std::is_trivially_copyable_v<SaveOptions>, "SaveOptions 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<SaveOptions>, "SaveOptions 必须标准布局");
} // namespace ID::Asset
