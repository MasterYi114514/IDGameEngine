#include "Types/Mesh/MeshValidate.hpp"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "IDAssetLifeCycle.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：Mesh canonical 中间数据校验实现。
 *
 *  失败一律返回 `InvalidData` 并在 `set_error_text` 写入定位文本；本函数不分配、不做 I/O。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        bool is_finite_values(const std::vector<float>& values) noexcept
        {
            for (const float value : values)
            {
                if (!std::isfinite(value))
                {
                    return false;
                }
            }
            return true;
        }

        bool is_bitwise_equal(const MeshBounds& lhs, const MeshBounds& rhs) noexcept
        {
            for (std::size_t i = 0; i < 3; ++i)
            {
                if (std::bit_cast<std::uint32_t>(lhs.min[i]) != std::bit_cast<std::uint32_t>(rhs.min[i]))
                {
                    return false;
                }
                if (std::bit_cast<std::uint32_t>(lhs.max[i]) != std::bit_cast<std::uint32_t>(rhs.max[i]))
                {
                    return false;
                }
            }
            return true;
        }

        bool is_zero_bits_bounds(const MeshBounds& bounds) noexcept
        {
            for (std::size_t i = 0; i < 3; ++i)
            {
                if (std::bit_cast<std::uint32_t>(bounds.min[i]) != 0u
                    || std::bit_cast<std::uint32_t>(bounds.max[i]) != 0u)
                {
                    return false;
                }
            }
            return true;
        }
    } // namespace

    MeshBounds compute_mesh_bounds(std::span<const float> positions) noexcept
    {
        MeshBounds bounds{};
        if (positions.size() < 3 || (positions.size() % 3) != 0)
        {
            return bounds;
        }

        const std::size_t vertex_count = positions.size() / 3;
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            bounds.min[axis] = positions[axis];
            bounds.max[axis] = positions[axis];
        }
        for (std::size_t vertex = 1; vertex < vertex_count; ++vertex)
        {
            const std::size_t base = vertex * 3;
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const float value = positions[base + axis];
                if (value < bounds.min[axis])
                {
                    bounds.min[axis] = value;
                }
                if (value > bounds.max[axis])
                {
                    bounds.max[axis] = value;
                }
            }
        }
        return bounds;
    }

    Result<void> validate_mesh_data(const MeshData& data) noexcept
    {
        constexpr std::uint64_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();

        if ((data.positions.size() % 3) != 0)
        {
            set_error_text("Mesh 校验：positions 长度不是 3 的倍数");
            return AssetError::InvalidData;
        }
        const std::uint64_t vertex_count = data.positions.size() / 3;
        if (vertex_count > kMaxU32)
        {
            set_error_text("Mesh 校验：顶点数超出 32 位计数上限");
            return AssetError::InvalidData;
        }

        if (vertex_count == 0)
        {
            if (!data.normals.empty() || !data.tangents.empty() || !data.texcoords.empty() || !data.colors.empty()
                || !data.indices16.empty() || !data.indices32.empty() || !data.submeshes.empty()
                || !data.material_slots.empty() || !data.material_name_pool.empty())
            {
                set_error_text("Mesh 校验：空顶点网格不得携带属性流、索引、子网格或材质槽");
                return AssetError::InvalidData;
            }
            if (!is_zero_bits_bounds(data.bounds))
            {
                set_error_text("Mesh 校验：空网格的 AABB 必须是全 0");
                return AssetError::InvalidData;
            }
            return Result<void>::success();
        }

        if (!data.normals.empty() && data.normals.size() != vertex_count * 3)
        {
            set_error_text("Mesh 校验：normals 长度必须是 0 或 顶点数 × 3");
            return AssetError::InvalidData;
        }
        if (!data.tangents.empty() && data.tangents.size() != vertex_count * 4)
        {
            set_error_text("Mesh 校验：tangents 长度必须是 0 或 顶点数 × 4");
            return AssetError::InvalidData;
        }
        if (!data.texcoords.empty() && data.texcoords.size() != vertex_count * 2)
        {
            set_error_text("Mesh 校验：texcoords 长度必须是 0 或 顶点数 × 2");
            return AssetError::InvalidData;
        }
        if (!data.colors.empty() && data.colors.size() != vertex_count * 4)
        {
            set_error_text("Mesh 校验：colors 长度必须是 0 或 顶点数 × 4");
            return AssetError::InvalidData;
        }

        const bool has_u16 = !data.indices16.empty();
        const bool has_u32 = !data.indices32.empty();
        if (has_u16 == has_u32)
        {
            set_error_text("Mesh 校验：indices16 与 indices32 必须恰有其一非空且索引数大于 0");
            return AssetError::InvalidData;
        }
        const std::uint64_t index_count = has_u32 ? data.indices32.size() : data.indices16.size();
        if (index_count > kMaxU32)
        {
            set_error_text("Mesh 校验：索引数超出 32 位计数上限");
            return AssetError::InvalidData;
        }
        if ((index_count % 3) != 0)
        {
            set_error_text("Mesh 校验：索引数必须是 3 的倍数（三角列表）");
            return AssetError::InvalidData;
        }

        if (has_u16)
        {
            for (const std::uint16_t index : data.indices16)
            {
                if (static_cast<std::uint64_t>(index) >= vertex_count)
                {
                    set_error_text("Mesh 校验：u16 索引越出顶点数范围");
                    return AssetError::InvalidData;
                }
            }
        }
        else
        {
            std::uint32_t max_index = 0;
            for (const std::uint32_t index : data.indices32)
            {
                if (static_cast<std::uint64_t>(index) >= vertex_count)
                {
                    set_error_text("Mesh 校验：u32 索引越出顶点数范围");
                    return AssetError::InvalidData;
                }
                if (index > max_index)
                {
                    max_index = index;
                }
            }
            if (max_index <= 0xFFFFu)
            {
                set_error_text("Mesh 校验：最大索引不超过 0xFFFF 时必须使用 u16 索引流（规范宽度）");
                return AssetError::InvalidData;
            }
        }

        if (data.submeshes.empty())
        {
            set_error_text("Mesh 校验：非空索引流必须至少包含一个子网格");
            return AssetError::InvalidData;
        }

        std::uint64_t expected_first = 0;
        for (const MeshSubmesh& submesh : data.submeshes)
        {
            if (submesh.topology != MeshTopology::TriangleList)
            {
                set_error_text("Mesh 校验：子网格拓扑只支持 TriangleList");
                return AssetError::InvalidData;
            }
            if (submesh.index_count == 0 || (submesh.index_count % 3) != 0)
            {
                set_error_text("Mesh 校验：子网格 index_count 必须是非零的 3 的倍数");
                return AssetError::InvalidData;
            }
            if (static_cast<std::uint64_t>(submesh.first_index) != expected_first)
            {
                set_error_text("Mesh 校验：子网格必须首尾相接且按索引流顺序排列");
                return AssetError::InvalidData;
            }
            expected_first += submesh.index_count;
            if (expected_first > index_count)
            {
                set_error_text("Mesh 校验：子网格范围越出索引流");
                return AssetError::InvalidData;
            }
            if (submesh.material_slot != kMeshNoMaterialSlot
                && static_cast<std::uint64_t>(submesh.material_slot) >= data.material_slots.size())
            {
                set_error_text("Mesh 校验：子网格 material_slot 越出材质槽表");
                return AssetError::InvalidData;
            }
        }
        if (expected_first != index_count)
        {
            set_error_text("Mesh 校验：子网格未完整覆盖索引流");
            return AssetError::InvalidData;
        }

        const std::uint64_t pool_size = data.material_name_pool.size();
        if (pool_size > kMaxU32 || data.material_slots.size() > kMaxU32)
        {
            set_error_text("Mesh 校验：材质槽表或名称池超出 32 位计数上限");
            return AssetError::InvalidData;
        }
        if (!Types::is_valid_utf8(reinterpret_cast<const std::byte*>(data.material_name_pool.data()),
                                  data.material_name_pool.size()))
        {
            set_error_text("Mesh 校验：材质名称池不是合法 UTF-8");
            return AssetError::InvalidData;
        }
        for (const MeshMaterialSlot& slot : data.material_slots)
        {
            const std::uint64_t end = static_cast<std::uint64_t>(slot.name_offset) + slot.name_length;
            if (end > pool_size)
            {
                set_error_text("Mesh 校验：材质槽名范围越出名称池");
                return AssetError::InvalidData;
            }
            if (slot.name_length != 0
                && !Types::is_valid_utf8(reinterpret_cast<const std::byte*>(data.material_name_pool.data() + slot.name_offset),
                                         slot.name_length))
            {
                set_error_text("Mesh 校验：材质槽名不是合法 UTF-8");
                return AssetError::InvalidData;
            }
        }

        if (!is_finite_values(data.positions) || !is_finite_values(data.normals) || !is_finite_values(data.tangents)
            || !is_finite_values(data.texcoords) || !is_finite_values(data.colors))
        {
            set_error_text("Mesh 校验：属性流包含非有限浮点值");
            return AssetError::InvalidData;
        }

        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            if (!std::isfinite(data.bounds.min[axis]) || !std::isfinite(data.bounds.max[axis]))
            {
                set_error_text("Mesh 校验：AABB 包含非有限浮点值");
                return AssetError::InvalidData;
            }
            if (data.bounds.min[axis] > data.bounds.max[axis])
            {
                set_error_text("Mesh 校验：AABB 的 min 大于 max");
                return AssetError::InvalidData;
            }
        }
        const MeshBounds computed = compute_mesh_bounds(std::span<const float>(data.positions));
        if (!is_bitwise_equal(data.bounds, computed))
        {
            set_error_text("Mesh 校验：AABB 与 positions 的精确极值不一致");
            return AssetError::InvalidData;
        }

        return Result<void>::success();
    }
} // namespace ID::Asset::Detail
