#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"

/**
 *  IDAsset 内部：Document canonical 载荷（Schema v1）的编码与严格校验（不进公开 include 路径）。
 *
 *  规范载荷就是文档本身：严格 UTF-8 的 JSON 文本（已去除单个首部 BOM、不含末尾 NUL）。
 *  校验语义留在 `IDJson`：本组件只调用 `ID::Json::parse` 判定 RFC 8259 合法性，不复制 JSON 解析规则，
 *  也不把解析器对象暴露给消费者。
 */

namespace ID::Asset::Detail
{
    /**
     *  @brief 校验文档文本并编码为 Document 规范载荷（即校验后的 UTF-8 字节本身）
     *  @param text 已去 BOM 的候选文本
     *  @param out 成功时写入规范载荷（覆盖原有内容）
     *  @return 成功 None；UTF-8 或 JSON 非法 InvalidData；超过文档字节配额 OutOfBudget
     */
    AssetError encode_document_payload(std::string_view text, std::vector<std::byte>& out) noexcept;

    /**
     *  @brief 严格校验一段 Document 规范载荷：UTF-8 合法且是完整的 RFC 8259 JSON 文档
     *  @param payload 完整规范载荷字节
     *  @return 非法 Empty/UTF-8/JSON 返回 InvalidData；超过字节配额或解析内存不足 OutOfBudget
     */
    AssetError validate_document_payload(ByteView payload) noexcept;
} // namespace ID::Asset::Detail
