#pragma once

#include <cstdint>
#include <type_traits>

#include "Core/Core.hpp"
#include "IDHandle.hpp"
#include "IDAsset/Core/AssetType.hpp"

/**
 *  64 位弱引用句柄（AssetHandle，设计 §3.3）：
 *
 *   63              52 51                          24 23                     0
 *   +-----------------+------------------------------+------------------------+
 *   | type : 12       | generation : 28              | slot : 24              |
 *   +-----------------+------------------------------+------------------------+
 *
 *  不变量：
 *  1. 只有 `AssetManager` 是 `Common::Handle` 的 Factory，有效句柄只能由 Manager 发放；外部只能默认
 *     构造无效值或复制已有句柄，不能从整数拼出句柄。
 *  2. 全 1 位型（type=0xFFF、generation=全 1、slot=全 1）是 `Common::Handle` 的无效哨兵；type 的
 *     0 与 0xFFF 保留，因此该位型不对应任何合法句柄。
 *  3. `slot` 是该类型内的可复用序号（0..0xFFFFFF，每类编码上限 16,777,216），不是 dense 下标；
 *     `generation` 为 1..0x0FFFFFFF。达到最大代数的槽永久退役，绝不回绕。
 *  4. `type_of/slot_of/generation_of` 只做掩码与移位，不查 Manager，也不证明资源存活；
 *     无效句柄必须先判 `is_valid()`。
 *  5. 句柄只在本次接口版本的运行期有效：不保存到文件、存档或网络协议，不跨 DLL 重载使用。
 */

namespace ID::Asset
{
    class AssetManager;

    using AssetHandleUINT = std::uint64_t;
    using AssetHandle = Common::Handle<AssetHandleUINT, AssetManager>;

    static_assert(sizeof(AssetHandle) == sizeof(AssetHandleUINT), "AssetHandle 必须恰好 8 字节，否则按值传递与位编码契约失效");
    static_assert(std::is_trivially_copyable_v<AssetHandle>, "AssetHandle 必须可平凡复制，否则不能跨模块按值传递");

    inline constexpr std::uint32_t  kHandleSlotBits         = 24;
    inline constexpr std::uint32_t  kHandleGenerationBits   = 28;
    inline constexpr std::uint32_t  kHandleTypeBits         = 12;
    inline constexpr std::uint32_t  kHandleSlotShift        = 0;
    inline constexpr std::uint32_t  kHandleGenerationShift  = 24;
    inline constexpr std::uint32_t  kHandleTypeShift        = 52;

    inline constexpr AssetHandleUINT kHandleSlotMask = (AssetHandleUINT{1} << kHandleSlotBits) - 1;
    inline constexpr AssetHandleUINT kHandleGenerationMask =
        ((AssetHandleUINT{1} << kHandleGenerationBits) - 1) << kHandleGenerationShift;
    inline constexpr AssetHandleUINT kHandleTypeMask =
        ((AssetHandleUINT{1} << kHandleTypeBits) - 1) << kHandleTypeShift;

    static_assert((kHandleSlotMask & kHandleGenerationMask) == 0, "槽号与代数掩码必须互斥");
    static_assert((kHandleSlotMask & kHandleTypeMask) == 0, "槽号与类型掩码必须互斥");
    static_assert((kHandleGenerationMask & kHandleTypeMask) == 0, "代数与类型掩码必须互斥");
    static_assert((kHandleSlotMask | kHandleGenerationMask | kHandleTypeMask) == ~(AssetHandleUINT{0}),
                  "三个域必须恰好覆盖 64 位，不允许未编码的位");

    inline constexpr std::uint32_t  kAssetHandleMaxSlot         = static_cast<std::uint32_t>(kHandleSlotMask);        // 0x00FFFFFF
    inline constexpr std::uint32_t  kAssetHandleMaxGeneration   = static_cast<std::uint32_t>(kHandleGenerationMask >> kHandleGenerationShift); // 0x0FFFFFFF
    inline constexpr AssetTypeUINT  kAssetHandleMaxTypeCode     = static_cast<AssetTypeUINT>(kHandleTypeMask >> kHandleTypeShift);             // 0x0FFF

    /**
     *  @brief 取句柄的类型域（12 位）
     *  @param handle 句柄；可为无效句柄（此时返回 0xFFF，调用前应先判 `is_valid()`）
     *  @note 只解码字段，不查 Manager，也不证明资源存活
     */
    ID_FORCEINLINE constexpr AssetTypeUINT type_of(AssetHandle handle) noexcept
    {
        return static_cast<AssetTypeUINT>((handle.get_id() & kHandleTypeMask) >> kHandleTypeShift);
    }

    /**
     *  @brief 取句柄的类型内槽号（24 位）
     *  @param handle 句柄；可为无效句柄
     *  @note 只解码字段，不查 Manager；槽号不是 dense 下标，不证明槽位已分配或存活
     */
    ID_FORCEINLINE constexpr std::uint32_t slot_of(AssetHandle handle) noexcept
    {
        return static_cast<std::uint32_t>((handle.get_id() & kHandleSlotMask) >> kHandleSlotShift);
    }

    /**
     *  @brief 取句柄的槽代数（28 位）
     *  @param handle 句柄；可为无效句柄
     *  @note 只解码字段，不查 Manager，也不证明资源存活
     */
    ID_FORCEINLINE constexpr std::uint32_t generation_of(AssetHandle handle) noexcept
    {
        return static_cast<std::uint32_t>((handle.get_id() & kHandleGenerationMask) >> kHandleGenerationShift);
    }
} // namespace ID::Asset
