#pragma once

#include <cstdint>

#include "IDAsset/Core/AssetHandle.hpp"
#include "Core/Core.hpp"

/**
 *  IDAsset 内部：句柄位编码与编译期往返断言（不进公开 include 路径）。
 *
 *  只有 `AssetManager` 的成员函数能把原始位包装成 `AssetHandle`（`Common::Handle` 的私有构造只对
 *  Factory = `AssetManager` 开放）；本文件不向消费者提供任何构造句柄的入口。
 *  打包函数不做范围校验：调用前必须已保证 type 为合法编号、generation 与 slot 在 12/28/24 位域内。
 */

namespace ID::Asset::Detail
{
    ID_FORCEINLINE constexpr std::uint64_t pack_handle_bits(std::uint32_t type_code, std::uint32_t generation, std::uint32_t slot) noexcept
    {
        return (static_cast<std::uint64_t>(type_code) << kHandleTypeShift)
            | (static_cast<std::uint64_t>(generation) << kHandleGenerationShift)
            | static_cast<std::uint64_t>(slot);
    }

    constexpr AssetTypeUINT raw_type_of(std::uint64_t raw) noexcept
    {
        return static_cast<AssetTypeUINT>((raw & kHandleTypeMask) >> kHandleTypeShift);
    }

    constexpr std::uint32_t raw_generation_of(std::uint64_t raw) noexcept
    {
        return static_cast<std::uint32_t>((raw & kHandleGenerationMask) >> kHandleGenerationShift);
    }

    constexpr std::uint32_t raw_slot_of(std::uint64_t raw) noexcept
    {
        return static_cast<std::uint32_t>((raw & kHandleSlotMask) >> kHandleSlotShift);
    }

    constexpr bool handle_bits_roundtrip(std::uint32_t type_code, std::uint32_t generation, std::uint32_t slot) noexcept
    {
        const std::uint64_t raw = pack_handle_bits(type_code, generation, slot);
        return raw_type_of(raw) == type_code
            && raw_generation_of(raw) == generation
            && raw_slot_of(raw) == slot;
    }

    // 首合法组合：type = 1（Blob）、generation = 1、slot = 0
    static_assert(handle_bits_roundtrip(1, 1, 0), "首合法句柄组合必须编码往返一致");
    // 末合法组合：type = 0xFFE、generation = 0x0FFFFFFF、slot = 0x00FFFFFF
    static_assert(handle_bits_roundtrip(0x0FFE, kAssetHandleMaxGeneration, kAssetHandleMaxSlot), "末合法句柄组合必须编码往返一致");
    // 全 1 位型必须恰好等于 Common::Handle 的无效哨兵（type 域 0xFFF 保留，因此不对应合法句柄）
    static_assert(pack_handle_bits(kAssetHandleMaxTypeCode, kAssetHandleMaxGeneration, kAssetHandleMaxSlot) == static_cast<std::uint64_t>(-1),
                  "全 1 位型必须等于 Common::Handle 的无效哨兵");
    static_assert(handle_bits_roundtrip(1, 1, 0) && kTypeCodeCount == (1u << kTypeCodeBits), "类型编号位数必须与类型池数组维度一致");
} // namespace ID::Asset::Detail
