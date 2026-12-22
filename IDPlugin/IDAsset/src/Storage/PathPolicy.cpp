#include "Storage/PathPolicy.hpp"

#include <cstddef>
#include <cstring>

#include "Types/TextValidate.hpp"

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#else
    #include <sys/stat.h>
    #include <sys/types.h>
#endif

/**
 *  IDAsset 内部：挂载根、相对路径与写出路径的纯语法检查、UTF-8→宽字符转换与根目录检查
 *  （不含逐段重解析点检查，后者在 Storage/FileSource.cpp 里与实际路径拼接一起完成）。
 */

namespace ID::Asset::Storage
{
    namespace
    {
        bool is_separator(char ch) noexcept
        {
            return ch == '/' || ch == '\\';
        }

        bool is_valid_utf8_string(std::string_view text) noexcept
        {
            if (text.empty())
            {
                return true;
            }
            return Types::is_valid_utf8(reinterpret_cast<const std::byte*>(text.data()), text.size());
        }

        bool is_control_character(char ch) noexcept
        {
            const unsigned char value = static_cast<unsigned char>(ch);
            return value < 0x20u || value == 0x7Fu;
        }

#if defined(_WIN32)
        bool is_reserved_device_component(std::string_view segment) noexcept
        {
            // 取第一个 '.' 前的基名，忽略大小写与尾部空格
            std::size_t base_length = 0;
            while (base_length < segment.size() && segment[base_length] != '.')
            {
                ++base_length;
            }
            while (base_length > 0 && segment[base_length - 1] == ' ')
            {
                --base_length;
            }
            if (base_length == 0)
            {
                return false;
            }

            char base[16] = {};
            if (base_length >= sizeof(base))
            {
                return false;
            }
            for (std::size_t index = 0; index < base_length; ++index)
            {
                char ch = segment[index];
                if (ch >= 'a' && ch <= 'z')
                {
                    ch = static_cast<char>(ch - 'a' + 'A');
                }
                base[index] = ch;
            }

            if (std::strcmp(base, "CON") == 0 || std::strcmp(base, "PRN") == 0
                || std::strcmp(base, "AUX") == 0 || std::strcmp(base, "NUL") == 0)
            {
                return true;
            }
            if (base_length == 4 && base[1] == 'O' && base[2] == 'M'
                && base[3] >= '1' && base[3] <= '9' && base[0] == 'C')
            {
                return true;
            }
            if (base_length == 4 && base[0] == 'L' && base[1] == 'P' && base[2] == 'T'
                && base[3] >= '1' && base[3] <= '9')
            {
                return true;
            }
            return false;
        }

        bool is_absolute_root_syntax(std::string_view root) noexcept
        {
            // 盘符绝对路径：X:\ 或 X:/；UNC：以 \\ 开头的共享前缀（要求 server 与 share 都非空）
            if (root.size() >= 3
                && ((root[0] >= 'A' && root[0] <= 'Z') || (root[0] >= 'a' && root[0] <= 'z'))
                && root[1] == ':'
                && is_separator(root[2]))
            {
                return true;
            }
            if (root.size() >= 5 && root[0] == '\\' && root[1] == '\\')
            {
                if (root[2] == '?' || root[2] == '.')
                {
                    return false;       // 拒绝 \\?\ 与 \\.\ 设备/长路径前缀
                }
                std::size_t index = 2;
                std::size_t server_begin = index;
                while (index < root.size() && root[index] != '\\' && root[index] != '/')
                {
                    ++index;
                }
                if (index == server_begin)
                {
                    return false;
                }
                if (index >= root.size())
                {
                    return false;
                }
                ++index;
                const std::size_t share_begin = index;
                while (index < root.size() && root[index] != '\\' && root[index] != '/')
                {
                    ++index;
                }
                return index > share_begin;
            }
            return false;
        }

