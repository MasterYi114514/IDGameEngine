#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

/**
 *  语义键与持久格式键的取值约定（TypeKey / LayoutKey / FormatKey / codec 身份）。
 *
 *  - 键是稳定字符串，不依赖 RTTI、编译器签名、枚举顺序或注册顺序；键区分大小写；
 *  - 键字符限定为 ASCII 字母、数字与 `.`、`_`、`-`，长度 1..kMaxKeyBytes 字节；空键不是合法键；
 *  - 内置类型键/布局键/格式键是本文件冻结的常量：`id.blob`、`id.text`、`default`、`idas.v1`；
 *  - 内置默认 codec 身份是 `idasset.idas.v1`（IDAS 默认载荷）与 `idasset.raw.v1`（源文件原样读取），
 *    它们只进入缓存键，不写成用户可注册的 codec（保留给内置默认实现，注册同名视为冲突）。
 */

namespace ID::Asset
{
    inline constexpr std::size_t kMaxKeyBytes         = 63;
    inline constexpr std::size_t kMaxVariantBytes     = 63;
    inline constexpr std::size_t kMaxCodecIdBytes     = 63;
    inline constexpr std::size_t kMaxExtensionBytes   = 31;

    inline constexpr std::string_view kTypeKeyBlob    = "id.blob";
    inline constexpr std::string_view kTypeKeyText    = "id.text";
    inline constexpr std::string_view kLayoutKeyDefault = "default";
    inline constexpr std::string_view kFormatKeyIdasV1  = "idas.v1";
    inline constexpr std::string_view kFormatKeyRawV1   = "raw.v1";
    inline constexpr std::string_view kBuiltinIdasCodecId = "idasset.idas.v1";
    inline constexpr std::string_view kBuiltinRawCodecId  = "idasset.raw.v1";

    inline constexpr std::uint32_t kBuiltinIdasCodecVersion = 1;
    inline constexpr std::uint32_t kBuiltinRawCodecVersion  = 1;
    inline constexpr std::uint32_t kBuiltinSchemaVersion    = 1;

    inline constexpr bool is_key_character(char ch) noexcept
    {
        return (ch >= 'A' && ch <= 'Z')
            || (ch >= 'a' && ch <= 'z')
            || (ch >= '0' && ch <= '9')
            || ch == '.' || ch == '_' || ch == '-';
    }

    /**
     *  @brief 检查键字符串是否合法（TypeKey / LayoutKey / FormatKey / codec 身份共用）
     *  @param key 待检查键
     *  @return 长度 1..kMaxKeyBytes 且全部字符属于 `[A-Za-z0-9._-]` 时返回 true
     */
    inline constexpr bool is_valid_key(std::string_view key) noexcept
    {
        if (key.empty() || key.size() > kMaxKeyBytes)
        {
            return false;
        }
        for (const char ch : key)
        {
            if (!is_key_character(ch))
            {
                return false;
            }
        }
        return true;
    }

    /**
     *  @brief 检查变体键是否合法；空串表示默认变体
     */
    inline constexpr bool is_valid_variant(std::string_view variant) noexcept
    {
        return variant.empty() || (variant.size() <= kMaxVariantBytes && is_valid_key(variant));
    }

    /**
     *  @brief 检查扩展名是否合法（小写、不带点、不含分隔符）
     */
    inline constexpr bool is_valid_extension(std::string_view extension) noexcept
    {
        if (extension.empty() || extension.size() > kMaxExtensionBytes)
        {
            return false;
        }
        for (const char ch : extension)
        {
            const bool is_lower = (ch >= 'a' && ch <= 'z');
            const bool is_digit = (ch >= '0' && ch <= '9');
            if (!is_lower && !is_digit && ch != '_' && ch != '-')
            {
                return false;
            }
        }
        return true;
    }
} // namespace ID::Asset
