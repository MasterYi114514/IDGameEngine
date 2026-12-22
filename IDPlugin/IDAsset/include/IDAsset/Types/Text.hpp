#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Core/AssetType.hpp"

/**
 *  Text：UTF-8 文本文档资源（内置 TypeCode = 2）。
 *
 *  - 内容策略固定：校验严格 UTF-8（拒绝过长编码、代理区与超过 U+10FFFF 的码点）；首部恰好一个
 *    UTF-8 BOM（EF BB BF）被去除，第二个及以后的 BOM 保留为正文；换行（LF / CRLF / CR）原样保留，
 *    不做任何规范化；允许正文含嵌入 NUL（长度由 `TextView::text.size()` 给出）；
 *  - `Text` 只是类型标签，不承载数据；CPU 只读视图为 `TextView`，借用自 `AssetLease<Text>`。
 */

namespace ID::Asset
{
    /**
     *  @brief Text 的只读视图：已验证 UTF-8 的只读字符范围
     *  @note 借用自 `AssetLease<Text>::view()`，不得超过租约寿命；默认视图为空
     */
    struct TextView
    {
        std::string_view text{};
    };

    static_assert(std::is_trivially_copyable_v<TextView>, "TextView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<TextView>, "TextView 必须标准布局");
    static_assert(sizeof(TextView) == sizeof(std::string_view), "TextView 只包含文本范围字段");

    struct Text
    {
    };

    template <>
    struct AssetTraits<Text>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = AssetType::Text;
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = TextView;

        static constexpr View make_view(const void* data, std::size_t size) noexcept
        {
            return TextView{ std::string_view(static_cast<const char*>(data), size) };
        }
    };

    static_assert(IsAssetType<Text>, "AssetTraits<Text> 接线不完整");
    static_assert(IsAssetType<Text> && AssetTraits<Text>::kType == AssetType::Text, "Text 的类型编号必须是内置编号 2");
} // namespace ID::Asset
