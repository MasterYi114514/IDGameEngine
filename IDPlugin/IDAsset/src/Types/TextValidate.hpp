#pragma once

#include <cstddef>

/**
 *  IDAsset 内部：Text 的类型内容策略（不进公开 include 路径）。
 *
 *  - 严格 UTF-8 校验：拒绝过长编码、代理区码点（U+D800..U+DFFF）、超过 U+10FFFF 的码点与截断序列；
 *    接受嵌入 NUL（长度由调用方记录）；
 *  - 只识别并去除一个首部 UTF-8 BOM（EF BB BF）；第二个及以后的 BOM 保留为正文；
 *  - 换行（LF / CRLF / CR）原样保留，不做任何规范化。
 */

namespace ID::Asset::Types
{
    inline constexpr std::size_t kUtf8BomLength = 3;

    /**
     *  @brief 严格校验一段字节是否为合法 UTF-8
     *  @param data 字节起址；空长度时允许为 nullptr
     *  @param size 字节数
     *  @return 合法返回 true；非法或（非空长度但 data 为空）返回 false
     */
    bool is_valid_utf8(const std::byte* data, std::size_t size) noexcept;

    /**
     *  @brief 取首部 UTF-8 BOM 的长度
     *  @param data 字节起址；可为 nullptr
     *  @param size 字节数
     *  @return 首部为 EF BB BF 时返回 3；否则返回 0（调用前数据应已通过 `is_valid_utf8`）
     */
    std::size_t utf8_bom_length(const std::byte* data, std::size_t size) noexcept;
} // namespace ID::Asset::Types
