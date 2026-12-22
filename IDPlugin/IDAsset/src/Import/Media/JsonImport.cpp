#include "Import/Media/JsonImport.hpp"

#include <cstddef>
#include <string_view>

#include "Types/Media/DocumentCanonical.hpp"
#include "Types/Media/MediaCommon.hpp"

/**
 *  IDAsset 内部：JSON 文档源格式读写适配。
 *
 *  BOM 策略与 Text 一致：只去掉一个首部 EF BB BF，第二个及以后的 BOM 属于文档内容并交给 `IDJson`
 *  判定（它不是合法 JSON 标记，因此会被拒绝）。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::size_t kUtf8BomBytes = 3;
    } // namespace

    AssetError import_json_document(ByteView input, std::vector<std::byte>& out_payload) noexcept
    {
        out_payload.clear();
        if (input.data == nullptr || input.size == 0)
        {
            return AssetError::InvalidData;
        }
        if (input.size > kMediaMaxDocumentBytes + kUtf8BomBytes)
        {
            return AssetError::OutOfBudget;
        }
        std::size_t offset = 0;
        if (input.size >= kUtf8BomBytes
            && input.data[0] == std::byte{ 0xEF } && input.data[1] == std::byte{ 0xBB }
            && input.data[2] == std::byte{ 0xBF })
        {
            offset = kUtf8BomBytes;
        }
        const std::string_view text(reinterpret_cast<const char*>(input.data) + offset, input.size - offset);
        return encode_document_payload(text, out_payload);
    }

    AssetError export_json_document(const DocumentView& view, AssetWriter& writer) noexcept
    {
        if (view.text.empty())
        {
            return AssetError::InvalidData;
        }
        return writer.write(view.text.data(), view.text.size());
    }
} // namespace ID::Asset::Detail
