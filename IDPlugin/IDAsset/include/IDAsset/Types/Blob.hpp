#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Core/AssetType.hpp"

/**
 *  Blob：原样字节资源（内置 TypeCode = 1）。
 *
 *  - 磁盘与内存输入均按原样字节保存，不做任何内容变换（不去 BOM、不改换行、不校验编码）；
 *  - `Blob` 只是类型标签，不承载数据；CPU 只读视图为 `BlobView`，借用自 `AssetLease<Blob>`；
 *  - Blob 只用于显式请求原样字节的场合，不是其它解析器失败后的静默退路。
 */

namespace ID::Asset
{
    /**
     *  @brief Blob 的只读视图：指向不可变修订数据的有界只读字节范围
     *  @note 借用自 `AssetLease<Blob>::view()`，不得超过租约寿命；默认视图为空
     */
    struct BlobView
    {
        std::span<const std::byte> bytes{};
    };

    static_assert(std::is_trivially_copyable_v<BlobView>, "BlobView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<BlobView>, "BlobView 必须标准布局");
    static_assert(sizeof(BlobView) == sizeof(std::span<const std::byte>), "BlobView 只包含字节范围字段");

    struct Blob
    {
    };

    template <>
    struct AssetTraits<Blob>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = AssetType::Blob;
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = BlobView;

        static constexpr View make_view(const void* data, std::size_t size) noexcept
        {
            return BlobView{ std::span<const std::byte>(static_cast<const std::byte*>(data), size) };
        }
    };

    static_assert(IsAssetType<Blob>, "AssetTraits<Blob> 接线不完整");
    static_assert(IsAssetType<Blob> && AssetTraits<Blob>::kType == AssetType::Blob, "Blob 的类型编号必须是内置编号 1");
} // namespace ID::Asset
