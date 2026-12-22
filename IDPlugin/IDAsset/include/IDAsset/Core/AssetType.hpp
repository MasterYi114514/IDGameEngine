#pragma once

#include <cstdint>
#include <type_traits>

#include "Core/Core.hpp"

/**
 *  语义类型编号（TypeCode）：句柄内的 12 位类型域与内置类型枚举。
 *
 *  取值规则：
 *  - 0 与 0xFFF 保留，不是合法类型编号；
 *  - 1..0x7FF 内置类型，编号固定、不随编译开关重排、不复用旧编号；
 *  - 0x800..0xFFE 扩展类型。
 *  - 当前已实现的内置类型：Blob（1）、Text（2）、Document（3）、DataTable（4）、Mesh（6）、Model（7）、
 *    Texture（8）、Material（9）、AudioClip（26）；媒体类型由媒体内置注册钩子登记，其余编号属于尚未
 *    落地的阶段，不在此提前定义同名枚举项。
 *  - 编号只用于本次接口版本内的运行期句柄与类型池索引，不写入持久格式，不依赖枚举顺序或 RTTI。
 */

namespace ID::Asset
{
    using AssetTypeUINT = std::uint16_t;

    enum class AssetType : AssetTypeUINT
    {
        Blob        = 1,
        Text        = 2,
        Document    = 3,
        DataTable   = 4,
        Mesh        = 6,
        Model       = 7,
        Texture     = 8,
        Material    = 9,
        AudioClip   = 26,
    };

    static_assert(sizeof(AssetType) == sizeof(AssetTypeUINT), "AssetType 的底层类型必须与类型编号同宽");

    inline constexpr std::uint32_t  kTypeCodeBits           = 12;
    inline constexpr std::uint32_t  kTypeCodeCount          = 1u << kTypeCodeBits;     // 4096 个编号槽位
    inline constexpr AssetTypeUINT  kTypeCodeNone           = 0;                        // 保留：无类型/无效
    inline constexpr AssetTypeUINT  kTypeCodeReservedMax    = 0x0FFF;                   // 保留：全 1 编号
    inline constexpr AssetTypeUINT  kBuiltinTypeCodeFirst   = 0x0001;
    inline constexpr AssetTypeUINT  kBuiltinTypeCodeLast    = 0x07FF;
    inline constexpr AssetTypeUINT  kExtensionTypeCodeFirst = 0x0800;
    inline constexpr AssetTypeUINT  kExtensionTypeCodeLast  = 0x0FFE;

    ID_FORCEINLINE constexpr AssetTypeUINT to_asset_type_uint(AssetType type) noexcept
    {
        return static_cast<AssetTypeUINT>(type);
    }

    ID_FORCEINLINE constexpr bool is_valid_type_code(AssetTypeUINT code) noexcept
    {
        return code >= kBuiltinTypeCodeFirst && code <= kExtensionTypeCodeLast;
    }

    ID_FORCEINLINE constexpr bool is_builtin_type_code(AssetTypeUINT code) noexcept
    {
        return code >= kBuiltinTypeCodeFirst && code <= kBuiltinTypeCodeLast;
    }
} // namespace ID::Asset
