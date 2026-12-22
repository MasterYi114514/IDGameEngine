#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Storage/AssetFormat.hpp"

/**
 *  IDAsset 内部：IDAS v1 默认容器（Blob/Text）的字节读写、META/DESC JSON 与 CRC（不进公开 include 路径）。
 *
 *  写出的文件布局固定：
 *      头 64 字节 | 块表 3×48 字节 | 16 字节对齐的 META 块 | 对齐的 DESC 块 | 对齐的 DATA 块
 *  块表顺序固定为 META(ordinal 0) → DESC(ordinal 0) → DATA(ordinal 0)；三个块均标记 required。
 *  META 是 IDJson 读写的 UTF-8 JSON：type / format / layout / variant / revision / dependencies。
 *  DESC 是类型描述 JSON：type / format / layout / schema / bytes（与 DATA decoded_bytes 一致）。
 *
 *  读取时校验：magic、版本、头长度、flags、保留位、块表范围与溢出、块数上限、对齐、
 *  块区间互不覆盖且不覆盖头/表、压缩与解码长度语义、未知必需块拒绝、必需块 CRC 与语义、
 *  META/DESC/BLOB-TEXT 类型策略由调用方追加检查；不绕过类型/布局/版本。
 */

namespace ID::Asset::Detail
{
    inline constexpr std::size_t kMaxMetaFieldBytes = kMaxKeyBytes;

    struct MetaDependency
    {
        char            id[kMaxDependencyFieldBytes + 1]      = {};
        char            type_key[kMaxKeyBytes + 1]            = {};
        bool            is_hard                               = true;
    };

    struct MetaRecord
    {
        char            type_key[kMaxKeyBytes + 1]            = {};
        char            format_key[kMaxKeyBytes + 1]          = {};
        char            layout_key[kMaxKeyBytes + 1]          = {};
        char            variant[kMaxVariantBytes + 1]         = {};
        std::uint32_t   revision                              = 1;
        std::uint32_t   dependency_count                      = 0;
        MetaDependency  dependencies[kMaxDependencies]        = {};
    };

    /**
     *  IDAS 解码结果：字符串为定长拷贝，payload 指向输入缓冲内部的 DATA 块，不拥有内存。
     */
    struct IdasDecoded
    {
        MetaRecord      meta{};
        AssetId         asset_id{};
        std::uint32_t   schema_version      = 0;
        std::uint16_t   container_version   = 0;
        std::uint32_t   header_flags        = 0;
        ByteView        payload{};                  // DATA 块原始字节（未做 Blob/Text 策略处理）
    };

    void set_meta_text(char* destination, std::size_t capacity, std::string_view text) noexcept;
    std::string_view meta_text(const char* source) noexcept;

    /**
     *  @brief 由各字段与依赖描述构造规范 META 记录
     *  @return 键/变体/修订/依赖非法时返回 InvalidData
     */
    AssetError make_meta_record(std::string_view type_key, std::string_view format_key,
        std::string_view layout_key, std::string_view variant, std::uint32_t revision,
        const DependencyDesc* dependencies, std::size_t dependency_count, MetaRecord& out) noexcept;

    /**
     *  @brief 把 META 记录序列化为 UTF-8 JSON 文本（`new[]` 分配，调用方 `delete[]`）
     */
    AssetError build_meta_json(const MetaRecord& meta, char*& out_text, std::size_t& out_size) noexcept;

    /**
     *  @brief 解析并严格校验 META JSON 文本
     */
    AssetError parse_meta_json(ByteView meta_bytes, MetaRecord& out) noexcept;

    /**
     *  @brief 构造完整的 Blob/Text 默认 IDAS v1 文件字节（`new[]` 分配，调用方 `delete[]`）
     *  @param meta 已校验的 META 记录
     *  @param schema_version 只能为 kBuiltinSchemaVersion
     *  @param asset_id 写入头部与序列化上下文的 128 位 ID
     *  @param payload 原始载荷字节
     */
    AssetError build_idas_default_file(const MetaRecord& meta, std::uint32_t schema_version,
        const AssetId& asset_id, ByteView payload, std::byte*& out_bytes, std::size_t& out_size) noexcept;

    /**
     *  @brief 校验并解码 Blob/Text 默认 IDAS v1 文件结构（不应用 Blob/Text 内容策略，由调用方处理）
     *  @param file_bytes 完整文件字节
     *  @param out 成功时写入 META、AssetId 与 DATA 块视图
     *  @return 结构/版本/CRC/语义错误返回对应错误码；不分配内存
     */
    AssetError decode_idas_default_file(ByteView file_bytes, IdasDecoded& out) noexcept;

    inline bool has_idas_magic(ByteView file_bytes) noexcept
    {
        return file_bytes.data != nullptr && file_bytes.size >= sizeof(kIdasMagic)
            && file_bytes.data[0] == static_cast<std::byte>(kIdasMagic[0])
            && file_bytes.data[1] == static_cast<std::byte>(kIdasMagic[1])
            && file_bytes.data[2] == static_cast<std::byte>(kIdasMagic[2])
            && file_bytes.data[3] == static_cast<std::byte>(kIdasMagic[3]);
    }
} // namespace ID::Asset::Detail
