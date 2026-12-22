#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/DataTable.hpp"

/**
 *  IDAsset 内部：DataTable canonical 数据块（Schema v1）的编码与严格校验（不进公开 include 路径）。
 *
 *  字节布局见 `Types/DataTable.hpp`：64 字节小端头 + 定长列描述符表 + 逐列（空值位图、定宽值区）
 *  + 字符串池（列名区、`String` 列单元格区）。各节 16 字节对齐、节间零填充，偏移与长度由计数唯一
 *  决定，因此同一张表只有唯一字节编码。
 *
 *  - `encode_data_table_payload` 先校验中间数据（行数/列数/列名唯一/各列取值长度/UTF-8/有限浮点）、
 *    再计算全部偏移与字符串池并写出；
 *  - `validate_data_table_payload` 独立重算偏移链，校验填充为零、列名与字符串单元格是合法 UTF-8、
 *    字符串池布局确定、空值位图与定宽值区一致（空值行写 0）以及浮点有限。
 */

namespace ID::Asset::Detail
{
    /**
     *  DataTable 的 canonical 中间数据（拥有内存；导入器产出、编码器消费）。
     *
     *  `is_null` 与对应类型的值数组长度都必须等于 `DataTableData::row_count`；非本列类型使用的数组
     *  必须为空。空值行的值槽内容被忽略（编码写 0）。
     */
    struct DataTableColumnData
    {
        std::string                     name{};
        DataTableColumnType             type            = DataTableColumnType::String;
        std::vector<std::uint8_t>       is_null{};          // 每行 0/1
        std::vector<std::int64_t>       int_values{};       // Int64 列
        std::vector<double>             float_values{};     // Float64 列
        std::vector<std::string>        string_values{};    // String 列
    };

    /**
     *  DataTable 的 canonical 中间数据。
     */
    struct DataTableData
    {
        std::uint32_t                       row_count = 0;
        std::vector<DataTableColumnData>    columns{};
    };

    /**
     *  @brief 校验中间数据并编码为 DataTable 规范载荷
     *  @param data 中间数据
     *  @param out 成功时写入规范载荷（覆盖原有内容）
     *  @return 成功 None；字段/长度/UTF-8/浮点非法 InvalidData；超出配额 OutOfBudget
     */
    AssetError encode_data_table_payload(const DataTableData& data, std::vector<std::byte>& out) noexcept;

    /**
     *  @brief 严格校验一段 DataTable 规范载荷
     *  @param payload 完整规范载荷字节
     *  @return 结构/偏移链/填充/位图/取值/UTF-8/浮点非法 InvalidData；超出配额 OutOfBudget
     */
    AssetError validate_data_table_payload(ByteView payload) noexcept;
} // namespace ID::Asset::Detail
