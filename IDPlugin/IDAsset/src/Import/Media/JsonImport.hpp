#pragma once

#include <vector>

#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/Document.hpp"

/**
 *  IDAsset 内部：JSON 文档源格式的读写适配（不进公开 include 路径）。
 *
 *  - 读取：去掉恰好一个首部 UTF-8 BOM 后，按 `Document` 规范编码（严格 UTF-8 + `IDJson` RFC 8259 校验）；
 *    不是合法 JSON 或含第二个 BOM 以外的内容破坏都返回 `InvalidData`，不构造“尽量解析”的结果；
 *  - 写出：把规范载荷的 UTF-8 文本原样写出（同一文本再读回得到同一修订内容）。
 */

namespace ID::Asset::Detail
{
    /**
     *  @brief 解析 JSON 文档源字节为 Document 规范载荷
     *  @param input 源文件字节
     *  @param out_payload 成功时写入规范载荷（覆盖原有内容）
     *  @return 成功 None；UTF-8 / JSON 非法 InvalidData；超配额 OutOfBudget
     */
    AssetError import_json_document(ByteView input, std::vector<std::byte>& out_payload) noexcept;

    /**
     *  @brief 把 Document 视图写成 UTF-8 JSON 字节
     */
    AssetError export_json_document(const DocumentView& view, AssetWriter& writer) noexcept;
} // namespace ID::Asset::Detail
