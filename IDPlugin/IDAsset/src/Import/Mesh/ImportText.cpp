#include "Import/Mesh/ImportText.hpp"

#include <cstddef>

#include "Core/Core.hpp"

/**
 *  IDAsset 内部：文本解析公共工具实现。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        ID_FORCEINLINE bool is_space(char character) noexcept
        {
            return character == ' ' || character == '\t' || character == '\r';
        }

        std::string_view trim(std::string_view text) noexcept
        {
            std::size_t begin = 0;
            std::size_t end = text.size();
            while (begin < end && is_space(text[begin]))
            {
                ++begin;
            }
            while (end > begin && is_space(text[end - 1]))
            {
                --end;
            }
            return text.substr(begin, end - begin);
        }
    } // namespace

    bool LogicalLineReader::next(std::string_view& line)
    {
        buffer.clear();
        while (cursor < text.size())
        {
            const std::size_t newline = text.find('\n', cursor);
            const std::size_t line_end = (newline == std::string_view::npos) ? text.size() : newline;
            std::string_view physical = text.substr(cursor, line_end - cursor);
            cursor = (newline == std::string_view::npos) ? text.size() : (newline + 1);

            const std::size_t comment = physical.find('#');
            if (comment != std::string_view::npos)
            {
                physical = physical.substr(0, comment);
            }
            physical = trim(physical);
            if (physical.empty())
            {
                continue;
            }

            if (physical.back() == '\\')
            {
                physical.remove_suffix(1);
                physical = trim(physical);
                if (!buffer.empty())
                {
                    buffer.push_back(' ');
                }
                buffer.append(physical);
                continue;
            }

            if (!buffer.empty())
            {
                buffer.push_back(' ');
            }
            buffer.append(physical);
            line = std::string_view(buffer);
            return true;
        }

        if (!buffer.empty())
        {
            line = std::string_view(buffer);
            return true;
        }
        return false;
    }

    std::string_view as_text_skip_bom(std::span<const std::byte> bytes) noexcept
    {
        if (bytes.empty())
        {
            return {};
        }
        const char* const data = reinterpret_cast<const char*>(bytes.data());
        std::size_t skip = 0;
        if (bytes.size() >= 3 && std::to_integer<unsigned int>(bytes[0]) == 0xEFu
            && std::to_integer<unsigned int>(bytes[1]) == 0xBBu
            && std::to_integer<unsigned int>(bytes[2]) == 0xBFu)
        {
            skip = 3;
        }
        return std::string_view(data + skip, bytes.size() - skip);
    }

    std::string_view statement_keyword(std::string_view line) noexcept
    {
        std::size_t end = 0;
        while (end < line.size() && !is_space(line[end]))
        {
            ++end;
        }
        return line.substr(0, end);
    }

    std::string_view statement_rest(std::string_view line) noexcept
    {
        std::size_t begin = 0;
        while (begin < line.size() && !is_space(line[begin]))
        {
            ++begin;
        }
        while (begin < line.size() && is_space(line[begin]))
        {
            ++begin;
        }
        std::size_t end = line.size();
        while (end > begin && is_space(line[end - 1]))
        {
            --end;
        }
        return line.substr(begin, end - begin);
    }

    std::optional<TokenView> next_token(std::string_view line, std::size_t from) noexcept
    {
        std::size_t begin = from;
        while (begin < line.size() && is_space(line[begin]))
        {
            ++begin;
        }
        if (begin >= line.size())
        {
            return std::nullopt;
        }
        std::size_t end = begin;
        while (end < line.size() && !is_space(line[end]))
        {
            ++end;
        }
        return TokenView{ line.substr(begin, end - begin), end };
    }
} // namespace ID::Asset::Detail
