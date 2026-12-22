#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "Core/Core.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Core/AssetType.hpp"

/**
 *  DataTable：表格数据资源的默认 CPU 数据契约（专项设计 4.2 的 TypeCode 4）。
 *
 *  - 类型键 `id.data_table`、内置类型编号 4；默认布局 `default`（布局索引 0、视图版本 1、载荷对齐 8）；
 *  - 规范载荷（Schema v1）由 64 字节小端头、列描述符表、逐列定宽区与字符串池组成，节间零填充、
 *    每节 16 字节对齐，同一张表只有唯一字节编码：
 *      头 0..3 magic "DTBL" | 4 schema u16=1 | 6 header_bytes u16=64 | 8 flags u32=0 |
 *      12 row_count u32 | 16 column_count u32 | 20 columns_offset u32=64 | 24 string_pool_offset u32 |
 *      28 string_pool_bytes u32 | 32 null_bitmap_bytes u32 | 36 reserved0 u32=0 |
 *      40 total_bytes u64 | 48 16 字节零保留
 *    列描述符表紧跟头（每项 24 字节，字段名与顺序见 `DataTableColumn`）；其后按列顺序依次存放该列的
 *    空值位图（`ceil(row_count/8)` 字节，位为 1 表示空值）与值区：`Int64` / `Float64` 列为 `row_count`
 *    个小端定宽值（空值槽写 0），`String` 列为 `row_count + 1` 个 u32 绝对字符串池偏移（长度 =
 *    相邻两项之差，空值行相邻两项相等）；最后是 `string_pool`：先按列顺序存放全部列名的 UTF-8 字节，
 *    再按（列顺序、行顺序）存放全部 `String` 列的非空单元格字节；
 *  - 列类型：`String`（变长、UTF-8）、`Int64`、`Float64`（有限）；空值由位图独立表达，与空字符串区分；
 *  - 导入：`.csv` / `.tsv` 按 RFC 4180 引号规则解析，首条记录为列名（非空、唯一），之后每条记录的字段数
 *    必须与列数一致；未加引号的空字段表示空值，加引号的空串 `""` 表示空字符串；列类型按下述确定规则
 *    推断：全部单元格为空值的列为 `String`；全部非空单元格都是未加引号且严格可解析的 int64 判定为
 *    `Int64`；否则若都是未加引号且严格可解析的有限 double 判定为 `Float64`；其余为 `String`。
 *    加引号的单元格永不参与数值推断，因此导出再导入保持同一列类型；
 *  - `DataTableView` 的 `columns` / `payload` / `string_pool` 借用自 `AssetLease<DataTable>` 持有的
 *    不可变修订，不得超过租约寿命；列描述符与定宽数组按小端字节序直接映射，载荷基址 8 字节对齐、
 *    各节 16 字节对齐，满足 `std::int64_t` / `double` 读取的对齐前提（当前目标为小端平台）。
 */

namespace ID::Asset
{
    using DataTableColumnTypeUINT = std::uint32_t;

    /**
     *  列的数据类型；`Count` 是哨兵与表长，不是合法取值。
     */
    enum class DataTableColumnType : DataTableColumnTypeUINT
    {
        String  = 0,
        Int64   = 1,
        Float64 = 2,

        Count   = 3,
    };

    static_assert(sizeof(DataTableColumnType) == sizeof(DataTableColumnTypeUINT),
                  "DataTableColumnType 的底层类型必须与转换函数返回类型同宽");

    ID_FORCEINLINE constexpr DataTableColumnTypeUINT to_data_table_column_type_uint(DataTableColumnType type) noexcept
    {
        return static_cast<DataTableColumnTypeUINT>(type);
    }

    ID_FORCEINLINE constexpr DataTableColumnType to_data_table_column_type(DataTableColumnTypeUINT value) noexcept
    {
        return static_cast<DataTableColumnType>(value);
    }

    inline constexpr std::string_view   kTypeKeyDataTable                  = "id.data_table";
    inline constexpr AssetTypeUINT      kDataTableTypeCode                 = 4;
    inline constexpr std::uint32_t      kDataTablePayloadSchemaVersion     = 1;
    inline constexpr std::size_t        kDataTablePayloadHeaderBytes       = 64;

    // 源格式键
    inline constexpr std::string_view   kDataTableFormatKeyCsvV1           = "csv.v1";
    inline constexpr std::string_view   kDataTableFormatKeyTsvV1           = "tsv.v1";

