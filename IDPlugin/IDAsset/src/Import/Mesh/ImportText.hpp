#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

/**
 *  IDAsset 内部：OBJ / MTL / ASCII STL 文本解析的公共文本工具（不进公开 include 路径）。
 *
 *  - 物理行按 `\n` 切分并去掉行尾 `\r`；`#` 到行尾视为注释（文件名含 `#` 不支持，见各解析头限制说明）；
 *  - 行尾 `\` 表示续行，续行以单个空格拼接为一条逻辑行（空行与纯注释行跳过）；
 *  - 记号以空格或 Tab 分隔。
 */

namespace ID::Asset::Detail
{
    struct TokenView
    {
        std::string_view    token{};
        std::size_t         next = 0;       // 下一个记号的搜索起点
    };

    /**
     *  逻辑行读取器：持有源文本视图与可复用的行缓冲，不拥有源文本。
     */
    struct LogicalLineReader
    {
        std::string_view    text{};
        std::size_t         cursor = 0;
        std::string         buffer{};

        /**
         *  @brief 读取下一条非空逻辑行
         *  @param line 成功时指向本对象内部缓冲，下次调用 `next` 或本对象析构后失效
         *  @return 还有逻辑行返回 true；到达文本末尾返回 false
         */
        bool next(std::string_view& line);
    };

    /**
     *  @brief 取字节缓冲的字符视图并跳过单个首部 UTF-8 BOM（EF BB BF）
     *  @param bytes 源字节（调用前应已通过 UTF-8 校验）
     *  @return 去掉首部 BOM 的字符视图；空输入返回空视图
     */
    std::string_view as_text_skip_bom(std::span<const std::byte> bytes) noexcept;

    /**
     *  @brief 取逻辑行的首个记号（语句关键字）；无记号时返回空视图
     */
    std::string_view statement_keyword(std::string_view line) noexcept;

    /**
     *  @brief 取首个记号之后的剩余文本（去掉首尾空白）
     */
    std::string_view statement_rest(std::string_view line) noexcept;

    /**
     *  @brief 取 from 起的下一个空白分隔记号
     *  @return 还有记号时返回记号与下一次起点；否则返回 `std::nullopt`
     */
    std::optional<TokenView> next_token(std::string_view line, std::size_t from) noexcept;
} // namespace ID::Asset::Detail