        std::size_t absolute_prefix_length(std::string_view path) noexcept
        {
            if (path.size() >= 3 && path[1] == ':' && is_separator(path[2]))
            {
                return 3;
            }
            if (path.size() >= 5 && path[0] == '\\' && path[1] == '\\')
            {
                std::size_t index = 2;
                while (index < path.size() && !is_separator(path[index]))
                {
                    ++index;
                }
                if (index < path.size())
                {
                    ++index;        // 跳过分隔符
                    const std::size_t share_begin = index;
                    while (index < path.size() && !is_separator(path[index]))
                    {
                        ++index;
                    }
                    if (index > share_begin)
                    {
                        if (index < path.size() && is_separator(path[index]))
                        {
                            ++index;    // 跳过共享名后的分隔符，返回文件组件起点
                        }
                        return index;
                    }
                }
            }
            return 0;
        }
#else
        bool is_absolute_root_syntax(std::string_view root) noexcept
        {
            return !root.empty() && root[0] == '/';
        }

        std::size_t absolute_prefix_length(std::string_view path) noexcept
        {
            return (!path.empty() && path[0] == '/') ? 1u : 0u;
        }
#endif

        // 检查根前缀之后的写路径组件；返回 false 表示非法
        bool validate_write_path_components(std::string_view path) noexcept
        {
            const std::size_t prefix = absolute_prefix_length(path);
            if (prefix == 0 || prefix >= path.size())
            {
                return false;
            }
            if (is_control_character(path.back()) || is_separator(path.back()))
            {
                return false;
            }

            std::size_t index = prefix;
            while (index < path.size())
            {
                const std::size_t begin = index;
                while (index < path.size() && !is_separator(path[index]))
                {
                    const char ch = path[index];
                    if (is_control_character(ch) || ch == ':' || ch == '<' || ch == '>' || ch == '"'
                        || ch == '|' || ch == '?' || ch == '*')
                    {
                        return false;
                    }
                    ++index;
                }
                const std::size_t length = index - begin;
                if (length == 0 || length > kMaxPathComponentBytes)
                {
                    return false;
                }
                const std::string_view segment = path.substr(begin, length);
                if (segment == "." || segment == "..")
                {
                    return false;
                }
#if defined(_WIN32)
                const char last = segment.back();
                if (last == '.' || last == ' ' || is_reserved_device_component(segment))
                {
                    return false;
                }
#endif
                if (index < path.size())
                {
                    ++index;        // 跳过分隔符
                    if (index == path.size())
                    {
                        return false;   // 末尾分隔符
                    }
                }
            }
            return true;
        }
    } // namespace

#if defined(_WIN32)
    bool utf8_to_wide_path(std::string_view utf8, wchar_t* out, std::size_t capacity, std::size_t& out_length) noexcept
    {
        out_length = 0;
        if (out == nullptr || capacity == 0 || !is_valid_utf8_string(utf8))
        {
            return false;
        }
        if (utf8.empty())
        {
            out[0] = L'\0';
            return true;
        }
        if (utf8.size() >= static_cast<std::size_t>(0x7FFFFFFF))
        {
            return false;
        }
        const int input_length = static_cast<int>(utf8.size());
        const int capacity_int = capacity > 0x7FFFFFFFu ? 0x7FFFFFFF : static_cast<int>(capacity);
        const int converted = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
            utf8.data(), input_length, out, capacity_int);
        if (converted <= 0)
        {
            return false;
        }
        if (static_cast<std::size_t>(converted) >= capacity)
        {
            return false;
        }
        out[converted] = L'\0';
        out_length = static_cast<std::size_t>(converted);
        return true;
    }
