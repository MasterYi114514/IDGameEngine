#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "IDAsset/Types/Mesh.hpp"

/**
 *  IDAsset 内部：Mesh 的 owned canonical 中间数据（不进公开 include 路径）。
 *
 *  - 由源格式解析器（OBJ / STL）与规范载荷解码器产出，是提交给规范载荷编码器与 CPU 视图的唯一中间形态；
 *  - 全部批量数据放在 `std::vector` 里，`view()` 返回借用这些容器的真实 CPU 视图（span/string_view），
 *    不把源文件字节直接强转成几何结构，也不对源数据做原样 rechunk；
 *  - 不变量由 `validate_mesh_data` 统一检查：属性流长度、索引流宽度与范围、子网格完整覆盖、
 *    材质槽名范围与 UTF-8、全部浮点有限、AABB 与 positions 精确一致。
 */

namespace ID::Asset::Detail
{
    struct MeshData
    {
        MeshBounds                  bounds{};                   // 局部空间 AABB
        std::vector<float>          positions;                 // f32x3，3 * vertex_count
        std::vector<float>          normals;                   // 0 或 3 * vertex_count
        std::vector<float>          tangents;                  // 0 或 4 * vertex_count
        std::vector<float>          texcoords;                 // 0 或 2 * vertex_count
        std::vector<float>          colors;                    // 0 或 4 * vertex_count（RGBA）
        std::vector<std::uint16_t>  indices16;                 // 16 位索引流（与 indices32 互斥）
        std::vector<std::uint32_t>  indices32;                 // 32 位索引流
        std::vector<MeshSubmesh>    submeshes;                 // 子网格范围
        std::vector<MeshMaterialSlot> material_slots;          // 材质槽表
        std::string                 material_name_pool;        // 材质槽名 UTF-8 字节池

        [[nodiscard]] bool uses_u32_indices() const noexcept
        {
            return !indices32.empty();
        }

        [[nodiscard]] std::size_t vertex_count() const noexcept
        {
            return positions.size() / 3;
        }

        [[nodiscard]] std::size_t index_count() const noexcept
        {
            return uses_u32_indices() ? indices32.size() : indices16.size();
        }

        /**
         *  @brief 借用本对象存储的只读 CPU 视图
         *  @return 视图的 span/string_view 指向本对象容器；本对象被移动、修改或析构后视图失效
         */
        [[nodiscard]] MeshView view() const noexcept
        {
            MeshView result{};
            result.bounds = bounds;
            result.positions = std::span<const float>(positions);
            result.normals = std::span<const float>(normals);
            result.tangents = std::span<const float>(tangents);
            result.texcoords = std::span<const float>(texcoords);
            result.colors = std::span<const float>(colors);
            result.indices16 = std::span<const std::uint16_t>(indices16);
            result.indices32 = std::span<const std::uint32_t>(indices32);
            result.submeshes = std::span<const MeshSubmesh>(submeshes);
            result.material_slots = std::span<const MeshMaterialSlot>(material_slots);
            result.material_name_pool = std::string_view(material_name_pool);
            return result;
        }
    };
} // namespace ID::Asset::Detail
