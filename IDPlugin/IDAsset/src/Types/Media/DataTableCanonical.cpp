#include "Types/Media/DataTableCanonical.hpp"

#include <bit>
#include <cmath>
#include <cstring>

#include "Types/Media/MediaCommon.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：DataTable 规范载荷的编码与严格校验。
 *
 *  不变量：
 *  1. 偏移链完全由 (row_count, column_count, 各列 type) 决定：列描述符表紧随 64 字节头，之后按列顺序
 *     依次是空值位图与定宽值区，各节 16 字节对齐、节间零填充，最后是字符串池（列名区 + String 列
 *     单元格区）；解码逐项重算并要求偏移、长度与填充字节精确相等，因此同一张表只有唯一字节编码；
 *  2. 字符串池的列名区按列顺序连续、`String` 列单元格区按（列顺序、行顺序）连续；空值行不占池字节，
 *     其 u32 偏移相邻两项相等；
 *  3. 空值位图位为 1 表示空值，最后一字节超出 row_count 的高位必须为 0；`Int64` / `Float64` 的空值槽
 *     必须全 0，非空 `Float64` 必须有限；
 *  4. 全部行列数、字符串池字节数与总字节数在分配或读取前与配额比较，超限返回 `OutOfBudget`。
 */

namespace ID::Asset::Detail
{
    static_assert(std::endian::native == std::endian::little,
                  "DataTable 规范载荷按小端 Schema v1 布局直接映射为列描述符与定宽数组视图，当前实现要求小端目标");

    namespace
    {
        constexpr std::size_t   kHeaderBytes    = kDataTablePayloadHeaderBytes;
        constexpr std::size_t   kColumnBytes    = sizeof(DataTableColumn);
        constexpr std::uint32_t kMagicLe        = 0x4C425444u;          // "DTBL"
        constexpr std::size_t   kHeaderMagic    = 0;
        constexpr std::size_t   kHeaderSchema   = 4;
        constexpr std::size_t   kHeaderBytesAt  = 6;
        constexpr std::size_t   kHeaderFlags    = 8;
        constexpr std::size_t   kHeaderRows     = 12;
        constexpr std::size_t   kHeaderColumns  = 16;
        constexpr std::size_t   kHeaderColumnsOffset = 20;
        constexpr std::size_t   kHeaderPoolOffset = 24;
        constexpr std::size_t   kHeaderPoolBytes = 28;
        constexpr std::size_t   kHeaderBitmapBytes = 32;
        constexpr std::size_t   kHeaderTotalBytes = 40;
        constexpr std::size_t   kHeaderReserved = 48;
        constexpr std::size_t   kHeaderReservedBytes = 16;

        ID_FORCEINLINE std::size_t align16(std::size_t value) noexcept
        {
            return (value + 15u) & ~static_cast<std::size_t>(15u);
        }

        bool is_zero_block(const std::byte* data, std::size_t size) noexcept
        {
            for (std::size_t index = 0; index < size; ++index)
            {
                if (data[index] != std::byte{ 0 })
                {
                    return false;
                }
            }
            return true;
        }

        bool is_null_flag(const std::vector<std::uint8_t>& flags, std::size_t row) noexcept
        {
            return flags[row] != 0;
        }

        bool is_valid_utf8_text(std::string_view text) noexcept
        {
            return Types::is_valid_utf8(reinterpret_cast<const std::byte*>(text.data()), text.size());
        }

        struct ColumnLayout
        {
            std::uint32_t               type                = 0;
            std::size_t                 name_offset         = 0;
            std::size_t                 name_length         = 0;
            std::size_t                 null_bitmap_offset  = 0;
            std::size_t                 values_offset       = 0;
            std::size_t                 string_offset       = 0;
            std::vector<std::uint32_t>  string_offsets{};
        };

        bool is_duplicate_name(std::string_view name, const DataTableData& data, std::size_t index) noexcept
        {
            for (std::size_t earlier = 0; earlier < index; ++earlier)
            {
                if (data.columns[earlier].name == name)
                {
                    return true;
                }
            }
            return false;
        }

