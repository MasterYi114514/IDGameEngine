#include "Types/Media/MediaCommon.hpp"

/**
 *  IDAsset 内部：媒体公共原语实现（f32 → binary16 半精度转换）。
 */

namespace ID::Asset::Detail
{
    std::uint16_t float_to_half_bits(float value) noexcept
    {
        const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
        const std::uint32_t sign = bits & 0x8000'0000u;
        const std::uint32_t magnitude = bits & 0x7FFF'FFFFu;
        if (magnitude >= 0x7F80'0000u)
        {
            return 0;                                   // NaN 与 ±Inf 收敛为 0
        }
        if (magnitude < 0x3880'0000u)
        {
            return static_cast<std::uint16_t>(sign >> 16);      // 小于 2^-14 的幅值归零
        }
        if (magnitude >= 0x4780'0000u)
        {
            return static_cast<std::uint16_t>((sign >> 16) | 0x7BFFu);  // 饱和到最大有限半精度值
        }

        // 统一右移 13 位并按最近偶数舍入；半精度偏移与 f32 的指数偏移差为 (127 - 15) << 10
        constexpr std::uint32_t kExponentBiasShift = (127u - 15u) << 10;
        const std::uint32_t shifted = magnitude >> 13;
        const std::uint32_t remainder = magnitude & 0x1FFFu;
        std::uint32_t rounded = shifted;
        if (remainder > 0x1000u || (remainder == 0x1000u && (shifted & 1u) != 0u))
        {
            ++rounded;
        }
        if (rounded > kExponentBiasShift + 0x7BFFu)
        {
            return static_cast<std::uint16_t>((sign >> 16) | 0x7BFFu);  // 舍入进位到无穷时同样饱和
        }
        const std::uint32_t half_bits = rounded - kExponentBiasShift;
        return static_cast<std::uint16_t>((sign >> 16) | half_bits);
    }
} // namespace ID::Asset::Detail
