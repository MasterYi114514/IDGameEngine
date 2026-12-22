#pragma once

#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/DataTable.hpp"
#include "Types/Media/DataTableCanonical.hpp"

/**
 *  IDAsset 内部：CSV / TSV 文本表格的解析与导出（不进公开 include 路径）。
 *
 *  - 语法按 RFC 4180 的有界实现：逗号或制表符分隔字段；字段可用双引号包裹，引号内 `""` 表示一个引号，
 *    分隔符与换行可出现在引号内；记录以 CRLF / LF / CR 结束，末条记录允许没有终止换行；
 *    未加引号字段内出现 `"`、引号未闭合、引号后紧跟非分隔符/非行尾字符都返回 `InvalidData`；
 *  - 首条记录是列名（去引号后的非空、唯一、UTF-8 文本）；之后每条记录的字段数必须等于列数；
 *    未加引号的空字段是空值，加引号的空串 `""` 是非空字符串；
 *  - 列类型按 `Types/DataTable.hpp` 的确定规则推断：加引号的单元格永不参与数值推断；
 *  - 写出用 `\r\n` 结束每条记录；空值写空字段（不加引号），字符串单元格在为空、含分隔符/引号/换行、
 *    或可被严格解析为 int64/double 时加引号，从而与读取规则互相往返。
 */

namespace ID::Asset::Detail
{
    /**
     *  @brief 解析 CSV / TSV 文本为 DataTable 中间数据
     *  @param input 源文件字节（UTF-8，可有单个首部 BOM）
     *  @param delimiter 字段分隔符（`,` 或 `\t`）
     *  @param out 成功时写入列与行数据
     *  @return 成功 None；语法/列数/列名/UTF-8 非法 InvalidData；超出列数/行数/字符串池配额 OutOfBudget
     */
    AssetError import_delimited(ByteView input, char delimiter, DataTableData& out) noexcept;

    /**
     *  @brief 把 DataTable 视图导出为 CSV / TSV 字节
     *  @param view 已校验的 DataTable 视图
     *  @param delimiter 字段分隔符（`,` 或 `\t`）
     *  @param writer 输出写出器
     *  @return 成功 None；视图不自洽 InvalidData；写出失败返回所写错误
     */
    AssetError export_delimited(const DataTableView& view, char delimiter, AssetWriter& writer) noexcept;
} // namespace ID::Asset::Detail