#endif

    bool is_valid_mount_root(std::string_view root_path) noexcept
    {
        if (root_path.empty() || root_path.size() >= kMaxMountPathBytes - 1)
        {
            return false;
        }
        if (!is_valid_utf8_string(root_path))
        {
            return false;
        }
        if (root_path.find('\0') != std::string_view::npos)
        {
            return false;
        }
        for (const char ch : root_path)
        {
            if (is_control_character(ch))
            {
                return false;
            }
        }
        return is_absolute_root_syntax(root_path);
    }

    bool is_valid_relative_path(std::string_view relative_path) noexcept
    {
        if (relative_path.empty())
        {
            return false;
        }
        if (relative_path.size() > kMaxResolvedPathBytes)
        {
            return false;
        }
        if (!is_valid_utf8_string(relative_path))
        {
            return false;
        }
        if (relative_path.find('\0') != std::string_view::npos)
        {
            return false;
        }
        if (is_separator(relative_path.front()))
        {
            return false;       // 绝对路径或 UNC 前缀
        }

        const std::size_t total = relative_path.size();
        std::size_t index = 0;
        while (index < total)
        {
            const std::size_t segment_begin = index;
            while (index < total && !is_separator(relative_path[index]))
            {
                const char ch = relative_path[index];
                if (is_control_character(ch))
                {
                    return false;
                }
                if (ch == ':' || ch == '<' || ch == '>' || ch == '"' || ch == '|' || ch == '?' || ch == '*')
                {
                    return false;       // 盘符前缀、NTFS ADS 或跨平台保留字符
                }
                ++index;
            }

            const std::size_t segment_length = index - segment_begin;
            if (segment_length == 0 || segment_length > kMaxPathComponentBytes)
            {
                return false;           // 空组件、连续分隔符、尾部分隔符或过长组件
            }

            const std::string_view segment = relative_path.substr(segment_begin, segment_length);
            if (segment == "." || segment == "..")
            {
                return false;
            }

#if defined(_WIN32)
            const char last = segment.back();
            if (last == '.' || last == ' ' || is_reserved_device_component(segment))
            {
                return false;           // Win32 会裁掉尾部点/空格；设备名不得作为文件组件
            }
#endif

            if (index < total)
            {
                ++index;                // 跳过分隔符
                if (index == total)
                {
                    return false;       // 末尾分隔符
                }
            }
        }
        return true;
    }

    bool is_valid_write_path(std::string_view path) noexcept
    {
        if (path.empty() || path.size() >= kMaxWritePathBytes - 1)
        {
            return false;
        }
        if (!is_valid_utf8_string(path))
        {
            return false;
        }
        if (path.find('\0') != std::string_view::npos)
        {
            return false;
        }
        if (!is_absolute_root_syntax(path))
        {
            return false;
        }
        return validate_write_path_components(path);
    }

    bool is_path_under_root(std::string_view path, std::string_view root) noexcept
    {
        if (path.empty() || root.empty())
        {
            return false;
        }
        // 去掉根尾部分隔符（保留根前缀本身）
        while (root.size() > 1 && is_separator(root.back()))
        {
            if (root.size() == 3 && root[1] == ':')
            {
                break;
            }
            root.remove_suffix(1);
        }

        const auto ch_equal = [](char a, char b) noexcept
        {
#if defined(_WIN32)
            if (a >= 'a' && a <= 'z')
            {
                a = static_cast<char>(a - 'a' + 'A');
            }
            if (b >= 'a' && b <= 'z')
            {
                b = static_cast<char>(b - 'a' + 'A');
            }
#endif
            return a == b;
        };

        if (path.size() < root.size())
        {
            return false;
        }
        for (std::size_t index = 0; index < root.size(); ++index)
        {
            const char left = path[index];
            const char right = root[index];
            if (is_separator(left) && is_separator(right))
            {
                continue;
            }
            if (!ch_equal(left, right))
            {
                return false;
            }
        }
        if (path.size() == root.size())
        {
            return true;
        }
        // 盘符根（"X://" / "X:/"）与 POSIX 根（"/"）本身以分隔符结尾：
        // 已匹配根前缀的任何更长子路径都在根之下，不能再要求下一个字符是分隔符。
        if (is_separator(root.back()))
        {
            return true;
        }
        return is_separator(path[root.size()]);
    }

    bool is_existing_directory(std::string_view root_path) noexcept
    {
        if (!is_valid_mount_root(root_path))
        {
            return false;
        }

#if defined(_WIN32)
        wchar_t wide[kMaxMountPathBytes + 2] = {};
        std::size_t length = 0;
        if (!utf8_to_wide_path(root_path, wide, sizeof(wide) / sizeof(wide[0]), length))
        {
            return false;
        }
        (void)length;
        const DWORD attributes = ::GetFileAttributesW(wide);
        if (attributes == INVALID_FILE_ATTRIBUTES)
        {
            return false;
        }
        return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
        char buffer[kMaxMountPathBytes];
        std::memcpy(buffer, root_path.data(), root_path.size());
        buffer[root_path.size()] = '\0';
        struct stat info{};
        if (::stat(buffer, &info) != 0)
        {
            return false;
        }
        return S_ISDIR(info.st_mode);
#endif
    }
} // namespace ID::Asset::Storage
