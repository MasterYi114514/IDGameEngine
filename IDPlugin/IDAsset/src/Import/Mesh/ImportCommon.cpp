#include "Import/Mesh/ImportCommon.hpp"

#include <charconv>
#include <cfloat>
#include <cmath>
#include <limits>
#include <system_error>

#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：导入公共工具实现（相对引用路径规范化与严格数值记号解析）。
 *
 *  数值解析使用 `std::from_chars`（与 locale 无关），只接受完整记号；非有限值视为非法数据。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        // 把 base 与 reference 拆成组件并合并；`.` 与 `..` 按词法解析，越出根返回 false
        bool resolve_components(std::string_view base_dir, std::string_view reference, std::string& out_path)
        {
            std::vector<std::string_view> components;
            const auto append_path = [&components](std::string_view path) -> bool
            {
                if (path.empty())
                {
                    return true;
                }
                std::size_t start = 0;
                while (start <= path.size())
                {
                    const std::size_t separator = path.find_first_of("/\\", start);
                    const std::size_t end = (separator == std::string_view::npos) ? path.size() : separator;
                    const std::string_view component = path.substr(start, end - start);
                    if (component.empty())
                    {
                        return false;
                    }
                    if (component == ".")
                    {
                        // 词法跳过
                    }
                    else if (component == "..")
                    {
                        if (components.empty())
                        {
                            return false;       // 越出根目录
                        }
                        components.pop_back();
                    }
                    else
                    {
                        if (component.find(':') != std::string_view::npos
                            || component.find('\0') != std::string_view::npos)
                        {
                            return false;
                        }
                        components.push_back(component);
                    }
                    if (separator == std::string_view::npos)
                    {
                        break;
                    }
                    start = separator + 1;
                }
                return true;
            };

            if (!append_path(base_dir) || !append_path(reference))
            {
                return false;
            }
            if (components.empty())
            {
                return false;
            }

            out_path.clear();
            for (std::size_t i = 0; i < components.size(); ++i)
            {
                if (i != 0)
                {
                    out_path.push_back('/');
                }
                out_path.append(components[i]);
            }
            return true;
        }
    } // namespace

    std::string_view parent_directory_of(std::string_view path) noexcept
    {
        const std::size_t position = path.find_last_of("/\\");
        if (position == std::string_view::npos)
        {
            return {};
        }
        return path.substr(0, position);
    }

    std::optional<std::string> resolve_relative_reference(std::string_view base_dir, std::string_view reference)
    {
        if (reference.empty())
        {
            return std::nullopt;
        }
        if (reference.front() == '/' || reference.front() == '\\')
        {
            return std::nullopt;        // 绝对路径引用不支持
        }
        if (reference.find(':') != std::string_view::npos || reference.find('\0') != std::string_view::npos)
        {
            return std::nullopt;        // 盘符/ADS 或嵌入 NUL
        }

        std::string resolved;
        if (!resolve_components(base_dir, reference, resolved))
        {
            return std::nullopt;
        }
        if (resolved.size() > Storage::kMaxResolvedPathBytes || !Storage::is_valid_relative_path(resolved))
        {
            return std::nullopt;
        }
        return resolved;
    }

    std::optional<double> parse_double_token(std::string_view token)
    {
        if (token.empty())
        {
            return std::nullopt;
        }
        if (token.front() == '+')
        {
            token.remove_prefix(1);
        }
        if (token.empty())
        {
            return std::nullopt;
        }

        double value = 0.0;
        const char* const first = token.data();
        const char* const last = token.data() + token.size();
        const std::from_chars_result result = std::from_chars(first, last, value, std::chars_format::general);
        if (result.ec != std::errc{} || result.ptr != last)
        {
            return std::nullopt;
        }
        if (!std::isfinite(value))
        {
            return std::nullopt;        // 拒绝 inf / nan
        }
        return value;
    }

    std::optional<float> parse_float_token(std::string_view token)
    {
        const std::optional<double> wide = parse_double_token(token);
        if (!wide)
        {
            return std::nullopt;
        }
        if (std::abs(*wide) > static_cast<double>(FLT_MAX))
        {
            return std::nullopt;
        }
        const float value = static_cast<float>(*wide);
        if (!std::isfinite(value))
        {
            return std::nullopt;
        }
        return value;
    }

    std::optional<std::int64_t> parse_int_token(std::string_view token)
    {
        if (token.empty())
        {
            return std::nullopt;
        }
        if (token.front() == '+')
        {
            token.remove_prefix(1);
        }
        if (token.empty())
        {
            return std::nullopt;
        }

        std::int64_t value = 0;
        const char* const first = token.data();
        const char* const last = token.data() + token.size();
        const std::from_chars_result result = std::from_chars(first, last, value);
        if (result.ec != std::errc{} || result.ptr != last)
        {
            return std::nullopt;
        }
        return value;
    }
} // namespace ID::Asset::Detail
