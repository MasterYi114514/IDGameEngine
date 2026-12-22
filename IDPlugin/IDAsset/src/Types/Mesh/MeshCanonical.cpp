#include "Types/Mesh/MeshCanonical.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

#include "IDAsset/Types/Mesh.hpp"
#include "IDAssetLifeCycle.hpp"
#include "Types/Mesh/MeshValidate.hpp"

/**
 *  IDAsset 内部：Mesh canonical 数据块（Schema v1）编码与解码实现。
 *
 *  - 编码先校验中间数据，再按固定节顺序与小端逐字段写出；输出对相同输入逐字节确定；
 *  - 解码检查头、保留位、未知标志、总长、计数配额与规范节偏移，全部通过后再交给
 *    `validate_mesh_data` 做内容校验；任何失败都不返回半成品。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        constexpr std::size_t kHeaderOffsetMagic           = 0;
        constexpr std::size_t kHeaderOffsetVersion         = 4;
        constexpr std::size_t kHeaderOffsetHeaderBytes     = 6;
        constexpr std::size_t kHeaderOffsetFlags           = 8;
        constexpr std::size_t kHeaderOffsetVertexCount     = 12;
        constexpr std::size_t kHeaderOffsetIndexCount      = 16;
        constexpr std::size_t kHeaderOffsetSubmeshCount    = 20;
        constexpr std::size_t kHeaderOffsetSlotCount       = 24;
        constexpr std::size_t kHeaderOffsetNamePoolBytes   = 28;
        constexpr std::size_t kHeaderOffsetPositions       = 32;
        constexpr std::size_t kHeaderOffsetNormals         = 36;
        constexpr std::size_t kHeaderOffsetTangents        = 40;
        constexpr std::size_t kHeaderOffsetTexcoords       = 44;
        constexpr std::size_t kHeaderOffsetColors          = 48;
        constexpr std::size_t kHeaderOffsetIndices         = 52;
        constexpr std::size_t kHeaderOffsetSubmeshes       = 56;
        constexpr std::size_t kHeaderOffsetMaterialSlots   = 60;
        constexpr std::size_t kHeaderOffsetNamePool        = 64;
        constexpr std::size_t kHeaderOffsetTotalBytes      = 68;
        constexpr std::size_t kHeaderOffsetBoundsMin       = 72;
        constexpr std::size_t kHeaderOffsetBoundsMax       = 84;
        constexpr std::size_t kHeaderOffsetReserved        = 96;

        constexpr std::size_t kSubmeshRecordBytes          = 16;
        constexpr std::size_t kMaterialSlotRecordBytes     = 8;

        struct PayloadLayout
        {
            std::uint64_t   total_bytes             = kMeshPayloadHeaderBytes;
            std::uint64_t   positions_offset        = 0;
            std::uint64_t   normals_offset          = 0;
            std::uint64_t   tangents_offset         = 0;
            std::uint64_t   texcoords_offset        = 0;
            std::uint64_t   colors_offset           = 0;
            std::uint64_t   indices_offset          = 0;
            std::uint64_t   submeshes_offset        = 0;
            std::uint64_t   material_slots_offset   = 0;
            std::uint64_t   name_pool_offset        = 0;
        };

        ID_FORCEINLINE std::uint64_t align16(std::uint64_t value) noexcept
        {
            return (value + 15u) & ~std::uint64_t{ 15 };
        }

        void place_section(std::uint64_t& cursor, std::uint64_t size, std::uint64_t& offset) noexcept
        {
            if (size == 0)
            {
                offset = 0;
                return;
            }
            offset = align16(cursor);
            cursor = offset + size;
        }

        PayloadLayout compute_layout(std::uint64_t vertex_count, std::uint64_t index_count, std::uint64_t submesh_count,
                                     std::uint64_t material_slot_count, std::uint64_t name_pool_bytes,
                                     std::uint32_t flags) noexcept
        {
            PayloadLayout layout{};
            std::uint64_t cursor = kMeshPayloadHeaderBytes;

            const bool has_normals = (flags & kMeshPayloadFlagHasNormals) != 0;
            const bool has_tangents = (flags & kMeshPayloadFlagHasTangents) != 0;
            const bool has_texcoords = (flags & kMeshPayloadFlagHasTexcoords) != 0;
            const bool has_colors = (flags & kMeshPayloadFlagHasColors) != 0;
            const bool index_is_u32 = (flags & kMeshPayloadFlagIndexIsU32) != 0;

            place_section(cursor, vertex_count * 3u * sizeof(float), layout.positions_offset);
            place_section(cursor, has_normals ? vertex_count * 3u * sizeof(float) : 0, layout.normals_offset);
            place_section(cursor, has_tangents ? vertex_count * 4u * sizeof(float) : 0, layout.tangents_offset);
            place_section(cursor, has_texcoords ? vertex_count * 2u * sizeof(float) : 0, layout.texcoords_offset);
            place_section(cursor, has_colors ? vertex_count * 4u * sizeof(float) : 0, layout.colors_offset);
            place_section(cursor, index_count * (index_is_u32 ? 4u : 2u), layout.indices_offset);
            place_section(cursor, submesh_count * kSubmeshRecordBytes, layout.submeshes_offset);
            place_section(cursor, material_slot_count * kMaterialSlotRecordBytes, layout.material_slots_offset);
            place_section(cursor, name_pool_bytes, layout.name_pool_offset);

            layout.total_bytes = cursor;
            return layout;
        }

        void write_u16(std::byte* destination, std::uint16_t value) noexcept
        {
            destination[0] = static_cast<std::byte>(value & 0xFFu);
            destination[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
        }

        void write_u32(std::byte* destination, std::uint32_t value) noexcept
        {
            destination[0] = static_cast<std::byte>(value & 0xFFu);
            destination[1] = static_cast<std::byte>((value >> 8) & 0xFFu);
            destination[2] = static_cast<std::byte>((value >> 16) & 0xFFu);
            destination[3] = static_cast<std::byte>((value >> 24) & 0xFFu);
        }

        void write_float(std::byte* destination, float value) noexcept
        {
            write_u32(destination, std::bit_cast<std::uint32_t>(value));
        }

        std::uint16_t read_u16(const std::byte* source) noexcept
        {
            return static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(source[0]))
                 | static_cast<std::uint16_t>(static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(source[1])) << 8);
        }

        std::uint32_t read_u32(const std::byte* source) noexcept
        {
            const std::uint32_t b0 = std::to_integer<std::uint8_t>(source[0]);
            const std::uint32_t b1 = std::to_integer<std::uint8_t>(source[1]);
            const std::uint32_t b2 = std::to_integer<std::uint8_t>(source[2]);
            const std::uint32_t b3 = std::to_integer<std::uint8_t>(source[3]);
            return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
        }

        float read_float(const std::byte* source) noexcept
        {
            return std::bit_cast<float>(read_u32(source));
        }

        void write_float_array(std::byte* destination, const std::vector<float>& values) noexcept
        {
            for (std::size_t i = 0; i < values.size(); ++i)
            {
                write_float(destination + i * sizeof(float), values[i]);
            }
        }

        void read_float_array(const std::byte* source, std::size_t count, std::vector<float>& destination)
        {
            destination.resize(count);
            for (std::size_t i = 0; i < count; ++i)
            {
                destination[i] = read_float(source + i * sizeof(float));
            }
        }

        // 在已按自然对齐的原始存储上逐个构造真实对象（不是把字节强转成对象）；目标存储由对齐块保证
        template <typename T>
        void construct_array(std::byte* destination, const std::vector<T>& values) noexcept
        {
            T* const objects = reinterpret_cast<T*>(destination);
            for (std::size_t i = 0; i < values.size(); ++i)
            {
                std::construct_at(objects + i, values[i]);
            }
        }

        // 校验中间数据、应用配额并计算规范布局；编码与 CPU 块构建共用同一份上限与布局
        AssetError prepare_mesh_block(const MeshData& data, const MeshPayloadLimits& limits,
                                      std::uint32_t& out_flags, PayloadLayout& out_layout) noexcept
        {
            const Result<void> validated = validate_mesh_data(data);
            if (!validated)
            {
                return validated.error();
            }

            constexpr std::uint64_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();
            const std::uint64_t vertex_count = data.positions.size() / 3;
            const std::uint64_t index_count = data.index_count();
            if (vertex_count > limits.max_vertices)
            {
                set_error_text("Mesh 载荷编码：顶点数超过配额");
                return AssetError::OutOfBudget;
            }
            if (index_count > limits.max_indices)
            {
                set_error_text("Mesh 载荷编码：索引数超过配额");
                return AssetError::OutOfBudget;
            }
            if (data.submeshes.size() > limits.max_submeshes || data.submeshes.size() > kMaxU32)
            {
                set_error_text("Mesh 载荷编码：子网格数超过配额");
                return AssetError::OutOfBudget;
            }
            if (data.material_slots.size() > limits.max_material_slots || data.material_slots.size() > kMaxU32)
            {
                set_error_text("Mesh 载荷编码：材质槽数超过配额");
                return AssetError::OutOfBudget;
            }
            if (data.material_name_pool.size() > limits.max_name_pool_bytes
                || data.material_name_pool.size() > kMaxU32)
            {
                set_error_text("Mesh 载荷编码：名称池字节数超过配额");
                return AssetError::OutOfBudget;
            }

            std::uint32_t flags = 0;
            if (!data.normals.empty())
            {
                flags |= kMeshPayloadFlagHasNormals;
            }
            if (!data.tangents.empty())
            {
                flags |= kMeshPayloadFlagHasTangents;
            }
            if (!data.texcoords.empty())
            {
                flags |= kMeshPayloadFlagHasTexcoords;
            }
            if (!data.colors.empty())
            {
                flags |= kMeshPayloadFlagHasColors;
            }
            if (data.uses_u32_indices())
            {
                flags |= kMeshPayloadFlagIndexIsU32;
            }

            const PayloadLayout layout = compute_layout(vertex_count, index_count, data.submeshes.size(),
                data.material_slots.size(), data.material_name_pool.size(), flags);
            if (layout.total_bytes > limits.max_total_bytes || layout.total_bytes > kMaxU32
                || layout.positions_offset > kMaxU32 || layout.normals_offset > kMaxU32
                || layout.tangents_offset > kMaxU32 || layout.texcoords_offset > kMaxU32
                || layout.colors_offset > kMaxU32 || layout.indices_offset > kMaxU32
                || layout.submeshes_offset > kMaxU32 || layout.material_slots_offset > kMaxU32
                || layout.name_pool_offset > kMaxU32)
            {
                set_error_text("Mesh 载荷编码：块字节数或节偏移超出配额/32 位上限");
                return AssetError::OutOfBudget;
            }

            out_flags = flags;
            out_layout = layout;
            return AssetError::None;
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

        // 规范布局的节间与节后填充必须全 0；解码先拒绝非零填充，保证同一 Mesh 只有唯一字节编码
        bool has_zero_padding(const std::byte* base, const std::uint64_t offsets[9], const std::uint64_t sizes[9],
                              std::uint64_t total_bytes) noexcept
        {
            std::uint64_t cursor = kMeshPayloadHeaderBytes;
            for (std::size_t section = 0; section < 9; ++section)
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
            if (cursor > total_bytes)
            {
                return false;
            }
            return is_zero_range(base, cursor, total_bytes);
        }
    } // namespace

    Result<std::vector<std::byte>> encode_mesh_payload(const MeshData& data, const MeshPayloadLimits& limits)
    {
        std::uint32_t flags = 0;
        PayloadLayout layout{};
        const AssetError prepared = prepare_mesh_block(data, limits, flags, layout);
        if (prepared != AssetError::None)
        {
            return prepared;
        }

        const std::uint64_t vertex_count = data.positions.size() / 3;
        const std::uint64_t index_count = data.index_count();

        std::vector<std::byte> block(static_cast<std::size_t>(layout.total_bytes), std::byte{ 0 });
        std::byte* const base = block.data();

        base[kHeaderOffsetMagic + 0] = std::byte{ 'M' };
        base[kHeaderOffsetMagic + 1] = std::byte{ 'E' };
        base[kHeaderOffsetMagic + 2] = std::byte{ 'S' };
        base[kHeaderOffsetMagic + 3] = std::byte{ 'H' };
        write_u16(base + kHeaderOffsetVersion, static_cast<std::uint16_t>(kMeshPayloadSchemaVersion));
        write_u16(base + kHeaderOffsetHeaderBytes, static_cast<std::uint16_t>(kMeshPayloadHeaderBytes));
        write_u32(base + kHeaderOffsetFlags, flags);
        write_u32(base + kHeaderOffsetVertexCount, static_cast<std::uint32_t>(vertex_count));
        write_u32(base + kHeaderOffsetIndexCount, static_cast<std::uint32_t>(index_count));
        write_u32(base + kHeaderOffsetSubmeshCount, static_cast<std::uint32_t>(data.submeshes.size()));
        write_u32(base + kHeaderOffsetSlotCount, static_cast<std::uint32_t>(data.material_slots.size()));
        write_u32(base + kHeaderOffsetNamePoolBytes, static_cast<std::uint32_t>(data.material_name_pool.size()));
        write_u32(base + kHeaderOffsetPositions, static_cast<std::uint32_t>(layout.positions_offset));
        write_u32(base + kHeaderOffsetNormals, static_cast<std::uint32_t>(layout.normals_offset));
        write_u32(base + kHeaderOffsetTangents, static_cast<std::uint32_t>(layout.tangents_offset));
        write_u32(base + kHeaderOffsetTexcoords, static_cast<std::uint32_t>(layout.texcoords_offset));
        write_u32(base + kHeaderOffsetColors, static_cast<std::uint32_t>(layout.colors_offset));
        write_u32(base + kHeaderOffsetIndices, static_cast<std::uint32_t>(layout.indices_offset));
        write_u32(base + kHeaderOffsetSubmeshes, static_cast<std::uint32_t>(layout.submeshes_offset));
        write_u32(base + kHeaderOffsetMaterialSlots, static_cast<std::uint32_t>(layout.material_slots_offset));
        write_u32(base + kHeaderOffsetNamePool, static_cast<std::uint32_t>(layout.name_pool_offset));
        write_u32(base + kHeaderOffsetTotalBytes, static_cast<std::uint32_t>(layout.total_bytes));
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            write_float(base + kHeaderOffsetBoundsMin + axis * sizeof(float), data.bounds.min[axis]);
            write_float(base + kHeaderOffsetBoundsMax + axis * sizeof(float), data.bounds.max[axis]);
        }

        if (layout.positions_offset != 0)
        {
            write_float_array(base + layout.positions_offset, data.positions);
        }
        if (layout.normals_offset != 0)
        {
            write_float_array(base + layout.normals_offset, data.normals);
        }
        if (layout.tangents_offset != 0)
        {
            write_float_array(base + layout.tangents_offset, data.tangents);
        }
        if (layout.texcoords_offset != 0)
        {
            write_float_array(base + layout.texcoords_offset, data.texcoords);
        }
        if (layout.colors_offset != 0)
        {
            write_float_array(base + layout.colors_offset, data.colors);
        }
        if (layout.indices_offset != 0)
        {
            std::byte* const destination = base + layout.indices_offset;
            if (data.uses_u32_indices())
            {
                for (std::size_t i = 0; i < data.indices32.size(); ++i)
                {
                    write_u32(destination + i * sizeof(std::uint32_t), data.indices32[i]);
                }
            }
            else
            {
                for (std::size_t i = 0; i < data.indices16.size(); ++i)
                {
                    write_u16(destination + i * sizeof(std::uint16_t), data.indices16[i]);
                }
            }
        }
        if (layout.submeshes_offset != 0)
        {
            std::byte* const destination = base + layout.submeshes_offset;
            for (std::size_t i = 0; i < data.submeshes.size(); ++i)
            {
                std::byte* const record = destination + i * kSubmeshRecordBytes;
                write_u32(record + 0, data.submeshes[i].first_index);
                write_u32(record + 4, data.submeshes[i].index_count);
                write_u32(record + 8, data.submeshes[i].material_slot);
                write_u32(record + 12, to_mesh_topology_uint(data.submeshes[i].topology));
            }
        }
        if (layout.material_slots_offset != 0)
        {
            std::byte* const destination = base + layout.material_slots_offset;
            for (std::size_t i = 0; i < data.material_slots.size(); ++i)
            {
                std::byte* const record = destination + i * kMaterialSlotRecordBytes;
                write_u32(record + 0, data.material_slots[i].name_offset);
                write_u32(record + 4, data.material_slots[i].name_length);
            }
        }
        if (layout.name_pool_offset != 0)
        {
            std::memcpy(base + layout.name_pool_offset, data.material_name_pool.data(),
                        data.material_name_pool.size());
        }

        return block;
    }

    Result<MeshData> decode_mesh_payload(std::span<const std::byte> bytes, const MeshPayloadLimits& limits)
    {
        if (bytes.size() < kMeshPayloadHeaderBytes)
        {
            set_error_text("Mesh 载荷解码：字节数小于 128 字节头");
            return AssetError::InvalidData;
        }
        const std::byte* const base = bytes.data();

        if (std::to_integer<std::uint8_t>(base[0]) != 'M' || std::to_integer<std::uint8_t>(base[1]) != 'E'
            || std::to_integer<std::uint8_t>(base[2]) != 'S' || std::to_integer<std::uint8_t>(base[3]) != 'H')
        {
            set_error_text("Mesh 载荷解码：magic 不是 MESH");
            return AssetError::InvalidData;
        }
        const std::uint16_t version = read_u16(base + kHeaderOffsetVersion);
        if (version != kMeshPayloadSchemaVersion)
        {
            set_error_text("Mesh 载荷解码：schema_version 不受支持");
            return AssetError::UnsupportedVersion;
        }
        if (read_u16(base + kHeaderOffsetHeaderBytes) != kMeshPayloadHeaderBytes)
        {
            set_error_text("Mesh 载荷解码：header_bytes 必须为 128");
            return AssetError::InvalidData;
        }

        const std::uint32_t flags = read_u32(base + kHeaderOffsetFlags);
        if ((flags & ~kMeshPayloadKnownFlagsMask) != 0)
        {
            set_error_text("Mesh 载荷解码：flags 含未知特性位");
            return AssetError::InvalidData;
        }
        for (std::size_t i = kHeaderOffsetReserved; i < kMeshPayloadHeaderBytes; ++i)
        {
            if (std::to_integer<std::uint8_t>(base[i]) != 0)
            {
                set_error_text("Mesh 载荷解码：reserved 区域必须为 0");
                return AssetError::InvalidData;
            }
        }

        const std::uint32_t vertex_count = read_u32(base + kHeaderOffsetVertexCount);
        const std::uint32_t index_count = read_u32(base + kHeaderOffsetIndexCount);
        const std::uint32_t submesh_count = read_u32(base + kHeaderOffsetSubmeshCount);
        const std::uint32_t material_slot_count = read_u32(base + kHeaderOffsetSlotCount);
        const std::uint32_t name_pool_bytes = read_u32(base + kHeaderOffsetNamePoolBytes);
        const std::uint32_t total_bytes = read_u32(base + kHeaderOffsetTotalBytes);

        if (vertex_count > limits.max_vertices || index_count > limits.max_indices)
        {
            set_error_text("Mesh 载荷解码：顶点数或索引数超过配额");
            return AssetError::OutOfBudget;
        }
        if (submesh_count > limits.max_submeshes || material_slot_count > limits.max_material_slots)
        {
            set_error_text("Mesh 载荷解码：子网格数或材质槽数超过配额");
            return AssetError::OutOfBudget;
        }
        if (name_pool_bytes > limits.max_name_pool_bytes)
        {
            set_error_text("Mesh 载荷解码：名称池字节数超过配额");
            return AssetError::OutOfBudget;
        }
        if (total_bytes != bytes.size())
        {
            set_error_text("Mesh 载荷解码：total_bytes 与输入字节数不一致");
            return AssetError::InvalidData;
        }
        if (total_bytes > limits.max_total_bytes)
        {
            set_error_text("Mesh 载荷解码：块字节数超过配额");
            return AssetError::OutOfBudget;
        }

        const bool has_normals = (flags & kMeshPayloadFlagHasNormals) != 0;
        const bool has_tangents = (flags & kMeshPayloadFlagHasTangents) != 0;
        const bool has_texcoords = (flags & kMeshPayloadFlagHasTexcoords) != 0;
        const bool has_colors = (flags & kMeshPayloadFlagHasColors) != 0;
        const bool index_is_u32 = (flags & kMeshPayloadFlagIndexIsU32) != 0;

        const std::uint32_t positions_offset = read_u32(base + kHeaderOffsetPositions);
        const std::uint32_t normals_offset = read_u32(base + kHeaderOffsetNormals);
        const std::uint32_t tangents_offset = read_u32(base + kHeaderOffsetTangents);
        const std::uint32_t texcoords_offset = read_u32(base + kHeaderOffsetTexcoords);
        const std::uint32_t colors_offset = read_u32(base + kHeaderOffsetColors);
        const std::uint32_t indices_offset = read_u32(base + kHeaderOffsetIndices);
        const std::uint32_t submeshes_offset = read_u32(base + kHeaderOffsetSubmeshes);
        const std::uint32_t material_slots_offset = read_u32(base + kHeaderOffsetMaterialSlots);
        const std::uint32_t name_pool_offset = read_u32(base + kHeaderOffsetNamePool);

        if (has_normals != (normals_offset != 0) || has_tangents != (tangents_offset != 0)
            || has_texcoords != (texcoords_offset != 0) || has_colors != (colors_offset != 0))
        {
            set_error_text("Mesh 载荷解码：属性标志与节偏移不一致");
            return AssetError::InvalidData;
        }
        if (vertex_count == 0)
        {
            if (index_count != 0 || submesh_count != 0 || material_slot_count != 0 || name_pool_bytes != 0
                || (flags & 0x1Fu) != 0)
            {
                set_error_text("Mesh 载荷解码：空网格头字段不自洽");
                return AssetError::InvalidData;
            }
        }
        else
        {
            if ((index_count == 0) != (indices_offset == 0) || (index_is_u32 && index_count == 0))
            {
                set_error_text("Mesh 载荷解码：索引计数、宽度与偏移不一致");
                return AssetError::InvalidData;
            }
        }

        const PayloadLayout layout = compute_layout(vertex_count, index_count, submesh_count, material_slot_count,
            name_pool_bytes, flags);
        if (layout.positions_offset != positions_offset || layout.normals_offset != normals_offset
            || layout.tangents_offset != tangents_offset || layout.texcoords_offset != texcoords_offset
            || layout.colors_offset != colors_offset || layout.indices_offset != indices_offset
            || layout.submeshes_offset != submeshes_offset || layout.material_slots_offset != material_slots_offset
            || layout.name_pool_offset != name_pool_offset || layout.total_bytes != total_bytes)
        {
            set_error_text("Mesh 载荷解码：节偏移或总长不符合规范布局");
            return AssetError::InvalidData;
        }

        const std::uint64_t section_offsets[9] = {
            layout.positions_offset, layout.normals_offset, layout.tangents_offset, layout.texcoords_offset,
            layout.colors_offset, layout.indices_offset, layout.submeshes_offset, layout.material_slots_offset,
            layout.name_pool_offset,
        };
        const std::uint64_t vertex_u64 = static_cast<std::uint64_t>(vertex_count);
        const std::uint64_t index_u64 = static_cast<std::uint64_t>(index_count);
        const std::uint64_t section_sizes[9] = {
            vertex_u64 * 3u * sizeof(float),
            has_normals ? vertex_u64 * 3u * sizeof(float) : 0,
            has_tangents ? vertex_u64 * 4u * sizeof(float) : 0,
            has_texcoords ? vertex_u64 * 2u * sizeof(float) : 0,
            has_colors ? vertex_u64 * 4u * sizeof(float) : 0,
            index_u64 * (index_is_u32 ? sizeof(std::uint32_t) : sizeof(std::uint16_t)),
            static_cast<std::uint64_t>(submesh_count) * kSubmeshRecordBytes,
            static_cast<std::uint64_t>(material_slot_count) * kMaterialSlotRecordBytes,
            static_cast<std::uint64_t>(name_pool_bytes),
        };
        if (!has_zero_padding(base, section_offsets, section_sizes, layout.total_bytes))
        {
            set_error_text("Mesh 载荷解码：节间或节后填充字节必须为 0");
            return AssetError::InvalidData;
        }

        MeshData data{};
        read_float_array(base + layout.positions_offset, static_cast<std::size_t>(vertex_count) * 3u, data.positions);
        if (has_normals)
        {
            read_float_array(base + layout.normals_offset, static_cast<std::size_t>(vertex_count) * 3u, data.normals);
        }
        if (has_tangents)
        {
            read_float_array(base + layout.tangents_offset, static_cast<std::size_t>(vertex_count) * 4u, data.tangents);
        }
        if (has_texcoords)
        {
            read_float_array(base + layout.texcoords_offset, static_cast<std::size_t>(vertex_count) * 2u, data.texcoords);
        }
        if (has_colors)
        {
            read_float_array(base + layout.colors_offset, static_cast<std::size_t>(vertex_count) * 4u, data.colors);
        }
        if (layout.indices_offset != 0)
        {
            const std::byte* const source = base + layout.indices_offset;
            if (index_is_u32)
            {
                data.indices32.resize(index_count);
                for (std::size_t i = 0; i < index_count; ++i)
                {
                    data.indices32[i] = read_u32(source + i * sizeof(std::uint32_t));
                }
            }
            else
            {
                data.indices16.resize(index_count);
                for (std::size_t i = 0; i < index_count; ++i)
                {
                    data.indices16[i] = read_u16(source + i * sizeof(std::uint16_t));
                }
            }
        }
        if (layout.submeshes_offset != 0)
        {
            const std::byte* const source = base + layout.submeshes_offset;
            data.submeshes.resize(submesh_count);
            for (std::size_t i = 0; i < submesh_count; ++i)
            {
                const std::byte* const record = source + i * kSubmeshRecordBytes;
                data.submeshes[i].first_index = read_u32(record + 0);
                data.submeshes[i].index_count = read_u32(record + 4);
                data.submeshes[i].material_slot = read_u32(record + 8);
                data.submeshes[i].topology = to_mesh_topology(read_u32(record + 12));
            }
        }
        if (layout.material_slots_offset != 0)
        {
            const std::byte* const source = base + layout.material_slots_offset;
            data.material_slots.resize(material_slot_count);
            for (std::size_t i = 0; i < material_slot_count; ++i)
            {
                const std::byte* const record = source + i * kMaterialSlotRecordBytes;
                data.material_slots[i].name_offset = read_u32(record + 0);
                data.material_slots[i].name_length = read_u32(record + 4);
            }
        }
        if (layout.name_pool_offset != 0)
        {
            data.material_name_pool.assign(reinterpret_cast<const char*>(base + layout.name_pool_offset),
                                           name_pool_bytes);
        }
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            data.bounds.min[axis] = read_float(base + kHeaderOffsetBoundsMin + axis * sizeof(float));
            data.bounds.max[axis] = read_float(base + kHeaderOffsetBoundsMax + axis * sizeof(float));
        }

        const Result<void> validated = validate_mesh_data(data);
        if (!validated)
        {
            return validated.error();
        }
        return data;
    }

    Result<CanonicalBlock> build_mesh_block(const MeshData& data, const MeshPayloadLimits& limits) noexcept
    {
        static_assert(std::endian::native == std::endian::little,
                      "Mesh 规范块按小端 Schema v1 布局解释，当前实现要求小端目标");

        std::uint32_t flags = 0;
        PayloadLayout layout{};
        const AssetError prepared = prepare_mesh_block(data, limits, flags, layout);
        if (prepared != AssetError::None)
        {
            return prepared;
        }

        Result<CanonicalBlock> allocated = allocate_canonical_block(static_cast<std::size_t>(layout.total_bytes));
        if (!allocated)
        {
            set_error_text("Mesh 规范块构建：对齐存储分配失败或超出配额");
            return allocated.error();
        }
        const CanonicalBlock block = allocated.value();
        std::byte* const base = const_cast<std::byte*>(static_cast<const std::byte*>(block.data));
        std::memset(base, 0, block.size);

        const std::uint64_t vertex_count = data.positions.size() / 3;
        const std::uint64_t index_count = data.index_count();

        base[kHeaderOffsetMagic + 0] = std::byte{ 'M' };
        base[kHeaderOffsetMagic + 1] = std::byte{ 'E' };
        base[kHeaderOffsetMagic + 2] = std::byte{ 'S' };
        base[kHeaderOffsetMagic + 3] = std::byte{ 'H' };
        write_u16(base + kHeaderOffsetVersion, static_cast<std::uint16_t>(kMeshPayloadSchemaVersion));
        write_u16(base + kHeaderOffsetHeaderBytes, static_cast<std::uint16_t>(kMeshPayloadHeaderBytes));
        write_u32(base + kHeaderOffsetFlags, flags);
        write_u32(base + kHeaderOffsetVertexCount, static_cast<std::uint32_t>(vertex_count));
        write_u32(base + kHeaderOffsetIndexCount, static_cast<std::uint32_t>(index_count));
        write_u32(base + kHeaderOffsetSubmeshCount, static_cast<std::uint32_t>(data.submeshes.size()));
        write_u32(base + kHeaderOffsetSlotCount, static_cast<std::uint32_t>(data.material_slots.size()));
        write_u32(base + kHeaderOffsetNamePoolBytes, static_cast<std::uint32_t>(data.material_name_pool.size()));
        write_u32(base + kHeaderOffsetPositions, static_cast<std::uint32_t>(layout.positions_offset));
        write_u32(base + kHeaderOffsetNormals, static_cast<std::uint32_t>(layout.normals_offset));
        write_u32(base + kHeaderOffsetTangents, static_cast<std::uint32_t>(layout.tangents_offset));
        write_u32(base + kHeaderOffsetTexcoords, static_cast<std::uint32_t>(layout.texcoords_offset));
        write_u32(base + kHeaderOffsetColors, static_cast<std::uint32_t>(layout.colors_offset));
        write_u32(base + kHeaderOffsetIndices, static_cast<std::uint32_t>(layout.indices_offset));
        write_u32(base + kHeaderOffsetSubmeshes, static_cast<std::uint32_t>(layout.submeshes_offset));
        write_u32(base + kHeaderOffsetMaterialSlots, static_cast<std::uint32_t>(layout.material_slots_offset));
        write_u32(base + kHeaderOffsetNamePool, static_cast<std::uint32_t>(layout.name_pool_offset));
        write_u32(base + kHeaderOffsetTotalBytes, static_cast<std::uint32_t>(layout.total_bytes));
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            write_float(base + kHeaderOffsetBoundsMin + axis * sizeof(float), data.bounds.min[axis]);
            write_float(base + kHeaderOffsetBoundsMax + axis * sizeof(float), data.bounds.max[axis]);
        }

        // 在块内按真实对象寿命构造各节：浮点流、索引流与描述符数组用 construct_at 逐个建立对象
        if (layout.positions_offset != 0)
        {
            construct_array(base + layout.positions_offset, data.positions);
        }
        if (layout.normals_offset != 0)
        {
            construct_array(base + layout.normals_offset, data.normals);
        }
        if (layout.tangents_offset != 0)
        {
            construct_array(base + layout.tangents_offset, data.tangents);
        }
        if (layout.texcoords_offset != 0)
        {
            construct_array(base + layout.texcoords_offset, data.texcoords);
        }
        if (layout.colors_offset != 0)
        {
            construct_array(base + layout.colors_offset, data.colors);
        }
        if (layout.indices_offset != 0)
        {
            if (data.uses_u32_indices())
            {
                construct_array(base + layout.indices_offset, data.indices32);
            }
            else
            {
                construct_array(base + layout.indices_offset, data.indices16);
            }
        }
        if (layout.submeshes_offset != 0)
        {
            construct_array(base + layout.submeshes_offset, data.submeshes);
        }
        if (layout.material_slots_offset != 0)
        {
            construct_array(base + layout.material_slots_offset, data.material_slots);
        }
        if (layout.name_pool_offset != 0)
        {
            char* const characters = reinterpret_cast<char*>(base + layout.name_pool_offset);
            for (std::size_t i = 0; i < data.material_name_pool.size(); ++i)
            {
                std::construct_at(characters + i, data.material_name_pool[i]);
            }
        }
        return block;
    }

    MeshView build_mesh_view(const void* data, std::size_t size) noexcept
    {
        static_assert(std::endian::native == std::endian::little,
                      "Mesh 规范块按小端 Schema v1 布局解释，当前实现要求小端目标");

        MeshView view{};
        if (data == nullptr || size < kMeshPayloadHeaderBytes)
        {
            return view;
        }
        if ((reinterpret_cast<std::uintptr_t>(data) % alignof(float)) != 0)
        {
            return view;
        }
        const std::byte* const base = static_cast<const std::byte*>(data);

        if (std::to_integer<std::uint8_t>(base[0]) != 'M' || std::to_integer<std::uint8_t>(base[1]) != 'E'
            || std::to_integer<std::uint8_t>(base[2]) != 'S' || std::to_integer<std::uint8_t>(base[3]) != 'H')
        {
            return view;
        }
        if (read_u16(base + kHeaderOffsetVersion) != kMeshPayloadSchemaVersion
            || read_u16(base + kHeaderOffsetHeaderBytes) != kMeshPayloadHeaderBytes)
        {
            return view;
        }
        const std::uint32_t flags = read_u32(base + kHeaderOffsetFlags);
        if ((flags & ~kMeshPayloadKnownFlagsMask) != 0)
        {
            return view;
        }
        for (std::size_t i = kHeaderOffsetReserved; i < kMeshPayloadHeaderBytes; ++i)
        {
            if (std::to_integer<std::uint8_t>(base[i]) != 0)
            {
                return view;
            }
        }

        const std::uint32_t vertex_count = read_u32(base + kHeaderOffsetVertexCount);
        const std::uint32_t index_count = read_u32(base + kHeaderOffsetIndexCount);
        const std::uint32_t submesh_count = read_u32(base + kHeaderOffsetSubmeshCount);
        const std::uint32_t material_slot_count = read_u32(base + kHeaderOffsetSlotCount);
        const std::uint32_t name_pool_bytes = read_u32(base + kHeaderOffsetNamePoolBytes);
        const std::uint32_t total_bytes = read_u32(base + kHeaderOffsetTotalBytes);
        if (static_cast<std::uint64_t>(total_bytes) != static_cast<std::uint64_t>(size))
        {
            return view;
        }

        const std::uint32_t positions_offset = read_u32(base + kHeaderOffsetPositions);
        const std::uint32_t normals_offset = read_u32(base + kHeaderOffsetNormals);
        const std::uint32_t tangents_offset = read_u32(base + kHeaderOffsetTangents);
        const std::uint32_t texcoords_offset = read_u32(base + kHeaderOffsetTexcoords);
        const std::uint32_t colors_offset = read_u32(base + kHeaderOffsetColors);
        const std::uint32_t indices_offset = read_u32(base + kHeaderOffsetIndices);
        const std::uint32_t submeshes_offset = read_u32(base + kHeaderOffsetSubmeshes);
        const std::uint32_t material_slots_offset = read_u32(base + kHeaderOffsetMaterialSlots);
        const std::uint32_t name_pool_offset = read_u32(base + kHeaderOffsetNamePool);

        const bool has_normals = (flags & kMeshPayloadFlagHasNormals) != 0;
        const bool has_tangents = (flags & kMeshPayloadFlagHasTangents) != 0;
        const bool has_texcoords = (flags & kMeshPayloadFlagHasTexcoords) != 0;
        const bool has_colors = (flags & kMeshPayloadFlagHasColors) != 0;
        const bool index_is_u32 = (flags & kMeshPayloadFlagIndexIsU32) != 0;

        if (has_normals != (normals_offset != 0) || has_tangents != (tangents_offset != 0)
            || has_texcoords != (texcoords_offset != 0) || has_colors != (colors_offset != 0))
        {
            return view;
        }
        if (vertex_count == 0)
        {
            if (index_count != 0 || submesh_count != 0 || material_slot_count != 0 || name_pool_bytes != 0
                || flags != 0)
            {
                return view;
            }
        }
        else if ((index_count == 0) != (indices_offset == 0) || (index_is_u32 && index_count == 0))
        {
            return view;
        }

        const PayloadLayout layout = compute_layout(vertex_count, index_count, submesh_count, material_slot_count,
            name_pool_bytes, flags);
        if (layout.positions_offset != positions_offset || layout.normals_offset != normals_offset
            || layout.tangents_offset != tangents_offset || layout.texcoords_offset != texcoords_offset
            || layout.colors_offset != colors_offset || layout.indices_offset != indices_offset
            || layout.submeshes_offset != submeshes_offset || layout.material_slots_offset != material_slots_offset
            || layout.name_pool_offset != name_pool_offset || layout.total_bytes != total_bytes)
        {
            return view;
        }

        // 16 字节对齐节保证元素对齐；这里再次核对各元素的自然对齐后才构造 span
        const auto is_aligned = [base](std::uint64_t offset, std::size_t alignment) noexcept
        {
            return offset != 0 && (offset % alignment) == 0;
        };
        const std::uint64_t vertex_u64 = static_cast<std::uint64_t>(vertex_count);
        if (vertex_count > 0)
        {
            if (!is_aligned(layout.positions_offset, alignof(float))
                || (has_normals && !is_aligned(layout.normals_offset, alignof(float)))
                || (has_tangents && !is_aligned(layout.tangents_offset, alignof(float)))
                || (has_texcoords && !is_aligned(layout.texcoords_offset, alignof(float)))
                || (has_colors && !is_aligned(layout.colors_offset, alignof(float))))
            {
                return view;
            }
            if (index_count > 0
                && !is_aligned(layout.indices_offset, index_is_u32 ? alignof(std::uint32_t) : alignof(std::uint16_t)))
            {
                return view;
            }
        }
        if (submesh_count > 0 && !is_aligned(layout.submeshes_offset, alignof(MeshSubmesh)))
        {
            return view;
        }
        if (material_slot_count > 0 && !is_aligned(layout.material_slots_offset, alignof(MeshMaterialSlot)))
        {
            return view;
        }

        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            view.bounds.min[axis] = read_float(base + kHeaderOffsetBoundsMin + axis * sizeof(float));
            view.bounds.max[axis] = read_float(base + kHeaderOffsetBoundsMax + axis * sizeof(float));
        }
        if (vertex_count > 0)
        {
            view.positions = std::span<const float>(
                reinterpret_cast<const float*>(base + layout.positions_offset), static_cast<std::size_t>(vertex_u64 * 3u));
            if (has_normals)
            {
                view.normals = std::span<const float>(
                    reinterpret_cast<const float*>(base + layout.normals_offset), static_cast<std::size_t>(vertex_u64 * 3u));
            }
            if (has_tangents)
            {
                view.tangents = std::span<const float>(
                    reinterpret_cast<const float*>(base + layout.tangents_offset), static_cast<std::size_t>(vertex_u64 * 4u));
            }
            if (has_texcoords)
            {
                view.texcoords = std::span<const float>(
                    reinterpret_cast<const float*>(base + layout.texcoords_offset), static_cast<std::size_t>(vertex_u64 * 2u));
            }
            if (has_colors)
            {
                view.colors = std::span<const float>(
                    reinterpret_cast<const float*>(base + layout.colors_offset), static_cast<std::size_t>(vertex_u64 * 4u));
            }
        }
        if (index_count > 0)
        {
            if (index_is_u32)
            {
                view.indices32 = std::span<const std::uint32_t>(
                    reinterpret_cast<const std::uint32_t*>(base + layout.indices_offset), index_count);
            }
            else
            {
                view.indices16 = std::span<const std::uint16_t>(
                    reinterpret_cast<const std::uint16_t*>(base + layout.indices_offset), index_count);
            }
        }
        if (submesh_count > 0)
        {
            view.submeshes = std::span<const MeshSubmesh>(
                reinterpret_cast<const MeshSubmesh*>(base + layout.submeshes_offset), submesh_count);
        }
        if (material_slot_count > 0)
        {
            view.material_slots = std::span<const MeshMaterialSlot>(
                reinterpret_cast<const MeshMaterialSlot*>(base + layout.material_slots_offset), material_slot_count);
        }
        if (name_pool_bytes > 0)
        {
            view.material_name_pool = std::string_view(
                reinterpret_cast<const char*>(base + layout.name_pool_offset), name_pool_bytes);
        }
        return view;
    }
} // namespace ID::Asset::Detail

namespace ID::Asset
{
    MeshView make_mesh_view(const void* data, std::size_t size) noexcept
    {
        return Detail::build_mesh_view(data, size);
    }
} // namespace ID::Asset
