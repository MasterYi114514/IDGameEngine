#include "Types/Media/DocumentCanonical.hpp"

#include <cstring>

#include "IDJsonDocument.hpp"
#include "IDJsonParser.hpp"
#include "Types/Media/MediaCommon.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：Document 规范载荷的编码与严格校验。
 *
 *  - 先做严格 UTF-8 校验（拒绝过长编码、代理区码点与截断序列），再交给 `IDJson::parse` 做 RFC 8259
 *    语法判定；两者任一失败都返回 `InvalidData`；
 *  - 解析用 owning 模式（`JsonDocument` 的 arena 由 `IDJson` 管理，解析结束即析构），文档文本不借用
 *    arena 内的任何指针，因此规范载荷只保存文本本身。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        AssetError validate_text(std::string_view text) noexcept
        {
            if (text.empty())
            {
                return AssetError::InvalidData;
            }
            if (text.size() > kMediaMaxDocumentBytes)
            {
                return AssetError::OutOfBudget;
            }
            const auto* bytes = reinterpret_cast<const std::byte*>(text.data());
            if (!Types::is_valid_utf8(bytes, text.size()))
            {
                return AssetError::InvalidData;
            }
            Json::JsonDocument document;
            if (!document.is_ready())
            {
                return AssetError::OutOfBudget;
            }
            Json::JsonParseError parse_error{};
            if (Json::parse(document, text, &parse_error) != Json::JsonError::none)
            {
                return AssetError::InvalidData;
            }
            return AssetError::None;
        }
    } // namespace

    AssetError encode_document_payload(std::string_view text, std::vector<std::byte>& out) noexcept
    {
        const AssetError error = validate_text(text);
        if (error != AssetError::None)
        {
            return error;
        }
        out.resize(text.size());
        std::memcpy(out.data(), text.data(), text.size());
        return AssetError::None;
    }

    AssetError validate_document_payload(ByteView payload) noexcept
    {
        if (payload.data == nullptr || payload.size == 0)
        {
            return AssetError::InvalidData;
        }
        return validate_text(std::string_view(reinterpret_cast<const char*>(payload.data), payload.size));
    }
} // namespace ID::Asset::Detail
