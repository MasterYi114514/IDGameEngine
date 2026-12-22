#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetResult.hpp"

/**
 *  资产源（AssetSource）：散文件与包内区间共用的有界随机读取接口，以及目录与包共用的规范相对路径规则。
 *
 *  - 只读：`open_file` 打开一个绝对路径的常规文件、记录长度并受 `max_bytes` 预算约束；包内条目的
 *    读取范围由 `AssetPackage::open_source` 创建（本头只前向声明 `AssetPackage`，不反向依赖包协议）；
 *  - 按范围读取：`read_at(offset, out)` 读出 `[offset, offset + out.size())`，任一端越界整段拒绝
 *    （`InvalidData`，不截断、不部分读取）；不提供流式游标、不解压、不做类型或格式解析；
 *    它是存储层的范围读取能力，**不等同于业务流送**（mip/LOD/时间块调度、优先级与预算回收不在本头）；
 *  - 每次 `read_at` 是独立定位读（不共享文件游标），可在多个线程并发调用；`close()` 必须与所有读取
 *    串行，关闭后 `read_at` 返回 `InvalidData`；
 *  - 不持有也不产生 `AssetHandle`：源对象寿命由调用方持有，句柄不进入任何持久格式；
 *  - 包的读取范围持有一份包快照引用：`AssetPackage` 关闭或被替换后，已打开的范围仍可读完，
 *    最后一个范围关闭时才释放快照。
 *
 *  规范相对路径（目录条目与包条目共用，规则在本头给出）：`/` 分隔、无前导/尾部分隔符、组件非空且不为
 *  `.`/`..`、不含 `\ : < > " | ? *` 与控制字符、组件不以 `.`/空格结尾、不是 Windows 保留设备名、
 *  整串为合法 UTF-8 且不超过 `kAssetRelativePathMaxBytes` 字节。目录写出与包索引读取都按同一规则校验。
 */

namespace ID::Asset
{
    class AssetPackage;

    class AssetSource;

    namespace Detail
    {
        struct SourceAccess;
    } // namespace Detail

    inline constexpr std::size_t kAssetRelativePathMaxBytes = 255;
    inline constexpr std::size_t kAssetPathComponentMaxBytes = 255;

    /**
     *  @brief 检查字节串是否为合法 UTF-8（拒绝过长编码、代理区与超过 U+10FFFF 的码点）
     *  @param text 待检查字节串
     *  @return 合法 UTF-8 返回 true；空串返回 true
     */
    inline constexpr bool is_valid_utf8_text(std::string_view text) noexcept
    {
        std::size_t index = 0;
        const std::size_t size = text.size();
        while (index < size)
        {
            const auto lead = static_cast<unsigned char>(text[index]);
            if (lead < 0x80u)
            {
                ++index;
                continue;
            }

            std::size_t continuation = 0;
            std::uint32_t code = 0;
            std::uint32_t minimum = 0;
            if ((lead & 0xE0u) == 0xC0u)
            {
                continuation = 1;
                code = lead & 0x1Fu;
                minimum = 0x80u;
            }
            else if ((lead & 0xF0u) == 0xE0u)
            {
                continuation = 2;
                code = lead & 0x0Fu;
                minimum = 0x800u;
            }
            else if ((lead & 0xF8u) == 0xF0u)
            {
                continuation = 3;
                code = lead & 0x07u;
                minimum = 0x10000u;
            }
            else
            {
                return false;
            }
            if (continuation > size - index - 1)
            {
                return false;
            }
            for (std::size_t offset = 1; offset <= continuation; ++offset)
            {
                const auto next = static_cast<unsigned char>(text[index + offset]);
                if ((next & 0xC0u) != 0x80u)
                {
                    return false;
                }
                code = (code << 6) | (next & 0x3Fu);
            }
            if (code < minimum || code > 0x10FFFFu || (code >= 0xD800u && code <= 0xDFFFu))
            {
                return false;
            }
            index += continuation + 1;
        }
        return true;
    }

    namespace Detail
    {
        constexpr char asset_path_lower(char ch) noexcept
        {
            return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
        }

        /**
         *  @brief 判断单个路径组件是否为 Windows 保留设备名（CON/PRN/AUX/NUL/COM1-9/LPT1-9）
         *  @param component 已通过结构检查的组件
         *  @return 基本名（第一个 `.` 之前）命中保留名时返回 true
         */
        inline constexpr bool is_reserved_asset_path_component(std::string_view component) noexcept
        {
            std::size_t base_length = 0;
            while (base_length < component.size() && component[base_length] != '.')
            {
                ++base_length;
            }
            const std::string_view base = component.substr(0, base_length);
            if (base.size() == 3)
            {
                const char first = asset_path_lower(base[0]);
                const char second = asset_path_lower(base[1]);
                const char third = asset_path_lower(base[2]);
                return (first == 'c' && second == 'o' && third == 'n')
                    || (first == 'p' && second == 'r' && third == 'n')
                    || (first == 'a' && second == 'u' && third == 'x')
                    || (first == 'n' && second == 'u' && third == 'l');
            }
            if (base.size() == 4)
            {
                const char first = asset_path_lower(base[0]);
                const char second = asset_path_lower(base[1]);
                const char third = asset_path_lower(base[2]);
                const bool prefix_ok = (first == 'c' && second == 'o' && third == 'm')
                    || (first == 'l' && second == 'p' && third == 't');
                return prefix_ok && base[3] >= '1' && base[3] <= '9';
            }
            return false;
        }