    /**
     *  规范载荷内的列描述符（24 字节，小端字段；`type` 存 `DataTableColumnType` 的底层值）。
     *  所有偏移量都是相对规范载荷起点的绝对字节偏移，`string_offset` 相对字符串池。
     */
    struct DataTableColumn
    {
        std::uint32_t   name_offset             = 0;    // 列名在 string_pool 的字节偏移
        std::uint32_t   name_length             = 0;    // 列名字节数
        std::uint32_t   type                    = 0;    // DataTableColumnType 底层值
        std::uint32_t   null_bitmap_offset      = 0;    // 空值位图偏移；row_count 为 0 时为 0
        std::uint32_t   values_offset           = 0;    // 值区偏移（定宽数组或 u32 偏移数组）
        std::uint32_t   string_offset           = 0;    // String 列单元格区在 string_pool 的起始偏移；其它列为 0
    };

    static_assert(std::is_trivially_copyable_v<DataTableColumn>, "DataTableColumn 必须可平凡复制");
    static_assert(std::is_standard_layout_v<DataTableColumn>, "DataTableColumn 必须标准布局");
    static_assert(sizeof(DataTableColumn) == 24, "DataTableColumn 必须是 24 字节的定长列描述符");

    /**
     *  DataTable 的只读 CPU 视图：各 span 借用自底层不可变修订，本视图不拥有内存。
     *  @note 借用自 `AssetLease<DataTable>::view()`，不得超过租约寿命；默认视图为空
     */
    struct DataTableView
    {
        std::uint32_t                       row_count   = 0;
        std::span<const DataTableColumn>    columns{};      // 列描述符表（规范载荷内的定长记录）
        std::string_view                    string_pool{};  // 列名与字符串单元格的 UTF-8 字节池
        std::span<const std::byte>          payload{};      // 规范载荷整体（按列的 values_offset 取定宽数组）
    };

