#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

/**
 *  资产持久身份（AssetId）：128 位规范字节序列，不按主机 GUID 结构重排。
 *
 *  - 只承载 16 字节标识本身，不承担生成、查询或生命周期；空值（全零）表示"未登记/临时"；
 *  - 目前只作为 IDAS 头部与 META 的载荷身份字段读写，不参与句柄编码与缓存键的哈希；
 *    持久登记与目录映射属于后续阶段；
 *  - 可平凡复制、标准布局，跨模块按值传递。
 */

namespace ID::Asset
{
    inline constexpr std::size_t kAssetIdBytes = 16;

    struct AssetId
    {
        std::uint8_t bytes[kAssetIdBytes] = {};
    };

    static_assert(sizeof(AssetId) == kAssetIdBytes, "AssetId 必须恰好 16 字节");
    static_assert(alignof(AssetId) == alignof(std::uint8_t), "AssetId 必须按字节对齐，便于直接与规范字节序互转");
    static_assert(std::is_trivially_copyable_v<AssetId>, "AssetId 必须可平凡复制");
    static_assert(std::is_standard_layout_v<AssetId>, "AssetId 必须标准布局");

    /**
     *  @brief 取规范全零的空 AssetId
     */
    inline constexpr AssetId kEmptyAssetId{};

    /**
     *  @brief 判断是否为全零（未登记/临时）AssetId
     */
    inline constexpr bool is_empty_asset_id(const AssetId& asset_id) noexcept
    {
        for (std::size_t index = 0; index < kAssetIdBytes; ++index)
        {
            if (asset_id.bytes[index] != 0)
            {
                return false;
            }
        }
        return true;
    }

    inline constexpr bool operator==(const AssetId& lhs, const AssetId& rhs) noexcept
    {
        for (std::size_t index = 0; index < kAssetIdBytes; ++index)
        {
            if (lhs.bytes[index] != rhs.bytes[index])
            {
                return false;
            }
        }
        return true;
    }

    inline constexpr bool operator!=(const AssetId& lhs, const AssetId& rhs) noexcept
    {
        return !(lhs == rhs);
    }
} // namespace ID::Asset