        AssetError check_column_data(const DataTableData& data, std::size_t index) noexcept
        {
            const DataTableColumnData& column = data.columns[index];
            const std::size_t rows = data.row_count;
            if (column.name.empty() || column.name.size() > kMediaMaxDataTableNameBytes
                || !is_valid_utf8_text(column.name) || is_duplicate_name(column.name, data, index))
            {
                return AssetError::InvalidData;
            }
            if (to_data_table_column_type_uint(column.type) >= to_data_table_column_type_uint(DataTableColumnType::Count))
            {
                return AssetError::InvalidData;
            }
            if (column.is_null.size() != rows)
            {
                return AssetError::InvalidData;
            }
            for (std::size_t row = 0; row < rows; ++row)
            {
                if (column.is_null[row] > 1u)
                {
                    return AssetError::InvalidData;
                }
            }
            switch (column.type)
            {
            case DataTableColumnType::String:
                if (!column.int_values.empty() || !column.float_values.empty()
                    || column.string_values.size() != rows)
                {
                    return AssetError::InvalidData;
                }
                for (std::size_t row = 0; row < rows; ++row)
                {
                    if (!is_null_flag(column.is_null, row) && !is_valid_utf8_text(column.string_values[row]))
                    {
                        return AssetError::InvalidData;
                    }
                }
                return AssetError::None;
            case DataTableColumnType::Int64:
                if (!column.string_values.empty() || !column.float_values.empty()
                    || column.int_values.size() != rows)
                {
                    return AssetError::InvalidData;
                }
                return AssetError::None;
            case DataTableColumnType::Float64:
                if (!column.string_values.empty() || !column.int_values.empty()
                    || column.float_values.size() != rows)
                {
                    return AssetError::InvalidData;
                }
                for (std::size_t row = 0; row < rows; ++row)
                {
                    if (!is_null_flag(column.is_null, row) && !std::isfinite(column.float_values[row]))
                    {
                        return AssetError::InvalidData;
                    }
                }
                return AssetError::None;
            default:
                return AssetError::InvalidData;
            }
        }
    } // namespace