    static_assert(std::is_trivially_copyable_v<DataTableView>, "DataTableView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<DataTableView>, "DataTableView 必须标准布局");

    /**
     *  DataTable 类型标签；只用于模板参数与 traits 接线，不承载数据。
     */
    struct DataTable
    {
    };

    /**
     *  @brief 取第 column_index 列的描述符
     *  @param view 已构造的视图
     *  @param column_index 列下标
     *  @return 合法下标返回描述符指针；越界返回 nullptr
     */
    ID_FORCEINLINE const DataTableColumn* datatable_column_at(const DataTableView& view, std::uint32_t column_index) noexcept
    {
        if (column_index >= view.columns.size())
        {
            return nullptr;
        }
        return &view.columns[column_index];
    }

    /**
     *  @brief 取列名（UTF-8 字节视图）
     *  @return 越界或偏移非法返回空串
     */
    inline std::string_view datatable_column_name(const DataTableView& view, std::uint32_t column_index) noexcept
    {
        const DataTableColumn* column = datatable_column_at(view, column_index);
        if (column == nullptr || column->name_offset > view.string_pool.size()
            || column->name_length > view.string_pool.size() - column->name_offset)
        {
            return {};
        }
        return view.string_pool.substr(column->name_offset, column->name_length);
    }

    /**
     *  @brief 取列类型
     *  @param view 已构造的视图
     *  @param column_index 列下标
     *  @return 合法时返回列类型；越界或类型值非法时返回 `DataTableColumnType::Count`
     */
    inline DataTableColumnType datatable_column_type(const DataTableView& view, std::uint32_t column_index) noexcept
    {
        const DataTableColumn* column = datatable_column_at(view, column_index);
        if (column == nullptr || column->type >= to_data_table_column_type_uint(DataTableColumnType::Count))
        {
            return DataTableColumnType::Count;
        }
        return to_data_table_column_type(column->type);
    }

    /**
     *  @brief 取列的空值位图（位为 1 表示该行为空值，位序按行号从低到高）
     *  @return 空值位图；越界或偏移非法返回空 span
     */
    inline std::span<const std::byte> datatable_column_null_bitmap(const DataTableView& view, std::uint32_t column_index) noexcept
    {
        const DataTableColumn* column = datatable_column_at(view, column_index);
        if (column == nullptr || view.row_count == 0)
        {
            return {};
        }
        const std::size_t bitmap_bytes = (static_cast<std::size_t>(view.row_count) + 7u) / 8u;
        if (column->null_bitmap_offset <= kDataTablePayloadHeaderBytes || bitmap_bytes > view.payload.size()
            || column->null_bitmap_offset > view.payload.size() - bitmap_bytes)
        {
            return {};
        }
        return view.payload.subspan(column->null_bitmap_offset, bitmap_bytes);
    }

    /**
     *  @brief 第 row 行第 column_index 列是否为空值
     *  @return 越界、类型或偏移非法时返回 false
     */
    inline bool datatable_cell_is_null(const DataTableView& view, std::uint32_t column_index, std::uint32_t row) noexcept
    {
        if (row >= view.row_count)
        {
            return false;
        }
        const std::span<const std::byte> bitmap = datatable_column_null_bitmap(view, column_index);
        if (bitmap.empty())
        {
            return false;
        }
        const std::size_t byte_index = static_cast<std::size_t>(row) >> 3;
        const unsigned mask = 1u << (row & 7u);
        return (static_cast<unsigned>(bitmap[byte_index]) & mask) != 0;
    }

    /**
     *  @brief 取 `Int64` 列的值数组（长度等于 row_count；空值行写 0，是否空值查位图）
     *  @return 非 `Int64` 列、越界或偏移非法时返回空 span
     */
    inline std::span<const std::int64_t> datatable_column_int_values(const DataTableView& view, std::uint32_t column_index) noexcept
    {
        const DataTableColumn* column = datatable_column_at(view, column_index);
        if (column == nullptr || column->type != to_data_table_column_type_uint(DataTableColumnType::Int64))
        {
            return {};
        }
        const std::size_t bytes = static_cast<std::size_t>(view.row_count) * sizeof(std::int64_t);
        if ((column->values_offset % 8u) != 0 || column->values_offset > view.payload.size()
            || bytes > view.payload.size() - column->values_offset)
        {
            return {};
        }
        return std::span<const std::int64_t>(
            reinterpret_cast<const std::int64_t*>(view.payload.data() + column->values_offset), view.row_count);
    }

    /**
     *  @brief 取 `Float64` 列的值数组（长度等于 row_count；空值行写 0，是否空值查位图）
     *  @return 非 `Float64` 列、越界或偏移非法时返回空 span
     */
    inline std::span<const double> datatable_column_float_values(const DataTableView& view, std::uint32_t column_index) noexcept
    {
        const DataTableColumn* column = datatable_column_at(view, column_index);
        if (column == nullptr || column->type != to_data_table_column_type_uint(DataTableColumnType::Float64))
        {
            return {};
        }
        const std::size_t bytes = static_cast<std::size_t>(view.row_count) * sizeof(double);
        if ((column->values_offset % 8u) != 0 || column->values_offset > view.payload.size()
            || bytes > view.payload.size() - column->values_offset)
        {
            return {};
        }
        return std::span<const double>(
            reinterpret_cast<const double*>(view.payload.data() + column->values_offset), view.row_count);
    }

    /**
     *  @brief 取 `String` 列的字符串池偏移数组（`row_count + 1` 项，绝对偏移，单调不减）
     *  @return 非 `String` 列、越界或偏移非法时返回空 span
     */
    inline std::span<const std::uint32_t> datatable_column_string_offsets(const DataTableView& view, std::uint32_t column_index) noexcept
    {
        const DataTableColumn* column = datatable_column_at(view, column_index);
        if (column == nullptr || column->type != to_data_table_column_type_uint(DataTableColumnType::String))
        {
            return {};
        }
        const std::size_t count = static_cast<std::size_t>(view.row_count) + 1u;
        if ((column->values_offset % 4u) != 0 || column->values_offset > view.payload.size()
            || count > (view.payload.size() - column->values_offset) / sizeof(std::uint32_t))
        {
            return {};
        }
        return std::span<const std::uint32_t>(
            reinterpret_cast<const std::uint32_t*>(view.payload.data() + column->values_offset), count);
    }

    /**
     *  @brief 取 `String` 列第 row 行的单元格文本
     *  @return 空值行、越界、类型不符或偏移非法时返回空视图（空值与空串需用 `datatable_cell_is_null` 区分）
     */
    inline std::string_view datatable_string_cell(const DataTableView& view, std::uint32_t column_index, std::uint32_t row) noexcept
    {
        if (row >= view.row_count || datatable_cell_is_null(view, column_index, row))
        {
            return {};
        }
        const std::span<const std::uint32_t> offsets = datatable_column_string_offsets(view, column_index);
        if (offsets.size() != static_cast<std::size_t>(view.row_count) + 1u)
        {
            return {};
        }
        const std::uint32_t begin = offsets[row];
        const std::uint32_t end = offsets[row + 1u];
        if (begin > end || end > view.string_pool.size())
        {
            return {};
        }
        return view.string_pool.substr(begin, end - begin);
    }

    namespace Detail
    {
        ID_FORCEINLINE constexpr std::uint16_t datatable_read_u16(const std::byte* data) noexcept
        {
            return static_cast<std::uint16_t>(static_cast<unsigned>(data[0])
                | (static_cast<unsigned>(data[1]) << 8));
        }

        ID_FORCEINLINE constexpr std::uint32_t datatable_read_u32(const std::byte* data) noexcept
        {
            return static_cast<std::uint32_t>(static_cast<unsigned>(data[0]))
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[1])) << 8)
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[2])) << 16)
                | (static_cast<std::uint32_t>(static_cast<unsigned>(data[3])) << 24);
        }

        ID_FORCEINLINE constexpr std::uint64_t datatable_read_u64(const std::byte* data) noexcept
        {
            return static_cast<std::uint64_t>(datatable_read_u32(data))
                | (static_cast<std::uint64_t>(datatable_read_u32(data + 4)) << 32);
        }
    } // namespace Detail

    template <>
    struct AssetTraits<DataTable>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = static_cast<AssetType>(kDataTableTypeCode);
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = DataTableView;

        /**
         *  @brief 在已校验的规范载荷上切出只读视图
         *  @param data 规范载荷起址；必须按 8 字节对齐
         *  @param size 载荷字节数
         *  @return 头部、范围或枚举非法时返回空视图；不做单元格内容语义校验
         */
        static constexpr View make_view(const void* data, std::size_t size) noexcept
        {
            if (data == nullptr || size < kDataTablePayloadHeaderBytes)
            {
                return View{};
            }
            const std::byte* bytes = static_cast<const std::byte*>(data);
            // 'D' 'T' 'B' 'L' 按小端 u32 拼出的常量
            if (Detail::datatable_read_u32(bytes + 0) != 0x4C425444u)
            {
                return View{};
            }
            if (Detail::datatable_read_u16(bytes + 4) != static_cast<std::uint16_t>(kDataTablePayloadSchemaVersion)
                || Detail::datatable_read_u16(bytes + 6) != static_cast<std::uint16_t>(kDataTablePayloadHeaderBytes))
            {
                return View{};
            }
            const std::uint32_t flags = Detail::datatable_read_u32(bytes + 8);
            const std::uint32_t row_count = Detail::datatable_read_u32(bytes + 12);
            const std::uint32_t column_count = Detail::datatable_read_u32(bytes + 16);
            const std::uint32_t columns_offset = Detail::datatable_read_u32(bytes + 20);
            const std::uint32_t pool_offset = Detail::datatable_read_u32(bytes + 24);
            const std::uint32_t pool_bytes = Detail::datatable_read_u32(bytes + 28);
            const std::uint32_t reserved0 = Detail::datatable_read_u32(bytes + 36);
            const std::uint64_t total_bytes = Detail::datatable_read_u64(bytes + 40);
            if (flags != 0 || reserved0 != 0 || columns_offset != kDataTablePayloadHeaderBytes
                || total_bytes != static_cast<std::uint64_t>(size))
            {
                return View{};
            }
            const std::uint64_t columns_bytes = static_cast<std::uint64_t>(column_count) * sizeof(DataTableColumn);
            if (columns_bytes > size - kDataTablePayloadHeaderBytes)
            {
                return View{};
            }
            if (pool_offset > size || pool_bytes > size - pool_offset)
            {
                return View{};
            }
            View view{};
            view.row_count = row_count;
            view.columns = std::span<const DataTableColumn>(
                reinterpret_cast<const DataTableColumn*>(bytes + kDataTablePayloadHeaderBytes), column_count);
            view.string_pool = std::string_view(reinterpret_cast<const char*>(bytes + pool_offset), pool_bytes);
            view.payload = std::span<const std::byte>(bytes, size);
            return view;
        }
    };

    static_assert(IsAssetType<DataTable>, "AssetTraits<DataTable> 接线不完整");
    static_assert(to_asset_type_uint(AssetTraits<DataTable>::kType) == kDataTableTypeCode
                  && kDataTableTypeCode >= kBuiltinTypeCodeFirst && kDataTableTypeCode <= kBuiltinTypeCodeLast,
                  "DataTable 的类型编号必须是内置编号 4");
} // namespace ID::Asset