        /**
         *  @brief 检查单个规范路径组件
         *  @param component 组件视图（不含分隔符）
         *  @return 非空、长度受限、不是 `.`/`..`、不以 `.`/空格结尾且不是保留设备名时返回 true
         */
        inline constexpr bool is_valid_asset_path_component(std::string_view component) noexcept
        {
            if (component.empty() || component.size() > kAssetPathComponentMaxBytes)
            {
                return false;
            }
            if (component == "." || component == "..")
            {
                return false;
            }
            const char last = component.back();
            if (last == '.' || last == ' ')
            {
                return false;
            }
            return !is_reserved_asset_path_component(component);
        }
    } // namespace Detail

    /**
     *  @brief 检查相对路径是否为规范相对路径（目录与包条目共用规则）
     *  @param path 待检查路径（UTF-8）
     *  @return 满足本头规则时返回 true；空串、绝对路径、`\` 分隔、`.`/`..`、非法字符、非 UTF-8 或过长返回 false
     *  @note 只做字符串规则判断，不访问文件系统；调用方不得把通过本检查的路径当作已存在
     */
    inline constexpr bool is_valid_asset_relative_path(std::string_view path) noexcept
    {
        if (path.empty() || path.size() > kAssetRelativePathMaxBytes)
        {
            return false;
        }
        if (!is_valid_utf8_text(path))
        {
            return false;
        }
        if (path.front() == '/' || path.back() == '/')
        {
            return false;
        }

        std::size_t component_begin = 0;
        for (std::size_t index = 0; index <= path.size(); ++index)
        {
            const char ch = (index == path.size()) ? '/' : path[index];
            if (ch == '/')
            {
                if (!Detail::is_valid_asset_path_component(path.substr(component_begin, index - component_begin)))
                {
                    return false;
                }
                component_begin = index + 1;
                continue;
            }
            if (ch == '\\' || ch == ':' || ch == '<' || ch == '>' || ch == '"' || ch == '|' || ch == '?' || ch == '*')
            {
                return false;
            }
            const auto byte = static_cast<unsigned char>(ch);
            if (byte < 0x20u || byte == 0x7Fu)
            {
                return false;
            }
        }
        return true;
    }

    /**
     *  只读资产源（散文件或包内区间）。
     *
     *  失败语义：工厂失败时返回 `InvalidData`（路径非法/非 UTF-8/非绝对）、`IoError`（打开失败、
     *  非常规文件、重解析点）、`OutOfBudget`（超过字节预算或分配失败）；读取失败返回 `IoError`。
     */
    class ID_ASSET_API AssetSource
    {
    public:
        AssetSource() noexcept = default;

        ~AssetSource() noexcept;

        AssetSource(const AssetSource&) = delete;
        AssetSource& operator=(const AssetSource&) = delete;

        AssetSource(AssetSource&& other) noexcept;
        AssetSource& operator=(AssetSource&& other) noexcept;

        /**
         *  @brief 只读打开一个绝对路径的常规文件
         *  @param absolute_path 绝对路径（UTF-8；Windows 走宽字符 API）；按写出路径语法检查，
         *                       拒绝 `.`/`..` 组件、尾部分隔符与过长的路径
         *  @param max_bytes 文件长度上限；文件实际长度大于上限时不打开计数、直接返回 `OutOfBudget`
         *  @return 成功返回已打开的源；失败返回 `InvalidData` / `IoError` / `OutOfBudget`
         *  @note 打开后拒绝重解析点（Windows `FILE_ATTRIBUTE_REPARSE_POINT` / POSIX 符号链接）与目录；
         *        打开与逐段路径检查之间存在 TOCTOU 窗口（与插件其它文件入口同一已知限制）
         */
        [[nodiscard]] static Result<AssetSource> open_file(std::string_view absolute_path, std::size_t max_bytes) noexcept;

        /**
         *  @brief 源是否处于打开状态
         */
        [[nodiscard]] bool is_open() const noexcept;

        /**
         *  @brief 源的总字节数（包内区间源为该条目的存储字节数）
         *  @return 打开时返回字节数；空源为 0；未打开返回 0
         */
        [[nodiscard]] std::uint64_t size() const noexcept;

        /**
         *  @brief 按范围读取：读出 `[offset, offset + out.size())`
         *  @param offset 起始字节偏移，相对本源起点
         *  @param out 目标缓冲；长度 0 时不读取、直接成功返回 0
         *  @return 成功返回读取字节数（恒等于 `out.size()`）；失败：源未打开或已关闭 → `InvalidData`；
         *          `offset + out.size()` 溢出或超过 `size()` → `InvalidData`；底层读取失败 → `IoError`
         *  @note 不截断、不部分读取：任一端越界整段拒绝且不写入 `out`；
         *        每次调用都是独立定位读，可在多个线程并发调用；`close()` 不得与读取并发
         */
        [[nodiscard]] Result<std::size_t> read_at(std::uint64_t offset, std::span<std::byte> out) const noexcept;

        /**
         *  @brief 关闭源并释放其持有的引用（幂等）
         *  @note 包的读取范围关闭时递减快照引用；不与其他成员并发调用
         */
        void close() noexcept;

    private:
        friend struct Detail::SourceAccess;

        explicit AssetSource(void* impl) noexcept
            : m_impl(impl)
        {
        }

        void* m_impl = nullptr;     // 私有不透明实现（文件句柄或包区间）；空表示未打开
    };
} // namespace ID::Asset
