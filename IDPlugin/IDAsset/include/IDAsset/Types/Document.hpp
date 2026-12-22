#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Core/AssetType.hpp"

/**
 *  Document：层次配置文档资源（专项设计 4.2 的 TypeCode 3）。
 *
 *  - 类型键 `id.document`、内置类型编号 3；默认布局 `default`（布局索引 0、视图版本 1、载荷对齐 1）；
 *  - 规范载荷就是文档本身：严格 UTF-8 的 JSON 文本（RFC 8259，由 `IDJson` 校验），去掉恰好一个首部
 *    UTF-8 BOM，不含末尾 NUL，换行原样保留；`schema_version = 1`；
 *  - 合法性由 `IDJson` 的解析器判定：拒绝非法 UTF-8、语法错误、尾随内容与超出嵌套上限的文档；
 *    本类型不暴露解析器对象，也不保存语法树（只读索引属后续可选能力，当前不提供）；
 *  - `DocumentView::text` 借用自 `AssetLease<Document>` 持有的不可变修订，不得超过租约寿命；
 *    规范载荷为空时不构成合法文档（0 字节不是合法 JSON）。
 */

namespace ID::Asset
{
    inline constexpr std::string_view   kTypeKeyDocument                 = "id.document";
    inline constexpr AssetTypeUINT      kDocumentTypeCode                = 3;
    inline constexpr std::uint32_t      kDocumentPayloadSchemaVersion    = 1;

    // 源格式键
    inline constexpr std::string_view   kDocumentFormatKeyJsonV1         = "json.v1";

    /**
     *  Document 的只读 CPU 视图：已验证的 UTF-8 JSON 文本。
     *  @note 借用自 `AssetLease<Document>::view()`，不得超过租约寿命；默认视图为空
     */
    struct DocumentView
    {
        std::string_view text{};
    };

    static_assert(std::is_trivially_copyable_v<DocumentView>, "DocumentView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<DocumentView>, "DocumentView 必须标准布局");
    static_assert(sizeof(DocumentView) == sizeof(std::string_view), "DocumentView 只包含文本范围字段");

    /**
     *  Document 类型标签；只用于模板参数与 traits 接线，不承载数据。
     */
    struct Document
    {
    };

    template <>
    struct AssetTraits<Document>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = static_cast<AssetType>(kDocumentTypeCode);
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = DocumentView;

        /**
         *  @brief 在已校验的规范载荷上切出只读视图
         *  @param data 规范载荷起址（文档首字节）
         *  @param size 载荷字节数
         *  @return 文本视图；`data` 为空或载荷为空时返回空视图
         */
        static constexpr View make_view(const void* data, std::size_t size) noexcept
        {
            if (data == nullptr || size == 0)
            {
                return View{};
            }
            return DocumentView{ std::string_view(static_cast<const char*>(data), size) };
        }
    };

    static_assert(IsAssetType<Document>, "AssetTraits<Document> 接线不完整");
    static_assert(to_asset_type_uint(AssetTraits<Document>::kType) == kDocumentTypeCode
                  && kDocumentTypeCode >= kBuiltinTypeCodeFirst && kDocumentTypeCode <= kBuiltinTypeCodeLast,
                  "Document 的类型编号必须是内置编号 3");
} // namespace ID::Asset
