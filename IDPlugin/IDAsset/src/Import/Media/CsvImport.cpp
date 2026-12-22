#include "Import/Media/CsvImport.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Import/Mesh/ImportCommon.hpp"
#include "Types/Media/MediaCommon.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：CSV / TSV 解析与导出。
 *
 *  不变量：
 *  1. 字段与记录在读取前先按 UTF-8 严格校验；单个字段长度、列数、行数与字符串池总字节数与配额比较，
 *     超限返回 `OutOfBudget`，不无限增长缓冲；
 *  2. 解析状态机只有“未加引号字段 / 引号字段 / 引号闭合后”三种位置，非法引号用法一律 `InvalidData`；
 *  3. 列类型推断是纯函数：全部单元格为空 → `String`；全体非空单元格都是未加引号且严格解析的 int64 →
 *     `Int64`；否则全体为未加引号的有限 double → `Float64`；其余 `String`；
 *  4. 导出与读取互补：字符串单元格需要时加引号（空串、含分隔符/引号/换行、可解析为数值），
 *     数值列按最短往返十进制写出。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::size_t kUtf8BomBytes = 3;

        struct ParsedField
        {
            std::string     text{};
            bool            quoted = false;
        };

        using ParsedRecord = std::vector<ParsedField>;

        bool is_line_break(char ch) noexcept
        {
            return ch == '\r' || ch == '\n';
        }

        bool looks_numeric(std::string_view text) noexcept
        {
            return parse_int_token(text).has_value() || parse_double_token(text).has_value();
        }

        bool needs_quoting(std::string_view text, char delimiter) noexcept
        {
            if (text.empty())
            {
                return true;
            }
            for (const char ch : text)
            {
                if (ch == delimiter || ch == '"' || is_line_break(ch))
                {
                    return true;
                }
            }
            return looks_numeric(text);         // 防止回读时被推断成数值列
        }

        void append_escaped(std::string& out, std::string_view text, char delimiter) noexcept
        {
            if (!needs_quoting(text, delimiter))
            {
                out.append(text);
                return;
            }
            out.push_back('"');
            for (const char ch : text)
            {
                if (ch == '"')
                {
                    out.push_back('"');
                }
                out.push_back(ch);
            }
            out.push_back('"');
        }

        bool append_integer(std::string& out, std::int64_t value)
        {
            char buffer[24] = {};
            const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof(buffer), value);
            if (result.ec != std::errc{})
            {
                return false;
            }
            out.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
            return true;
        }

        bool append_double(std::string& out, double value)
        {
            if (!std::isfinite(value))
            {
                return false;
            }
            char buffer[32] = {};
            const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof(buffer), value,
                std::chars_format::general);
            if (result.ec != std::errc{})
            {
                return false;
            }
            out.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
            return true;
        }

        AssetError parse_records(std::string_view text, char delimiter,
            std::vector<ParsedRecord>& records) noexcept
        {
            const std::size_t size = text.size();
            std::size_t cursor = 0;
            std::uint64_t field_bytes = 0;
            while (cursor < size)
            {
                ParsedRecord record;
                for (;;)
                {
                    ParsedField field;
                    if (cursor < size && text[cursor] == '"')
                    {
                        field.quoted = true;
                        ++cursor;
                        bool closed = false;
                        while (cursor < size)
                        {
                            const char ch = text[cursor];
                            if (ch == '"')
                            {
                                if (cursor + 1u < size && text[cursor + 1u] == '"')
                                {
                                    field.text.push_back('"');
                                    cursor += 2u;
                                    continue;
                                }
                                ++cursor;
                                closed = true;
                                break;
                            }
                            field.text.push_back(ch);
                            ++cursor;
                        }
                        if (!closed)
                        {
                            return AssetError::InvalidData;
                        }
                        if (cursor < size && text[cursor] != delimiter && !is_line_break(text[cursor]))
                        {
                            return AssetError::InvalidData;
                        }
                    }
                    else
                    {
                        while (cursor < size)
                        {
                            const char ch = text[cursor];
                            if (ch == delimiter || is_line_break(ch))
                            {
                                break;
                            }
                            if (ch == '"')
                            {
                                return AssetError::InvalidData;         // 未加引号字段内不得出现引号
                            }
                            field.text.push_back(ch);
                            ++cursor;
                        }
                    }
                    field_bytes += field.text.size();
                    if (field.text.size() > kMediaMaxDataTableStringPoolBytes || field_bytes > kMediaMaxDataTableStringPoolBytes)
                    {
                        return AssetError::OutOfBudget;
                    }
                    record.push_back(std::move(field));
                    if (record.size() > kMediaMaxDataTableColumns)
                    {
                        return AssetError::OutOfBudget;
                    }
                    if (cursor < size && text[cursor] == delimiter)
                    {
                        ++cursor;
                        continue;
                    }
                    break;
                }
                records.push_back(std::move(record));
                if (records.size() > static_cast<std::size_t>(kMediaMaxDataTableRows) + 1u)
                {
                    return AssetError::OutOfBudget;
                }
                if (cursor < size)
                {
                    if (text[cursor] == '\r')
                    {
                        ++cursor;
                        if (cursor < size && text[cursor] == '\n')
                        {
                            ++cursor;
                        }
                    }
                    else if (text[cursor] == '\n')
                    {
                        ++cursor;
                    }
                    else
                    {
                        return AssetError::InvalidData;
                    }
                }
            }
            return AssetError::None;
        }

        // 返回推断出的列类型：String / Int64 / Float64
        DataTableColumnType infer_column_type(const std::vector<ParsedRecord>& records, std::size_t column_index,
            std::size_t row_count) noexcept
        {
            if (row_count == 0)
            {
                return DataTableColumnType::String;
            }
            bool has_value = false;
            bool all_int = true;
            bool all_double = true;
            for (std::size_t row = 0; row < row_count; ++row)
            {
                const ParsedField& field = records[row + 1u][column_index];
                if (!field.quoted && field.text.empty())
                {
                    continue;               // 空值不参与推断
                }
                has_value = true;
                if (field.quoted)
                {
                    all_int = false;
                    all_double = false;
                    break;
                }
                if (all_int && !parse_int_token(field.text).has_value())
                {
                    all_int = false;
                }
                if (all_double && !parse_double_token(field.text).has_value())
                {
                    all_double = false;
                }
                if (!all_int && !all_double)
                {
                    break;
                }
            }
            if (!has_value)
            {
                return DataTableColumnType::String;
            }
            if (all_int)
            {
                return DataTableColumnType::Int64;
            }
            if (all_double)
            {
                return DataTableColumnType::Float64;
            }
            return DataTableColumnType::String;
        }
    } // namespace

    AssetError import_delimited(ByteView input, char delimiter, DataTableData& out) noexcept
    {
        out = DataTableData{};
        if (delimiter != ',' && delimiter != '\t')
        {
            return AssetError::InvalidData;
        }
        if (input.data == nullptr || input.size == 0)
        {
            return AssetError::InvalidData;
        }
        if (input.size > kMediaMaxDataTableTotalBytes)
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
        if (!Types::is_valid_utf8(input.data + offset, input.size - offset))
        {
            return AssetError::InvalidData;
        }
        const std::string_view text(reinterpret_cast<const char*>(input.data) + offset, input.size - offset);

        std::vector<ParsedRecord> records;
        const AssetError parse_error = parse_records(text, delimiter, records);
        if (parse_error != AssetError::None)
        {
            return parse_error;
        }
        if (records.empty())
        {
            return AssetError::InvalidData;
        }

        const std::size_t column_count = records[0].size();
        if (column_count == 0 || column_count > kMediaMaxDataTableColumns)
        {
            return AssetError::OutOfBudget;
        }
        if (records.size() - 1u > kMediaMaxDataTableRows)
        {
            return AssetError::OutOfBudget;
        }
        const std::size_t row_count = records.size() - 1u;

        // 列名校验：非空、唯一、长度在配额内
        out.row_count = static_cast<std::uint32_t>(row_count);
        out.columns.resize(column_count);
        for (std::size_t index = 0; index < column_count; ++index)
        {
            const ParsedField& field = records[0][index];
            if (field.text.empty() || field.text.size() > kMediaMaxDataTableNameBytes)
            {
                return AssetError::InvalidData;
            }
            for (std::size_t earlier = 0; earlier < index; ++earlier)
            {
                if (out.columns[earlier].name == field.text)
                {
                    return AssetError::InvalidData;
                }
            }
            out.columns[index].name = field.text;
        }
        for (std::size_t row = 0; row < row_count; ++row)
        {
            if (records[row + 1u].size() != column_count)
            {
                return AssetError::InvalidData;
            }
        }

        for (std::size_t index = 0; index < column_count; ++index)
        {
            DataTableColumnData& column = out.columns[index];
            column.type = infer_column_type(records, index, row_count);
            column.is_null.resize(row_count);
            switch (column.type)
            {
            case DataTableColumnType::Int64:
                column.int_values.resize(row_count);
                for (std::size_t row = 0; row < row_count; ++row)
                {
                    const ParsedField& field = records[row + 1u][index];
                    const bool is_null = !field.quoted && field.text.empty();
                    column.is_null[row] = is_null ? 1u : 0u;
                    if (!is_null)
                    {
                        const std::optional<std::int64_t> value = parse_int_token(field.text);
                        if (!value.has_value())
                        {
                            return AssetError::InvalidData;
                        }
                        column.int_values[row] = *value;
                    }
                }
                break;
            case DataTableColumnType::Float64:
                column.float_values.resize(row_count);
                for (std::size_t row = 0; row < row_count; ++row)
                {
                    const ParsedField& field = records[row + 1u][index];
                    const bool is_null = !field.quoted && field.text.empty();
                    column.is_null[row] = is_null ? 1u : 0u;
                    if (!is_null)
                    {
                        const std::optional<double> value = parse_double_token(field.text);
                        if (!value.has_value())
                        {
                            return AssetError::InvalidData;
                        }
                        column.float_values[row] = *value;
                    }
                }
                break;
            default:
                column.type = DataTableColumnType::String;
                column.string_values.resize(row_count);
                for (std::size_t row = 0; row < row_count; ++row)
                {
                    const ParsedField& field = records[row + 1u][index];
                    const bool is_null = !field.quoted && field.text.empty();
                    column.is_null[row] = is_null ? 1u : 0u;
                    if (!is_null)
                    {
                        column.string_values[row] = field.text;
                    }
                }
                break;
            }
        }
        return AssetError::None;
    }

    AssetError export_delimited(const DataTableView& view, char delimiter, AssetWriter& writer) noexcept
    {
        if (delimiter != ',' && delimiter != '\t')
        {
            return AssetError::InvalidData;
        }
        const std::size_t column_count = view.columns.size();
        if (column_count == 0)
        {
            return AssetError::InvalidData;
        }
        std::string line;
        for (std::size_t index = 0; index < column_count; ++index)
        {
            if (index != 0)
            {
                line.push_back(delimiter);
            }
            const std::string_view name = datatable_column_name(view, static_cast<std::uint32_t>(index));
            if (name.empty())
            {
                return AssetError::InvalidData;
            }
            append_escaped(line, name, delimiter);
        }
        line.append("\r\n");
        AssetError error = writer.write(line.data(), line.size());
        if (error != AssetError::None)
        {
            return error;
        }

        for (std::uint32_t row = 0; row < view.row_count; ++row)
        {
            line.clear();
            for (std::uint32_t index = 0; index < column_count; ++index)
            {
                if (index != 0)
                {
                    line.push_back(delimiter);
                }
                if (datatable_cell_is_null(view, index, row))
                {
                    continue;                       // 空值写空字段（不加引号）
                }
                const DataTableColumnType type = datatable_column_type(view, index);
                if (type == DataTableColumnType::Int64)
                {
                    const std::span<const std::int64_t> values = datatable_column_int_values(view, index);
                    if (values.size() != view.row_count || !append_integer(line, values[row]))
                    {
                        return AssetError::InvalidData;
                    }
                }
                else if (type == DataTableColumnType::Float64)
                {
                    const std::span<const double> values = datatable_column_float_values(view, index);
                    if (values.size() != view.row_count || !append_double(line, values[row]))
                    {
                        return AssetError::InvalidData;
                    }
                }
                else if (type == DataTableColumnType::String)
                {
                    append_escaped(line, datatable_string_cell(view, index, row), delimiter);
                }
                else
                {
                    return AssetError::InvalidData;
                }
            }
            line.append("\r\n");
            error = writer.write(line.data(), line.size());
            if (error != AssetError::None)
            {
                return error;
            }
        }
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
