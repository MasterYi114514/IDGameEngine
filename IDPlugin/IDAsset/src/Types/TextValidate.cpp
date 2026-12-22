#include "Types/TextValidate.hpp"

#include "Core/Core.hpp"

/**
 *  IDAsset 内部：Text 内容策略实现（严格 UTF-8 校验与首部 BOM 长度）。
 *
 *  UTF-8 规则（RFC 3629）：
 *  - 1 字节：00..7F；
 *  - 2 字节：C2..DF + 80..BF（C0/C1 属过长编码，拒绝）；
 *  - 3 字节：E0 A0..BF 80..BF / E1..EC 80..BF 80..BF / ED 80..9F 80..BF（拒绝代理区）/
 *            EE..EF 80..BF 80..BF；
 *  - 4 字节：F0 90..BF 80..BF 80..BF / F1..F3 80..BF 80..BF 80..BF /
 *            F4 80..8F 80..BF 80..BF（拒绝超过 U+10FFFF）；
 *  - 其它引导字节（80..C1、F5..FF）与截断序列一律拒绝。
 */

namespace ID::Asset::Types
{
    namespace
    {
        ID_FORCEINLINE bool is_continuation(unsigned char value) noexcept
        {
            return (value & 0xC0u) == 0x80u;
        }
    } // namespace

    bool is_valid_utf8(const std::byte* data, std::size_t size) noexcept
    {
        if (size == 0)
        {
            return true;
        }
        if (data == nullptr)
        {
            return false;
        }

        const unsigned char* bytes = reinterpret_cast<const unsigned char*>(data);
        std::size_t index = 0;
        while (index < size)
        {
            const unsigned char lead = bytes[index];
            if (lead < 0x80u)
            {
                ++index;
                continue;
            }

            std::size_t trailing = 0;
            unsigned char second_min = 0x80u;
            unsigned char second_max = 0xBFu;

            if (lead >= 0xC2u && lead <= 0xDFu)
            {
                trailing = 1;
            }
            else if (lead == 0xE0u)
            {
                trailing = 2;
                second_min = 0xA0u;
            }
            else if (lead >= 0xE1u && lead <= 0xECu)
            {
                trailing = 2;
            }
            else if (lead == 0xEDu)
            {
                trailing = 2;
                second_max = 0x9Fu;
            }
            else if (lead >= 0xEEu && lead <= 0xEFu)
            {
                trailing = 2;
            }
            else if (lead == 0xF0u)
            {
                trailing = 3;
                second_min = 0x90u;
            }
            else if (lead >= 0xF1u && lead <= 0xF3u)
            {
                trailing = 3;
            }
            else if (lead == 0xF4u)
            {
                trailing = 3;
                second_max = 0x8Fu;
            }
            else
            {
                return false;       // 80..C1、F5..FF 均非法
            }

            if (size - index <= trailing)
            {
                return false;       // 截断序列
            }

            const unsigned char second = bytes[index + 1];
            if (second < second_min || second > second_max)
            {
                return false;
            }

            for (std::size_t k = 2; k <= trailing; ++k)
            {
                if (!is_continuation(bytes[index + k]))
                {
                    return false;
                }
            }

            index += trailing + 1;
        }
        return true;
    }

    std::size_t utf8_bom_length(const std::byte* data, std::size_t size) noexcept
    {
        if (data == nullptr || size < kUtf8BomLength)
        {
            return 0;
        }

        const unsigned char* bytes = reinterpret_cast<const unsigned char*>(data);
        if (bytes[0] == 0xEFu && bytes[1] == 0xBBu && bytes[2] == 0xBFu)
        {
            return kUtf8BomLength;
        }
        return 0;
    }
} // namespace ID::Asset::Types
