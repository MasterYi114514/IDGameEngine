#include "Import/Mesh/ModelPayload.hpp"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string_view>
#include <type_traits>

#include "IDAssetLifeCycle.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：Model 规范载荷的校验、磁盘 Schema v1 编解码、CPU 规范块构建与视图实现。
 *
 *  - 磁盘编码逐字段小端写出，节按 16 字节对齐、节间与节后零填充；解码要求偏移、计数与填充精确
 *    等于规范布局；
 *  - CPU 规范块用本机表示的私有头（`ModelCpuHeader`）加真实构造的 `ModelNode` /
 *    `ModelMaterialBinding` 对象与字符池；`build_model_view` 只做 O(1) 头部与布局校验；
 *  - 任何失败都不返回半成品。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::uint32_t kModelCpuMagic       = 0x4C444F4Du;     // "MODL" 的小端 u32
        constexpr std::uint32_t kModelCpuVersion     = 1u;
        constexpr std::size_t   kModelDiskHeaderSize = kModelPayloadHeaderBytes;

        constexpr std::size_t kDiskOffsetMagic       = 0;
        constexpr std::size_t kDiskOffsetVersion     = 4;
        constexpr std::size_t kDiskOffsetHeaderBytes = 6;
        constexpr std::size_t kDiskOffsetFlags       = 8;
        constexpr std::size_t kDiskOffsetNodeCount   = 12;
        constexpr std::size_t kDiskOffsetBindingCount = 16;
        constexpr std::size_t kDiskOffsetPoolBytes   = 20;
        constexpr std::size_t kDiskOffsetNodes       = 24;
        constexpr std::size_t kDiskOffsetBindings    = 28;
        constexpr std::size_t kDiskOffsetPool        = 32;
        constexpr std::size_t kDiskOffsetTotalBytes  = 36;
        constexpr std::size_t kDiskOffsetReserved    = 40;

        struct ModelCpuHeader
        {
            std::uint32_t   magic;
            std::uint32_t   version;
            std::uint32_t   node_count;
            std::uint32_t   binding_count;
            std::uint32_t   pool_bytes;
            std::uint32_t   nodes_offset;
            std::uint32_t   bindings_offset;
            std::uint32_t   pool_offset;
            std::uint32_t   total_bytes;
            std::uint32_t   reserved[3];
        };

        static_assert(std::is_trivially_copyable_v<ModelCpuHeader>, "ModelCpuHeader 必须可平凡复制");
        static_assert(std::is_standard_layout_v<ModelCpuHeader>, "ModelCpuHeader 必须标准布局");
        static_assert(sizeof(ModelCpuHeader) == 48, "ModelCpuHeader 固定 12 个 32 位字段且无填充");
        static_assert(alignof(ModelCpuHeader) == 4, "ModelCpuHeader 只含 32 位字段");

        struct ModelLayout
        {
            std::uint64_t   total_bytes     = 0;
            std::uint64_t   nodes_offset    = 0;
            std::uint64_t   bindings_offset = 0;
            std::uint64_t   pool_offset     = 0;
        };

        ID_FORCEINLINE std::uint64_t align16(std::uint64_t value) noexcept
        {
            return (value + 15u) & ~std::uint64_t{ 15 };
        }

        ID_FORCEINLINE std::uint64_t align_up(std::uint64_t value, std::uint64_t alignment) noexcept
        {
            return (value + (alignment - 1u)) & ~(alignment - 1u);
        }

        void place_section(std::uint64_t& cursor, std::uint64_t size, std::uint64_t alignment,
                           std::uint64_t& offset) noexcept
        {
            if (size == 0)
            {
                offset = 0;
                return;
            }
            const std::uint64_t aligned = align_up(cursor, alignment);
            offset = aligned;
            cursor = aligned + size;
        }

        // 磁盘 Schema v1 布局：所有节起点 16 字节对齐
        ModelLayout compute_disk_layout(std::uint64_t node_count, std::uint64_t binding_count,
                                        std::uint64_t pool_bytes) noexcept
        {
            ModelLayout layout{};
            std::uint64_t cursor = kModelDiskHeaderSize;
            place_section(cursor, node_count * kModelNodeRecordBytes, 16, layout.nodes_offset);
            place_section(cursor, binding_count * kModelBindingRecordBytes, 16, layout.bindings_offset);
            place_section(cursor, pool_bytes, 16, layout.pool_offset);
            layout.total_bytes = cursor;
            return layout;
        }

        // CPU 规范块布局：私有头 + 按对象自然对齐的节点/绑定节 + 字符池
        ModelLayout compute_cpu_layout(std::uint64_t node_count, std::uint64_t binding_count,
                                       std::uint64_t pool_bytes) noexcept
        {
            ModelLayout layout{};
            std::uint64_t cursor = sizeof(ModelCpuHeader);
            place_section(cursor, node_count * sizeof(ModelNode), alignof(ModelNode), layout.nodes_offset);
            place_section(cursor, binding_count * sizeof(ModelMaterialBinding), alignof(ModelMaterialBinding),
                          layout.bindings_offset);
            place_section(cursor, pool_bytes, alignof(char), layout.pool_offset);
            layout.total_bytes = cursor;
            return layout;
        }

        void write_u16_le(std::byte* destination, std::uint16_t value) noexcept
        {
            destination[0] = static_cast<std::byte>(value & 0xFFu);
            destination[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
        }

        void write_u32_le(std::byte* destination, std::uint32_t value) noexcept
        {
            destination[0] = static_cast<std::byte>(value & 0xFFu);
            destination[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
            destination[2] = static_cast<std::byte>((value >> 16) & 0xFFu);
            destination[3] = static_cast<std::byte>((value >> 24) & 0xFFu);
        }

        void write_float_le(std::byte* destination, float value) noexcept
        {
            write_u32_le(destination, std::bit_cast<std::uint32_t>(value));
        }

        std::uint16_t read_u16_le(const std::byte* source) noexcept
        {
            return static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(source[0]))
                 | static_cast<std::uint16_t>(
                     static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(source[1])) << 8);
        }

        std::uint32_t read_u32_le(const std::byte* source) noexcept
        {
            const std::uint32_t b0 = std::to_integer<std::uint8_t>(source[0]);
            const std::uint32_t b1 = std::to_integer<std::uint8_t>(source[1]);
            const std::uint32_t b2 = std::to_integer<std::uint8_t>(source[2]);
            const std::uint32_t b3 = std::to_integer<std::uint8_t>(source[3]);
            return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
        }

        float read_float_le(const std::byte* source) noexcept
        {
            return std::bit_cast<float>(read_u32_le(source));
        }

        bool valid_pool_range(std::uint32_t offset, std::uint32_t length, std::uint64_t pool_bytes) noexcept
        {
            return static_cast<std::uint64_t>(offset) <= pool_bytes
                && static_cast<std::uint64_t>(length) <= pool_bytes - static_cast<std::uint64_t>(offset);
        }

        bool utf8_subrange(const std::string& pool, std::uint32_t offset, std::uint32_t length) noexcept
        {
            if (length == 0)
            {
                return true;
            }
            const std::byte* const bytes = reinterpret_cast<const std::byte*>(pool.data()) + offset;
            return Types::is_valid_utf8(bytes, length);
        }

        bool is_zero_range(const std::byte* base, std::uint64_t begin, std::uint64_t end) noexcept
        {
            for (std::uint64_t index = begin; index < end; ++index)
            {
                if (std::to_integer<std::uint8_t>(base[index]) != 0)
                {
                    return false;
                }
            }
            return true;
        }

        bool has_zero_padding(const std::byte* base, const ModelLayout& layout, const std::uint64_t offsets[3],
                              const std::uint64_t sizes[3], std::uint64_t header_bytes) noexcept
        {
            std::uint64_t cursor = header_bytes;
            for (std::size_t section = 0; section < 3; ++section)
            {
                if (sizes[section] == 0)
                {
                    continue;
                }
                if (offsets[section] < cursor || !is_zero_range(base, cursor, offsets[section]))
                {
                    return false;
                }
                cursor = offsets[section] + sizes[section];
            }
            return cursor <= layout.total_bytes && is_zero_range(base, cursor, layout.total_bytes);
        }
    } // namespace

    Result<void> validate_model_data(const ModelData& data, const ModelPayloadLimits& limits)
    {
        constexpr std::uint64_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();
        const std::uint64_t node_count = data.nodes.size();
        const std::uint64_t binding_count = data.material_bindings.size();
        const std::uint64_t pool_bytes = data.string_pool.size();

        if (node_count > limits.max_nodes || node_count > kMaxU32)
        {
            set_error_text("Model 校验：节点数超过配额");
            return AssetError::OutOfBudget;
        }
        if (binding_count > limits.max_bindings || binding_count > kMaxU32)
        {
            set_error_text("Model 校验：材质绑定数超过配额");
            return AssetError::OutOfBudget;
        }
        if (pool_bytes > limits.max_pool_bytes || pool_bytes > kMaxU32)
        {
            set_error_text("Model 校验：字符串池字节数超过配额");
            return AssetError::OutOfBudget;
        }
        if (!Types::is_valid_utf8(reinterpret_cast<const std::byte*>(data.string_pool.data()), pool_bytes))
        {
            set_error_text("Model 校验：字符串池不是合法 UTF-8");
            return AssetError::InvalidData;
        }

        for (const ModelMaterialBinding& binding : data.material_bindings)
        {
            if (!valid_pool_range(binding.name_offset, binding.name_length, pool_bytes))
            {
                set_error_text("Model 校验：材质绑定名的范围越出字符串池");
                return AssetError::InvalidData;
            }
            if (!utf8_subrange(data.string_pool, binding.name_offset, binding.name_length))
            {
                set_error_text("Model 校验：材质绑定名不是合法 UTF-8");
                return AssetError::InvalidData;
            }
        }

        for (const ModelNode& node : data.nodes)
        {
            if (node.parent != kModelRootParent && static_cast<std::uint64_t>(node.parent) >= node_count)
            {
                set_error_text("Model 校验：节点父索引越出节点数组");
                return AssetError::InvalidData;
            }
            if (!valid_pool_range(node.name_offset, node.name_length, pool_bytes)
                || !valid_pool_range(node.mesh_key_offset, node.mesh_key_length, pool_bytes))
            {
                set_error_text("Model 校验：节点名或网格键的范围越出字符串池");
                return AssetError::InvalidData;
            }
            if (!utf8_subrange(data.string_pool, node.name_offset, node.name_length)
                || !utf8_subrange(data.string_pool, node.mesh_key_offset, node.mesh_key_length))
            {
                set_error_text("Model 校验：节点名或网格键不是合法 UTF-8");
                return AssetError::InvalidData;
            }
            if (static_cast<std::uint64_t>(node.material_binding_first) > binding_count
                || static_cast<std::uint64_t>(node.material_binding_count) > binding_count
                    - static_cast<std::uint64_t>(node.material_binding_first))
            {
                set_error_text("Model 校验：节点材质绑定段越出绑定数组");
                return AssetError::InvalidData;
            }
            for (const float value : node.local_matrix)
            {
                if (!std::isfinite(value))
                {
                    set_error_text("Model 校验：局部变换包含非有限浮点值");
                    return AssetError::InvalidData;
                }
            }
        }

        // 父索引无环检查：0 = 未访问，1 = 当前链上，2 = 已确认可到达根
        if (node_count > 0)
        {
            std::vector<std::uint8_t> state(data.nodes.size(), 0);
            for (std::size_t start = 0; start < data.nodes.size(); ++start)
            {
                if (state[start] != 0)
                {
                    continue;
                }
                std::size_t cursor = start;
                while (cursor < data.nodes.size() && state[cursor] == 0)
                {
                    state[cursor] = 1;
                    const std::uint32_t parent = data.nodes[cursor].parent;
                    if (parent == kModelRootParent)
                    {
                        cursor = data.nodes.size();
                        break;
                    }
                    cursor = static_cast<std::size_t>(parent);
                }
                if (cursor < data.nodes.size() && state[cursor] == 1)
                {
                    set_error_text("Model 校验：节点父索引成环");
                    return AssetError::InvalidData;
                }
                cursor = start;
                while (cursor < data.nodes.size() && state[cursor] == 1)
                {
                    state[cursor] = 2;
                    const std::uint32_t parent = data.nodes[cursor].parent;
                    if (parent == kModelRootParent)
                    {
                        break;
                    }
                    cursor = static_cast<std::size_t>(parent);
                }
            }
        }

        const ModelLayout disk_layout = compute_disk_layout(node_count, binding_count, pool_bytes);
        const ModelLayout cpu_layout = compute_cpu_layout(node_count, binding_count, pool_bytes);
        if (disk_layout.total_bytes > limits.max_total_bytes || cpu_layout.total_bytes > limits.max_total_bytes
            || disk_layout.total_bytes > kMaxU32 || cpu_layout.total_bytes > kMaxU32)
        {
            set_error_text("Model 校验：块字节数超过配额或 32 位上限");
            return AssetError::OutOfBudget;
        }
        return Result<void>::success();
    }

    Result<std::vector<std::byte>> encode_model_payload(const ModelData& data, const ModelPayloadLimits& limits)
    {
        const Result<void> validated = validate_model_data(data, limits);
        if (!validated)
        {
            return validated.error();
        }

        const std::uint64_t node_count = data.nodes.size();
        const std::uint64_t binding_count = data.material_bindings.size();
        const std::uint64_t pool_bytes = data.string_pool.size();
        const ModelLayout layout = compute_disk_layout(node_count, binding_count, pool_bytes);

        std::vector<std::byte> block(static_cast<std::size_t>(layout.total_bytes), std::byte{ 0 });
        std::byte* const base = block.data();

        base[kDiskOffsetMagic + 0] = std::byte{ 'M' };
        base[kDiskOffsetMagic + 1] = std::byte{ 'O' };
        base[kDiskOffsetMagic + 2] = std::byte{ 'D' };
        base[kDiskOffsetMagic + 3] = std::byte{ 'L' };
        write_u16_le(base + kDiskOffsetVersion, static_cast<std::uint16_t>(kModelPayloadSchemaVersion));
        write_u16_le(base + kDiskOffsetHeaderBytes, static_cast<std::uint16_t>(kModelPayloadHeaderBytes));
        write_u32_le(base + kDiskOffsetFlags, 0u);
        write_u32_le(base + kDiskOffsetNodeCount, static_cast<std::uint32_t>(node_count));
        write_u32_le(base + kDiskOffsetBindingCount, static_cast<std::uint32_t>(binding_count));
        write_u32_le(base + kDiskOffsetPoolBytes, static_cast<std::uint32_t>(pool_bytes));
        write_u32_le(base + kDiskOffsetNodes, static_cast<std::uint32_t>(layout.nodes_offset));
        write_u32_le(base + kDiskOffsetBindings, static_cast<std::uint32_t>(layout.bindings_offset));
        write_u32_le(base + kDiskOffsetPool, static_cast<std::uint32_t>(layout.pool_offset));
        write_u32_le(base + kDiskOffsetTotalBytes, static_cast<std::uint32_t>(layout.total_bytes));

        if (layout.nodes_offset != 0)
        {
            std::byte* const destination = base + layout.nodes_offset;
            for (std::size_t i = 0; i < data.nodes.size(); ++i)
            {
                const ModelNode& node = data.nodes[i];
                std::byte* const record = destination + i * kModelNodeRecordBytes;
                write_u32_le(record + 0, node.parent);
                write_u32_le(record + 4, node.name_offset);
                write_u32_le(record + 8, node.name_length);
                write_u32_le(record + 12, node.mesh_key_offset);
                write_u32_le(record + 16, node.mesh_key_length);
                write_u32_le(record + 20, node.material_binding_first);
                write_u32_le(record + 24, node.material_binding_count);
                for (std::size_t element = 0; element < 16; ++element)
                {
                    write_float_le(record + 28 + element * sizeof(float), node.local_matrix[element]);
                }
            }
        }
        if (layout.bindings_offset != 0)
        {
            std::byte* const destination = base + layout.bindings_offset;
            for (std::size_t i = 0; i < data.material_bindings.size(); ++i)
            {
                const ModelMaterialBinding& binding = data.material_bindings[i];
                std::byte* const record = destination + i * kModelBindingRecordBytes;
                write_u32_le(record + 0, binding.name_offset);
                write_u32_le(record + 4, binding.name_length);
            }
        }
        if (layout.pool_offset != 0)
        {
            std::memcpy(base + layout.pool_offset, data.string_pool.data(), data.string_pool.size());
        }
        return block;
    }

    Result<ModelData> decode_model_payload(std::span<const std::byte> bytes, const ModelPayloadLimits& limits)
    {
        constexpr std::uint64_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();
        if (bytes.size() < kModelPayloadHeaderBytes)
        {
            set_error_text("Model 载荷解码：字节数小于 64 字节头");
            return AssetError::InvalidData;
        }
        const std::byte* const base = bytes.data();
        if (std::to_integer<std::uint8_t>(base[0]) != 'M' || std::to_integer<std::uint8_t>(base[1]) != 'O'
            || std::to_integer<std::uint8_t>(base[2]) != 'D' || std::to_integer<std::uint8_t>(base[3]) != 'L')
        {
            set_error_text("Model 载荷解码：magic 不是 MODL");
            return AssetError::InvalidData;
        }
        if (read_u16_le(base + kDiskOffsetVersion) != kModelPayloadSchemaVersion)
        {
            set_error_text("Model 载荷解码：schema_version 不受支持");
            return AssetError::UnsupportedVersion;
        }
        if (read_u16_le(base + kDiskOffsetHeaderBytes) != kModelPayloadHeaderBytes)
        {
            set_error_text("Model 载荷解码：header_bytes 必须为 64");
            return AssetError::InvalidData;
        }
        if (read_u32_le(base + kDiskOffsetFlags) != 0u)
        {
            set_error_text("Model 载荷解码：v1 头 flags 必须为 0");
            return AssetError::InvalidData;
        }
        for (std::size_t index = kDiskOffsetReserved; index < kModelPayloadHeaderBytes; ++index)
        {
            if (std::to_integer<std::uint8_t>(base[index]) != 0)
            {
                set_error_text("Model 载荷解码：reserved 区域必须为 0");
                return AssetError::InvalidData;
            }
        }

        const std::uint32_t node_count = read_u32_le(base + kDiskOffsetNodeCount);
        const std::uint32_t binding_count = read_u32_le(base + kDiskOffsetBindingCount);
        const std::uint32_t pool_bytes = read_u32_le(base + kDiskOffsetPoolBytes);
        const std::uint32_t nodes_offset = read_u32_le(base + kDiskOffsetNodes);
        const std::uint32_t bindings_offset = read_u32_le(base + kDiskOffsetBindings);
        const std::uint32_t pool_offset = read_u32_le(base + kDiskOffsetPool);
        const std::uint32_t total_bytes = read_u32_le(base + kDiskOffsetTotalBytes);

        if (node_count > limits.max_nodes || binding_count > limits.max_bindings
            || pool_bytes > limits.max_pool_bytes)
        {
            set_error_text("Model 载荷解码：节点数、绑定数或池字节数超过配额");
            return AssetError::OutOfBudget;
        }
        if (static_cast<std::uint64_t>(total_bytes) != static_cast<std::uint64_t>(bytes.size()))
        {
            set_error_text("Model 载荷解码：total_bytes 与输入字节数不一致");
            return AssetError::InvalidData;
        }
        if (total_bytes > limits.max_total_bytes)
        {
            set_error_text("Model 载荷解码：块字节数超过配额");
            return AssetError::OutOfBudget;
        }

        const ModelLayout layout = compute_disk_layout(node_count, binding_count, pool_bytes);
        if (layout.nodes_offset != nodes_offset || layout.bindings_offset != bindings_offset
            || layout.pool_offset != pool_offset || layout.total_bytes != total_bytes)
        {
            set_error_text("Model 载荷解码：节偏移或总长不符合规范布局");
            return AssetError::InvalidData;
        }
        if (layout.total_bytes > kMaxU32)
        {
            set_error_text("Model 载荷解码：块字节数超过 32 位上限");
            return AssetError::OutOfBudget;
        }

        const std::uint64_t offsets[3] = { layout.nodes_offset, layout.bindings_offset, layout.pool_offset };
        const std::uint64_t sizes[3] = {
            static_cast<std::uint64_t>(node_count) * kModelNodeRecordBytes,
            static_cast<std::uint64_t>(binding_count) * kModelBindingRecordBytes,
            static_cast<std::uint64_t>(pool_bytes),
        };
        if (!has_zero_padding(base, layout, offsets, sizes, kModelPayloadHeaderBytes))
        {
            set_error_text("Model 载荷解码：节间或节后填充字节必须为 0");
            return AssetError::InvalidData;
        }

        ModelData data{};
        if (layout.nodes_offset != 0)
        {
            const std::byte* const source = base + layout.nodes_offset;
            data.nodes.resize(node_count);
            for (std::size_t i = 0; i < node_count; ++i)
            {
                const std::byte* const record = source + i * kModelNodeRecordBytes;
                ModelNode& node = data.nodes[i];
                node.parent = read_u32_le(record + 0);
                node.name_offset = read_u32_le(record + 4);
                node.name_length = read_u32_le(record + 8);
                node.mesh_key_offset = read_u32_le(record + 12);
                node.mesh_key_length = read_u32_le(record + 16);
                node.material_binding_first = read_u32_le(record + 20);
                node.material_binding_count = read_u32_le(record + 24);
                for (std::size_t element = 0; element < 16; ++element)
                {
                    node.local_matrix[element] = read_float_le(record + 28 + element * sizeof(float));
                }
            }
        }
        if (layout.bindings_offset != 0)
        {
            const std::byte* const source = base + layout.bindings_offset;
            data.material_bindings.resize(binding_count);
            for (std::size_t i = 0; i < binding_count; ++i)
            {
                const std::byte* const record = source + i * kModelBindingRecordBytes;
                data.material_bindings[i].name_offset = read_u32_le(record + 0);
                data.material_bindings[i].name_length = read_u32_le(record + 4);
            }
        }
        if (layout.pool_offset != 0)
        {
            data.string_pool.assign(reinterpret_cast<const char*>(base + layout.pool_offset), pool_bytes);
        }

        const Result<void> validated = validate_model_data(data, limits);
        if (!validated)
        {
            return validated.error();
        }
        return data;
    }

    Result<CanonicalBlock> build_model_block(const ModelData& data, const ModelPayloadLimits& limits)
    {
        const Result<void> validated = validate_model_data(data, limits);
        if (!validated)
        {
            return validated.error();
        }

        const std::uint64_t node_count = data.nodes.size();
        const std::uint64_t binding_count = data.material_bindings.size();
        const std::uint64_t pool_bytes = data.string_pool.size();
        const ModelLayout layout = compute_cpu_layout(node_count, binding_count, pool_bytes);
        if (layout.total_bytes > limits.max_total_bytes
            || layout.total_bytes > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()))
        {
            set_error_text("Model 规范块构建：块字节数超过配额或 32 位上限");
            return AssetError::OutOfBudget;
        }

        Result<CanonicalBlock> allocated = allocate_canonical_block(static_cast<std::size_t>(layout.total_bytes));
        if (!allocated)
        {
            set_error_text("Model 规范块构建：对齐存储分配失败");
            return allocated.error();
        }
        const CanonicalBlock block = allocated.value();
        std::byte* const base = const_cast<std::byte*>(static_cast<const std::byte*>(block.data));
        std::memset(base, 0, block.size);

        const ModelCpuHeader header{ kModelCpuMagic, kModelCpuVersion,
            static_cast<std::uint32_t>(node_count), static_cast<std::uint32_t>(binding_count),
            static_cast<std::uint32_t>(pool_bytes),
            static_cast<std::uint32_t>(layout.nodes_offset), static_cast<std::uint32_t>(layout.bindings_offset),
            static_cast<std::uint32_t>(layout.pool_offset), static_cast<std::uint32_t>(layout.total_bytes),
            { 0u, 0u, 0u } };
        std::construct_at(reinterpret_cast<ModelCpuHeader*>(base), header);

        if (layout.nodes_offset != 0)
        {
            ModelNode* const objects = reinterpret_cast<ModelNode*>(base + layout.nodes_offset);
            for (std::size_t i = 0; i < data.nodes.size(); ++i)
            {
                std::construct_at(objects + i, data.nodes[i]);
            }
        }
        if (layout.bindings_offset != 0)
        {
            ModelMaterialBinding* const objects = reinterpret_cast<ModelMaterialBinding*>(base + layout.bindings_offset);
            for (std::size_t i = 0; i < data.material_bindings.size(); ++i)
            {
                std::construct_at(objects + i, data.material_bindings[i]);
            }
        }
        if (layout.pool_offset != 0)
        {
            char* const characters = reinterpret_cast<char*>(base + layout.pool_offset);
            for (std::size_t i = 0; i < data.string_pool.size(); ++i)
            {
                std::construct_at(characters + i, data.string_pool[i]);
            }
        }
        return block;
    }

    Result<ModelData> unpack_model_block(const void* data, std::size_t size)
    {
        if (data == nullptr || size < sizeof(ModelCpuHeader))
        {
            set_error_text("Model 规范块解包：块为空或小于私有头");
            return AssetError::InvalidData;
        }
        if ((reinterpret_cast<std::uintptr_t>(data) % alignof(ModelCpuHeader)) != 0)
        {
            set_error_text("Model 规范块解包：块起址未按 4 字节对齐");
            return AssetError::InvalidData;
        }
        const ModelCpuHeader* const header = reinterpret_cast<const ModelCpuHeader*>(data);
        if (header->magic != kModelCpuMagic || header->version != kModelCpuVersion
            || header->reserved[0] != 0u || header->reserved[1] != 0u || header->reserved[2] != 0u)
        {
            set_error_text("Model 规范块解包：私有头魔数、版本或保留字段非法");
            return AssetError::InvalidData;
        }
        if (static_cast<std::uint64_t>(header->total_bytes) != static_cast<std::uint64_t>(size))
        {
            set_error_text("Model 规范块解包：total_bytes 与块字节数不一致");
            return AssetError::InvalidData;
        }

        const std::uint64_t node_count = header->node_count;
        const std::uint64_t binding_count = header->binding_count;
        const std::uint64_t pool_bytes = header->pool_bytes;
        const ModelLayout layout = compute_cpu_layout(node_count, binding_count, pool_bytes);
        if (layout.nodes_offset != header->nodes_offset || layout.bindings_offset != header->bindings_offset
            || layout.pool_offset != header->pool_offset || layout.total_bytes != header->total_bytes)
        {
            set_error_text("Model 规范块解包：节偏移或总长不符合 CPU 布局");
            return AssetError::InvalidData;
        }

        const std::byte* const base = static_cast<const std::byte*>(data);
        ModelData out{};
        if (pool_bytes > 0)
        {
            out.string_pool.assign(reinterpret_cast<const char*>(base + layout.pool_offset),
                                   static_cast<std::size_t>(pool_bytes));
        }
        if (node_count > 0)
        {
            if ((layout.nodes_offset % alignof(ModelNode)) != 0)
            {
                set_error_text("Model 规范块解包：节点节未按对象自然对齐");
                return AssetError::InvalidData;
            }
            const ModelNode* const objects = reinterpret_cast<const ModelNode*>(base + layout.nodes_offset);
            out.nodes.resize(static_cast<std::size_t>(node_count));
            for (std::size_t i = 0; i < node_count; ++i)
            {
                out.nodes[i] = objects[i];
            }
        }
        if (binding_count > 0)
        {
            if ((layout.bindings_offset % alignof(ModelMaterialBinding)) != 0)
            {
                set_error_text("Model 规范块解包：绑定节未按对象自然对齐");
                return AssetError::InvalidData;
            }
            const ModelMaterialBinding* const objects = reinterpret_cast<const ModelMaterialBinding*>(
                base + layout.bindings_offset);
            out.material_bindings.resize(static_cast<std::size_t>(binding_count));
            for (std::size_t i = 0; i < binding_count; ++i)
            {
                out.material_bindings[i] = objects[i];
            }
        }

        const Result<void> validated = validate_model_data(out, {});
        if (!validated)
        {
            return validated.error();
        }
        return out;
    }

    ModelView build_model_view(const void* data, std::size_t size) noexcept
    {
        ModelView view{};
        if (data == nullptr || size < sizeof(ModelCpuHeader))
        {
            return view;
        }
        if ((reinterpret_cast<std::uintptr_t>(data) % alignof(ModelCpuHeader)) != 0)
        {
            return view;
        }
        const ModelCpuHeader* const header = reinterpret_cast<const ModelCpuHeader*>(data);
        if (header->magic != kModelCpuMagic || header->version != kModelCpuVersion)
        {
            return view;
        }
        if (header->reserved[0] != 0u || header->reserved[1] != 0u || header->reserved[2] != 0u)
        {
            return view;
        }
        if (static_cast<std::uint64_t>(header->total_bytes) != static_cast<std::uint64_t>(size))
        {
            return view;
        }

        const std::uint64_t node_count = header->node_count;
        const std::uint64_t binding_count = header->binding_count;
        const std::uint64_t pool_bytes = header->pool_bytes;
        const ModelLayout layout = compute_cpu_layout(node_count, binding_count, pool_bytes);
        if (layout.nodes_offset != header->nodes_offset || layout.bindings_offset != header->bindings_offset
            || layout.pool_offset != header->pool_offset || layout.total_bytes != header->total_bytes)
        {
            return view;
        }

        const std::byte* const base = static_cast<const std::byte*>(data);
        if (header->node_count > 0
            && ((layout.nodes_offset % alignof(ModelNode)) != 0
                || reinterpret_cast<std::uintptr_t>(base + layout.nodes_offset) % alignof(ModelNode) != 0))
        {
            return view;
        }
        if (header->binding_count > 0
            && ((layout.bindings_offset % alignof(ModelMaterialBinding)) != 0
                || reinterpret_cast<std::uintptr_t>(base + layout.bindings_offset) % alignof(ModelMaterialBinding) != 0))
        {
            return view;
        }

        if (pool_bytes > 0)
        {
            view.string_pool = std::string_view(reinterpret_cast<const char*>(base + layout.pool_offset),
                                                static_cast<std::size_t>(pool_bytes));
        }
        if (node_count > 0)
        {
            view.nodes = std::span<const ModelNode>(reinterpret_cast<const ModelNode*>(base + layout.nodes_offset),
                                                    static_cast<std::size_t>(node_count));
        }
        if (binding_count > 0)
        {
            view.material_bindings = std::span<const ModelMaterialBinding>(
                reinterpret_cast<const ModelMaterialBinding*>(base + layout.bindings_offset),
                static_cast<std::size_t>(binding_count));
        }
        return view;
    }
} // namespace ID::Asset::Detail

namespace ID::Asset
{
    ModelView make_model_view(const void* data, std::size_t size) noexcept
    {
        return Detail::build_model_view(data, size);
    }
} // namespace ID::Asset
