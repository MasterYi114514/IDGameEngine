#include "Import/Gltf/GltfCommon.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "IDAssetLifeCycle.hpp"

/**
 *  IDAsset 内部：glTF URI 百分号解码与 data URI base64 解码。
 *
 *  - 只支持 glTF buffer 需要的 `;base64` 形式 data URI；非 base64 或其它形式显式 `InvalidData`；
 *  - base64 先按四字符分组计算解码后长度并对照上限，再一次性分配，避免恶意长度撑爆内存；
 *  - 填充 `=` 只允许出现在末组尾部，非字母表字符一律拒绝。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr int kInvalidBase64 = -1;

        int base64_value(char ch) noexcept
        {
            if (ch >= 'A' && ch <= 'Z')
            {
                return static_cast<int>(ch - 'A');
            }
            if (ch >= 'a' && ch <= 'z')
            {
                return static_cast<int>(ch - 'a') + 26;
            }
            if (ch >= '0' && ch <= '9')
            {
                return static_cast<int>(ch - '0') + 52;
            }
            if (ch == '+')
            {
                return 62;
            }
            if (ch == '/')
            {
                return 63;
            }
            return kInvalidBase64;
        }

        int hex_value(char ch) noexcept
        {
            if (ch >= '0' && ch <= '9')
            {
                return static_cast<int>(ch - '0');
            }
            if (ch >= 'A' && ch <= 'F')
            {
                return static_cast<int>(ch - 'A') + 10;
            }
            if (ch >= 'a' && ch <= 'f')
            {
                return static_cast<int>(ch - 'a') + 10;
            }
            return -1;
        }
    } // namespace

    bool percent_decode_uri(std::string_view uri, std::string& out)
    {
        out.clear();
        out.reserve(uri.size());
        for (std::size_t index = 0; index < uri.size(); ++index)
        {
            const char ch = uri[index];
            if (ch != '%')
            {
                out.push_back(ch);
                continue;
            }
            if (uri.size() - index < 3u)
            {
                return false;
            }
            const int high = hex_value(uri[index + 1u]);
            const int low = hex_value(uri[index + 2u]);
            if (high < 0 || low < 0)
            {
                return false;
            }
            out.push_back(static_cast<char>((high << 4) | low));
            index += 2u;
        }
        return true;
    }

    AssetError decode_base64_data_uri(std::string_view uri, std::uint64_t max_decoded_bytes,
                                      std::vector<std::byte>& out)
    {
        out.clear();
        constexpr std::string_view kPrefix = "data:";
        if (uri.size() <= kPrefix.size() || uri.compare(0, kPrefix.size(), kPrefix) != 0)
        {
            set_error_text("glTF 导入：data URI 缺少 data: 前缀");
            return AssetError::InvalidData;
        }
        const std::size_t comma = uri.find(',', kPrefix.size());
        if (comma == std::string_view::npos)
        {
            set_error_text("glTF 导入：data URI 缺少逗号分隔");
            return AssetError::InvalidData;
        }
        const std::string_view header = uri.substr(kPrefix.size(), comma - kPrefix.size());
        if (header.find(";base64") == std::string_view::npos)
        {
            set_error_text("glTF 导入：buffer 的 data URI 必须是 base64 编码");
            return AssetError::InvalidData;
        }
        const std::string_view payload = uri.substr(comma + 1u);
        if (payload.empty() || (payload.size() % 4u) != 0)
        {
            set_error_text("glTF 导入：base64 长度非法");
            return AssetError::InvalidData;
        }

        std::uint32_t padding = 0;
        if (payload[payload.size() - 1u] == '=')
        {
            padding = 1;
            if (payload[payload.size() - 2u] == '=')
            {
                padding = 2;
            }
        }
        const std::uint64_t groups = payload.size() / 4u;
        const std::uint64_t decoded_bytes = groups * 3u - padding;
        if (decoded_bytes > max_decoded_bytes)
        {
            set_error_text("glTF 导入：data URI 解码后字节数超过配额");
            return AssetError::OutOfBudget;
        }

        out.resize(static_cast<std::size_t>(decoded_bytes));
        std::size_t destination = 0;
        for (std::uint64_t group = 0; group < groups; ++group)
        {
            const bool is_last = (group + 1u == groups);
            std::uint32_t accum = 0;
            for (std::uint32_t slot = 0; slot < 4u; ++slot)
            {
                const char ch = payload[static_cast<std::size_t>(group * 4u + slot)];
                int value = 0;
                if (ch == '=')
                {
                    if (!is_last || slot < 4u - padding)
                    {
                        set_error_text("glTF 导入：base64 填充字符位置非法");
                        return AssetError::InvalidData;
                    }
                    value = 0;
                }
                else
                {
                    value = base64_value(ch);
                    if (value == kInvalidBase64)
                    {
                        set_error_text("glTF 导入：base64 含非法字符");
                        return AssetError::InvalidData;
                    }
                }
                accum = (accum << 6) | static_cast<std::uint32_t>(value);
            }
            // 只有末组携带填充；非末组恒为 3 字节
            const std::uint32_t group_padding = is_last ? padding : 0u;
            out[destination] = static_cast<std::byte>((accum >> 16) & 0xFFu);
            ++destination;
            if (group_padding <= 1u)
            {
                out[destination] = static_cast<std::byte>((accum >> 8) & 0xFFu);
                ++destination;
            }
            if (group_padding == 0u)
            {
                out[destination] = static_cast<std::byte>(accum & 0xFFu);
                ++destination;
            }
        }
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