    AssetError encode_data_table_payload(const DataTableData& data, std::vector<std::byte>& out) noexcept
    {
        const std::size_t column_count = data.columns.size();
        if (column_count == 0 || column_count > kMediaMaxDataTableColumns
            || data.row_count > kMediaMaxDataTableRows)
        {
            return AssetError::InvalidData;
        }
        const std::size_t rows = data.row_count;
        const std::size_t bitmap_bytes = (rows + 7u) / 8u;

        for (std::size_t index = 0; index < column_count; ++index)
        {
            const AssetError error = check_column_data(data, index);
            if (error != AssetError::None)
            {
                return error;
            }
        }

        // 计算固定节布局：列描述符表 → 逐列（位图、值区），各节 16 字节对齐
        std::vector<ColumnLayout> layouts(column_count);
        std::size_t cursor = align16(kHeaderBytes + column_count * kColumnBytes);
        for (std::size_t index = 0; index < column_count; ++index)
        {
            const DataTableColumnData& column = data.columns[index];
            ColumnLayout& layout = layouts[index];
            layout.type = to_data_table_column_type_uint(column.type);
            layout.name_length = column.name.size();
            layout.null_bitmap_offset = rows > 0 ? cursor : 0;
            if (rows > 0)
            {
                cursor += bitmap_bytes;
            }
            cursor = align16(cursor);
            layout.values_offset = cursor;
            cursor += column.type == DataTableColumnType::String ? (rows + 1u) * sizeof(std::uint32_t)
                                                                 : rows * sizeof(std::uint64_t);
            cursor = align16(cursor);
            if (cursor > kMediaMaxDataTableTotalBytes || cursor > 0xFFFF'FFFFull)
            {
                return AssetError::OutOfBudget;
            }
        }
        const std::size_t pool_offset = cursor;

        // 构造字符串池：列名区（列顺序），随后是 String 列单元格区（列顺序、行顺序）
        std::string pool;
        for (std::size_t index = 0; index < column_count; ++index)
        {
            layouts[index].name_offset = pool.size();
            pool.append(data.columns[index].name);
        }
        for (std::size_t index = 0; index < column_count; ++index)
        {
            const DataTableColumnData& column = data.columns[index];
            if (column.type != DataTableColumnType::String)
            {
                continue;
            }
            ColumnLayout& layout = layouts[index];
            layout.string_offset = pool.size();
            layout.string_offsets.resize(rows + 1u);
            layout.string_offsets[0] = static_cast<std::uint32_t>(pool.size());
            for (std::size_t row = 0; row < rows; ++row)
            {
                if (!is_null_flag(column.is_null, row))
                {
                    pool.append(column.string_values[row]);
                }
                layout.string_offsets[row + 1u] = static_cast<std::uint32_t>(pool.size());
            }
            if (pool.size() > kMediaMaxDataTableStringPoolBytes)
            {
                return AssetError::OutOfBudget;
            }
        }
        if (pool.size() > kMediaMaxDataTableStringPoolBytes)
        {
            return AssetError::OutOfBudget;
        }
        const std::size_t total_bytes = pool_offset + pool.size();
        if (total_bytes > kMediaMaxDataTableTotalBytes || total_bytes > 0xFFFF'FFFFull)
        {
            return AssetError::OutOfBudget;
        }

        out.assign(total_bytes, std::byte{ 0 });
        write_u32_le(out.data() + kHeaderMagic, kMagicLe);
        write_u16_le(out.data() + kHeaderSchema, static_cast<std::uint16_t>(kDataTablePayloadSchemaVersion));
        write_u16_le(out.data() + kHeaderBytesAt, static_cast<std::uint16_t>(kHeaderBytes));
        write_u32_le(out.data() + kHeaderFlags, 0);
        write_u32_le(out.data() + kHeaderRows, data.row_count);
        write_u32_le(out.data() + kHeaderColumns, static_cast<std::uint32_t>(column_count));
        write_u32_le(out.data() + kHeaderColumnsOffset, static_cast<std::uint32_t>(kHeaderBytes));
        write_u32_le(out.data() + kHeaderPoolOffset, static_cast<std::uint32_t>(pool_offset));
        write_u32_le(out.data() + kHeaderPoolBytes, static_cast<std::uint32_t>(pool.size()));
        write_u32_le(out.data() + kHeaderBitmapBytes, static_cast<std::uint32_t>(bitmap_bytes));
        write_u64_le(out.data() + kHeaderTotalBytes, static_cast<std::uint64_t>(total_bytes));

        for (std::size_t index = 0; index < column_count; ++index)
        {
            const DataTableColumnData& column = data.columns[index];
            const ColumnLayout& layout = layouts[index];
            std::byte* entry = out.data() + kHeaderBytes + index * kColumnBytes;
            write_u32_le(entry + 0, static_cast<std::uint32_t>(layout.name_offset));
            write_u32_le(entry + 4, static_cast<std::uint32_t>(layout.name_length));
            write_u32_le(entry + 8, layout.type);
            write_u32_le(entry + 12, static_cast<std::uint32_t>(layout.null_bitmap_offset));
            write_u32_le(entry + 16, static_cast<std::uint32_t>(layout.values_offset));
            write_u32_le(entry + 20, column.type == DataTableColumnType::String
                ? static_cast<std::uint32_t>(layout.string_offset) : 0u);

            if (rows > 0)
            {
                std::byte* bitmap = out.data() + layout.null_bitmap_offset;
                for (std::size_t row = 0; row < rows; ++row)
                {
                    if (is_null_flag(column.is_null, row))
                    {
                        const std::size_t byte_index = row >> 3;
                        const unsigned mask = 1u << (row & 7u);
                        bitmap[byte_index] = static_cast<std::byte>(
                            static_cast<unsigned>(bitmap[byte_index]) | mask);
                    }
                }
            }

            std::byte* values = out.data() + layout.values_offset;
            switch (column.type)
            {
            case DataTableColumnType::String:
                for (std::size_t row = 0; row <= rows; ++row)
                {
                    write_u32_le(values + row * sizeof(std::uint32_t), layout.string_offsets[row]);
                }
                break;
            case DataTableColumnType::Int64:
                for (std::size_t row = 0; row < rows; ++row)
                {
                    const std::int64_t value = is_null_flag(column.is_null, row) ? 0 : column.int_values[row];
                    write_u64_le(values + row * sizeof(std::uint64_t), static_cast<std::uint64_t>(value));
                }
                break;
            case DataTableColumnType::Float64:
                for (std::size_t row = 0; row < rows; ++row)
                {
                    const double value = is_null_flag(column.is_null, row) ? 0.0 : column.float_values[row];
                    write_f64_le(values + row * sizeof(std::uint64_t), value);
                }
                break;
            default:
                return AssetError::InvalidData;
            }
        }
        if (!pool.empty())
        {
            std::memcpy(out.data() + pool_offset, pool.data(), pool.size());
        }
        return AssetError::None;
    }

    AssetError validate_data_table_payload(ByteView payload) noexcept
    {
        if (payload.data == nullptr || payload.size < kHeaderBytes)
        {
            return AssetError::InvalidData;
        }
        if (payload.size > kMediaMaxDataTableTotalBytes)
        {
            return AssetError::OutOfBudget;
        }
        const std::byte* bytes = payload.data;
        if (read_u32_le(bytes + kHeaderMagic) != kMagicLe
            || read_u16_le(bytes + kHeaderSchema) != static_cast<std::uint16_t>(kDataTablePayloadSchemaVersion)
            || read_u16_le(bytes + kHeaderBytesAt) != static_cast<std::uint16_t>(kHeaderBytes)
            || read_u32_le(bytes + kHeaderFlags) != 0
            || read_u32_le(bytes + kHeaderColumnsOffset) != static_cast<std::uint32_t>(kHeaderBytes))
        {
            return AssetError::InvalidData;
        }
        if (!is_zero_block(bytes + kHeaderReserved, kHeaderReservedBytes))
        {
            return AssetError::InvalidData;
        }
        const std::uint32_t row_count = read_u32_le(bytes + kHeaderRows);
        const std::uint32_t column_count = read_u32_le(bytes + kHeaderColumns);
        const std::uint32_t pool_offset = read_u32_le(bytes + kHeaderPoolOffset);
        const std::uint32_t pool_bytes = read_u32_le(bytes + kHeaderPoolBytes);
        const std::uint32_t bitmap_bytes = read_u32_le(bytes + kHeaderBitmapBytes);
        const std::uint64_t total_bytes = read_u64_le(bytes + kHeaderTotalBytes);
        if (total_bytes != static_cast<std::uint64_t>(payload.size))
        {
            return AssetError::InvalidData;
        }
        if (row_count > kMediaMaxDataTableRows || column_count > kMediaMaxDataTableColumns)
        {
            return AssetError::OutOfBudget;
        }
        if (column_count == 0)
        {
            return AssetError::InvalidData;
        }
        const std::size_t rows = row_count;
        if (bitmap_bytes != (rows + 7u) / 8u)
        {
            return AssetError::InvalidData;
        }
        if (pool_offset > payload.size || pool_bytes > payload.size - pool_offset)
        {
            return AssetError::InvalidData;
        }

        const std::size_t columns_end = kHeaderBytes + static_cast<std::size_t>(column_count) * kColumnBytes;
        std::size_t cursor = align16(columns_end);
        if (cursor > payload.size || cursor > pool_offset)
        {
            return AssetError::InvalidData;
        }
        if (!is_zero_block(bytes + columns_end, cursor - columns_end))
        {
            return AssetError::InvalidData;
        }
        const std::byte* pool = bytes + pool_offset;
        std::string_view names[kMediaMaxDataTableColumns] = {};
        std::size_t name_cursor = 0;
        std::size_t string_cursor = 0;

        // 第一遍：列描述符、位图与值区偏移链、填充零、列名唯一性与 UTF-8
        for (std::uint32_t index = 0; index < column_count; ++index)
        {
            const std::byte* entry = bytes + kHeaderBytes + static_cast<std::size_t>(index) * kColumnBytes;
            const std::uint32_t name_offset = read_u32_le(entry + 0);
            const std::uint32_t name_length = read_u32_le(entry + 4);
            const std::uint32_t type = read_u32_le(entry + 8);
            const std::uint32_t null_bitmap_offset = read_u32_le(entry + 12);
            const std::uint32_t values_offset = read_u32_le(entry + 16);
            const std::uint32_t string_offset = read_u32_le(entry + 20);
            if (type >= to_data_table_column_type_uint(DataTableColumnType::Count))
            {
                return AssetError::InvalidData;
            }

            if (rows > 0)
            {
                if (null_bitmap_offset != cursor || cursor + bitmap_bytes > pool_offset)
                {
                    return AssetError::InvalidData;
                }
                // 末字节超出 row_count 的高位必须为 0
                const std::uint32_t used_bits = row_count & 7u;
                if (used_bits != 0)
                {
                    const unsigned high_mask = 0xFFu << used_bits;
                    if ((static_cast<unsigned>(bytes[cursor + bitmap_bytes - 1u]) & high_mask) != 0)
                    {
                        return AssetError::InvalidData;
                    }
                }
                cursor += bitmap_bytes;
                const std::size_t aligned = align16(cursor);
                if (aligned > pool_offset || !is_zero_block(bytes + cursor, aligned - cursor))
                {
                    return AssetError::InvalidData;
                }
                cursor = aligned;
            }
            else if (null_bitmap_offset != 0)
            {
                return AssetError::InvalidData;
            }

            const std::size_t values_bytes = type == to_data_table_column_type_uint(DataTableColumnType::String)
                ? (rows + 1u) * sizeof(std::uint32_t) : rows * sizeof(std::uint64_t);
            if (values_offset != cursor || cursor + values_bytes > pool_offset)
            {
                return AssetError::InvalidData;
            }
            cursor += values_bytes;
            const std::size_t aligned = align16(cursor);
            if (aligned > pool_offset || !is_zero_block(bytes + cursor, aligned - cursor))
            {
                return AssetError::InvalidData;
            }
            cursor = aligned;

            if (name_length == 0 || name_length > kMediaMaxDataTableNameBytes || name_offset != name_cursor
                || static_cast<std::size_t>(name_offset) + name_length > pool_bytes)
            {
                return AssetError::InvalidData;
            }
            const std::string_view name(reinterpret_cast<const char*>(pool + name_offset), name_length);
            if (!Types::is_valid_utf8(pool + name_offset, name_length))
            {
                return AssetError::InvalidData;
            }
            for (std::uint32_t earlier = 0; earlier < index; ++earlier)
            {
                if (names[earlier] == name)
                {
                    return AssetError::InvalidData;
                }
            }
            names[index] = name;
            name_cursor += name_length;
            if (type != to_data_table_column_type_uint(DataTableColumnType::String) && string_offset != 0)
            {
                return AssetError::InvalidData;
            }
        }
        if (cursor != pool_offset)
        {
            return AssetError::InvalidData;
        }

        // 第二遍：每列的字符串区域、位图与值区内容
        string_cursor = name_cursor;
        for (std::uint32_t index = 0; index < column_count; ++index)
        {
            const std::byte* entry = bytes + kHeaderBytes + static_cast<std::size_t>(index) * kColumnBytes;
            const std::uint32_t type = read_u32_le(entry + 8);
            const std::uint32_t null_bitmap_offset = read_u32_le(entry + 12);
            const std::uint32_t values_offset = read_u32_le(entry + 16);
            const std::uint32_t string_offset = read_u32_le(entry + 20);
            const std::byte* values = bytes + values_offset;

            if (type == to_data_table_column_type_uint(DataTableColumnType::String))
            {
                if (string_offset != string_cursor || string_cursor > pool_bytes)
                {
                    return AssetError::InvalidData;
                }
                std::uint32_t previous = read_u32_le(values);
                if (previous != string_offset)
                {
                    return AssetError::InvalidData;
                }
                for (std::size_t row = 0; row < rows; ++row)
                {
                    const std::uint32_t next = read_u32_le(values + (row + 1u) * sizeof(std::uint32_t));
                    if (next < previous || next > pool_bytes)
                    {
                        return AssetError::InvalidData;
                    }
                    bool is_null = false;
                    if (rows > 0)
                    {
                        const std::size_t byte_index = row >> 3;
                        const unsigned mask = 1u << (row & 7u);
                        is_null = (static_cast<unsigned>(bytes[null_bitmap_offset + byte_index]) & mask) != 0;
                    }
                    if (is_null && next != previous)
                    {
                        return AssetError::InvalidData;
                    }
                    if (!Types::is_valid_utf8(pool + previous, next - previous))
                    {
                        return AssetError::InvalidData;
                    }
                    previous = next;
                }
                string_cursor = previous;
            }
            else
            {
                for (std::size_t row = 0; row < rows; ++row)
                {
                    const std::size_t byte_index = row >> 3;
                    const unsigned mask = 1u << (row & 7u);
                    const bool is_null = (static_cast<unsigned>(bytes[null_bitmap_offset + byte_index]) & mask) != 0;
                    const std::byte* slot = values + row * sizeof(std::uint64_t);
                    if (type == to_data_table_column_type_uint(DataTableColumnType::Int64))
                    {
                        if (is_null && read_u64_le(slot) != 0)
                        {
                            return AssetError::InvalidData;
                        }
                    }
                    else if (type == to_data_table_column_type_uint(DataTableColumnType::Float64))
                    {
                        const double value = read_f64_le(slot);
                        if (is_null && read_u64_le(slot) != 0)
                        {
                            return AssetError::InvalidData;
                        }
                        if (!is_null && !std::isfinite(value))
                        {
                            return AssetError::InvalidData;
                        }
                    }
                    else
                    {
                        return AssetError::InvalidData;
                    }
                }
            }
        }
        if (string_cursor != pool_bytes)
        {
            return AssetError::InvalidData;
        }
        return AssetError::None;
    }
} // namespace ID::Asset::Detail
