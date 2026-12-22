#include "Import/Gltf/GltfImport.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "Import/Gltf/GltfAccessor.hpp"
#include "Import/Gltf/GltfBuffer.hpp"
#include "Import/Gltf/GltfDocument.hpp"
#include "Types/Mesh/MeshValidate.hpp"

/**
 *  IDAsset 内部：glTF / GLB → Mesh 中间数据导入。
 *
 *  - 网格选择：`merge_all_meshes` 时按 `meshes` 数组顺序合并全部网格；否则单网格文件直接取唯一网格，
 *    多网格文件必须用 `select_variant` 给出网格名（必须唯一匹配）或十进制下标，不能静默丢弃其余网格；
 *  - 每个 primitive 产生一个子网格（`TriangleList`），不同 primitive 的顶点流按顺序拼接、索引加上
 *    顶点基址偏移；非索引图元按顶点顺序生成索引；最终索引宽度按全局最大索引选 u16 或 u32；
 *  - 属性流（法线/切线/TEXCOORD_0/COLOR_0）在参与合并的全部图元间必须一致地存在或缺失，否则
 *    `UnsupportedOperation`；`TEXCOORD_1+`、`JOINTS_*`、`WEIGHTS_*` 等默认布局不表示的语义同样
 *    `UnsupportedOperation`，`_` 前缀的应用自定义属性按规范忽略并计数；
 *  - 材质槽按 primitive 引用的 material 下标首次使用顺序建立，槽名为材质名（无名材质槽名为空串）；
 *    未绑定材质的子网格 `material_slot = kMeshNoMaterialSlot`。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        const GltfAttribute* find_attribute(const GltfPrimitive& primitive, std::string_view name) noexcept
        {
            for (const GltfAttribute& attribute : primitive.attributes)
            {
                if (attribute.name == name)
                {
                    return &attribute;
                }
            }
            return nullptr;
        }

        bool has_name_prefix(std::string_view name, std::string_view prefix) noexcept
        {
            return name.size() >= prefix.size() && name.compare(0, prefix.size(), prefix) == 0;
        }

        // 校验属性名并计数被忽略的应用自定义属性
        AssetError classify_attributes(const GltfPrimitive& primitive, GltfImportReport& report)
        {
            for (const GltfAttribute& attribute : primitive.attributes)
            {
                const std::string_view name(attribute.name);
                if (name == "POSITION" || name == "NORMAL" || name == "TANGENT" || name == "TEXCOORD_0"
                    || name == "COLOR_0")
                {
                    continue;
                }
                if (!name.empty() && name.front() == '_')
                {
                    ++report.ignored_custom_attributes;
                    continue;
                }
                if (has_name_prefix(name, "TEXCOORD_") || has_name_prefix(name, "JOINTS_")
                    || has_name_prefix(name, "WEIGHTS_"))
                {
                    set_error_text("glTF 导入：默认 Mesh 布局不表示 TEXCOORD_1+ / JOINTS / WEIGHTS 属性");
                    return AssetError::UnsupportedOperation;
                }
                set_error_text("glTF 导入：primitive 含未知的非应用自定义属性");
                return AssetError::InvalidData;
            }
            return AssetError::None;
        }

        // 多个图元合并时属性流存在性必须一致
        AssetError unify_stream_presence(bool present, std::uint8_t& state, const char* mismatch_text)
        {
            const std::uint8_t wanted = present ? 1u : 2u;
            if (state == 0u)
            {
                state = wanted;
                return AssetError::None;
            }
            if (state != wanted)
            {
                set_error_text(mismatch_text);
                return AssetError::UnsupportedOperation;
            }
            return AssetError::None;
        }

        bool parse_decimal_index(std::string_view text, std::uint32_t& out) noexcept
        {
            if (text.empty() || text.size() > 10u)
            {
                return false;
            }
            std::uint64_t value = 0;
            for (const char ch : text)
            {
                if (ch < '0' || ch > '9')
                {
                    return false;
                }
                value = value * 10u + static_cast<std::uint64_t>(ch - '0');
                if (value > 0xFFFF'FFFFull)
                {
                    return false;
                }
            }
            out = static_cast<std::uint32_t>(value);
            return true;
        }

        AssetError select_mesh(const GltfDocument& document, const GltfMeshImportOptions& options,
                               std::vector<std::uint32_t>& out)
        {
            out.clear();
            if (options.merge_all_meshes)
            {
                if (document.meshes.empty())
                {
                    set_error_text("glTF 导入：文件没有可合并的网格");
                    return AssetError::InvalidData;
                }
                out.reserve(document.meshes.size());
                for (std::uint32_t index = 0; index < static_cast<std::uint32_t>(document.meshes.size()); ++index)
                {
                    out.push_back(index);
                }
                return AssetError::None;
            }
            if (document.meshes.empty())
            {
                set_error_text("glTF 导入：文件没有网格");
                return AssetError::InvalidData;
            }
            if (document.meshes.size() == 1u)
            {
                if (!options.select_variant.empty())
                {
                    const std::string_view variant = options.select_variant;
                    const std::string_view only_name = document.meshes[0].name;
                    const bool name_matches = !only_name.empty() && only_name == variant;
                    std::uint32_t index_value = 0;
                    const bool index_matches = parse_decimal_index(variant, index_value) && index_value == 0u;
                    if (!name_matches && !index_matches)
                    {
                        set_error_text("glTF 导入：variant 未匹配到任何网格名或下标");
                        return AssetError::InvalidData;
                    }
                }
                out.push_back(0);
                return AssetError::None;
            }
            if (options.select_variant.empty())
            {
                set_error_text("glTF 导入：文件含多个网格，需用 variant 指定网格名/下标或使用合并格式键");
                return AssetError::InvalidData;
            }

            const std::string_view variant = options.select_variant;
            std::uint32_t matched = 0;
            std::uint32_t match_count = 0;
            for (std::uint32_t index = 0; index < static_cast<std::uint32_t>(document.meshes.size()); ++index)
            {
                if (!document.meshes[index].name.empty() && document.meshes[index].name == variant)
                {
                    matched = index;
                    ++match_count;
                }
            }
            if (match_count > 1u)
            {
                set_error_text("glTF 导入：variant 匹配多个同名网格");
                return AssetError::InvalidData;
            }
            if (match_count == 1u)
            {
                out.push_back(matched);
                return AssetError::None;
            }
            std::uint32_t index_value = 0;
            if (parse_decimal_index(variant, index_value) && index_value < document.meshes.size())
            {
                out.push_back(index_value);
                return AssetError::None;
            }
            set_error_text("glTF 导入：variant 未匹配到任何网格名或下标");
            return AssetError::InvalidData;
        }
    } // namespace

    Result<GltfMeshImportResult> import_gltf_mesh(ByteView input, const GltfImportSource& source,
                                                  const GltfMeshImportOptions& options)
    {
        Result<GltfDocument> parsed = parse_gltf_document(input, options.limits);
        if (!parsed)
        {
            return parsed.error();
        }
        const GltfDocument& document = parsed.value();

        std::vector<std::uint32_t> selected_meshes;
        const AssetError select_error = select_mesh(document, options, selected_meshes);
        if (select_error != AssetError::None)
        {
            return select_error;
        }

        GltfBufferStore buffers(document, source.source_relative_path, source.external, options.limits);
        GltfMeshImportResult result{};
        MeshData& mesh = result.mesh;

        std::vector<std::uint32_t> indices;
        std::unordered_map<std::uint32_t, std::uint32_t> slot_by_material;
        std::uint64_t total_vertices = 0;
        std::uint64_t total_indices = 0;
        std::uint32_t max_index = 0;
        std::uint8_t normal_state = 0;
        std::uint8_t tangent_state = 0;
        std::uint8_t texcoord_state = 0;
        std::uint8_t color_state = 0;

        for (const std::uint32_t mesh_index : selected_meshes)
        {
            const GltfMesh& source_mesh = document.meshes[mesh_index];
            for (const GltfPrimitive& primitive : source_mesh.primitives)
            {
                if (primitive.mode != 4u)
                {
                    set_error_text("glTF 导入：primitive.mode 不是 TRIANGLES，Mesh 默认布局不支持其它拓扑");
                    return AssetError::UnsupportedOperation;
                }
                AssetError error = classify_attributes(primitive, result.report);
                if (error != AssetError::None)
                {
                    return error;
                }
                const GltfAttribute* const position_attribute = find_attribute(primitive, "POSITION");
                if (position_attribute == nullptr || position_attribute->accessor >= document.accessors.size())
                {
                    set_error_text("glTF 导入：primitive 缺少 POSITION 属性");
                    return AssetError::InvalidData;
                }
                const std::uint32_t vertex_count = document.accessors[position_attribute->accessor].count;
                if (static_cast<std::uint64_t>(vertex_count) > options.limits.max_vertices - total_vertices)
                {
                    set_error_text("glTF 导入：累计顶点数超过配额");
                    return AssetError::OutOfBudget;
                }

                const GltfAttribute* const normal_attribute = find_attribute(primitive, "NORMAL");
                const GltfAttribute* const tangent_attribute = find_attribute(primitive, "TANGENT");
                const GltfAttribute* const texcoord_attribute = find_attribute(primitive, "TEXCOORD_0");
                const GltfAttribute* const color_attribute = find_attribute(primitive, "COLOR_0");
                error = unify_stream_presence(normal_attribute != nullptr, normal_state,
                    "glTF 导入：合并的网格图元之间法线流的存在性不一致");
                if (error != AssetError::None)
                {
                    return error;
                }
                error = unify_stream_presence(tangent_attribute != nullptr, tangent_state,
                    "glTF 导入：合并的网格图元之间切线流的存在性不一致");
                if (error != AssetError::None)
                {
                    return error;
                }
                error = unify_stream_presence(texcoord_attribute != nullptr, texcoord_state,
                    "glTF 导入：合并的网格图元之间 TEXCOORD_0 的存在性不一致");
                if (error != AssetError::None)
                {
                    return error;
                }
                error = unify_stream_presence(color_attribute != nullptr, color_state,
                    "glTF 导入：合并的网格图元之间 COLOR_0 的存在性不一致");
                if (error != AssetError::None)
                {
                    return error;
                }

                const auto check_count = [vertex_count](const GltfAttribute* attribute,
                                                        const GltfDocument& doc) noexcept -> bool
                {
                    return attribute == nullptr || attribute->accessor >= doc.accessors.size()
                        || doc.accessors[attribute->accessor].count == vertex_count;
                };
                if (!check_count(normal_attribute, document) || !check_count(tangent_attribute, document)
                    || !check_count(texcoord_attribute, document) || !check_count(color_attribute, document))
                {
                    set_error_text("glTF 导入：同一图元的各属性 accessor.count 必须一致");
                    return AssetError::InvalidData;
                }

                const std::uint32_t vertex_base = static_cast<std::uint32_t>(total_vertices);
                error = read_gltf_vertex_stream(document, buffers, position_attribute->accessor,
                                                GltfVertexSemantic::Position, options.limits, mesh.positions);
                if (error != AssetError::None)
                {
                    return error;
                }
                if (normal_attribute != nullptr)
                {
                    error = read_gltf_vertex_stream(document, buffers, normal_attribute->accessor,
                                                    GltfVertexSemantic::Normal, options.limits, mesh.normals);
                    if (error != AssetError::None)
                    {
                        return error;
                    }
                }
                if (tangent_attribute != nullptr)
                {
                    error = read_gltf_vertex_stream(document, buffers, tangent_attribute->accessor,
                                                    GltfVertexSemantic::Tangent, options.limits, mesh.tangents);
                    if (error != AssetError::None)
                    {
                        return error;
                    }
                }
                if (texcoord_attribute != nullptr)
                {
                    error = read_gltf_vertex_stream(document, buffers, texcoord_attribute->accessor,
                                                    GltfVertexSemantic::TexCoord, options.limits, mesh.texcoords);
                    if (error != AssetError::None)
                    {
                        return error;
                    }
                }
                if (color_attribute != nullptr)
                {
                    error = read_gltf_vertex_stream(document, buffers, color_attribute->accessor,
                                                    GltfVertexSemantic::Color, options.limits, mesh.colors);
                    if (error != AssetError::None)
                    {
                        return error;
                    }
                }

                const std::size_t first_index = indices.size();
                std::uint32_t index_count = 0;
                if (primitive.indices != kGltfNoIndex)
                {
                    if (primitive.indices >= document.accessors.size())
                    {
                        set_error_text("glTF 导入：primitive.indices 越界");
                        return AssetError::InvalidData;
                    }
                    const std::uint32_t count = document.accessors[primitive.indices].count;
                    if ((count % 3u) != 0u)
                    {
                        set_error_text("glTF 导入：索引数不是 3 的倍数（TRIANGLES）");
                        return AssetError::InvalidData;
                    }
                    if (static_cast<std::uint64_t>(count) > options.limits.max_indices - total_indices)
                    {
                        set_error_text("glTF 导入：累计索引数超过配额");
                        return AssetError::OutOfBudget;
                    }
                    const std::size_t before = indices.size();
                    error = read_gltf_index_stream(document, buffers, primitive.indices, options.limits, indices);
                    if (error != AssetError::None)
                    {
                        return error;
                    }
                    for (std::size_t index = before; index < indices.size(); ++index)
                    {
                        const std::uint32_t local = indices[index];
                        if (local >= vertex_count)
                        {
                            set_error_text("glTF 导入：索引值越出该图元的顶点数范围");
                            return AssetError::InvalidData;
                        }
                        const std::uint64_t global = static_cast<std::uint64_t>(vertex_base) + local;
                        if (global > 0xFFFF'FFFFull)
                        {
                            set_error_text("glTF 导入：合并后的顶点索引超出 32 位");
                            return AssetError::OutOfBudget;
                        }
                        indices[index] = static_cast<std::uint32_t>(global);
                        if (static_cast<std::uint32_t>(global) > max_index)
                        {
                            max_index = static_cast<std::uint32_t>(global);
                        }
                    }
                    index_count = count;
                }
                else
                {
                    if ((vertex_count % 3u) != 0u)
                    {
                        set_error_text("glTF 导入：非索引图元的顶点数不是 3 的倍数（TRIANGLES）");
                        return AssetError::InvalidData;
                    }
                    if (static_cast<std::uint64_t>(vertex_count) > options.limits.max_indices - total_indices)
                    {
                        set_error_text("glTF 导入：累计索引数超过配额");
                        return AssetError::OutOfBudget;
                    }
                    const std::size_t before = indices.size();
                    indices.resize(before + vertex_count);
                    for (std::uint32_t index = 0; index < vertex_count; ++index)
                    {
                        const std::uint32_t global = vertex_base + index;
                        indices[before + index] = global;
                        if (global > max_index)
                        {
                            max_index = global;
                        }
                    }
                    index_count = vertex_count;
                }
                if (mesh.submeshes.size() >= options.limits.max_submeshes)
                {
                    set_error_text("glTF 导入：子网格数量超过配额");
                    return AssetError::OutOfBudget;
                }

                std::uint32_t material_slot = kMeshNoMaterialSlot;
                if (primitive.material != kGltfNoIndex)
                {
                    const auto existing = slot_by_material.find(primitive.material);
                    if (existing != slot_by_material.end())
                    {
                        material_slot = existing->second;
                    }
                    else
                    {
                        const std::string& name = document.materials[primitive.material].name;
                        if (mesh.material_slots.size() >= options.limits.max_material_slots)
                        {
                            set_error_text("glTF 导入：材质槽数量超过配额");
                            return AssetError::OutOfBudget;
                        }
                        if (static_cast<std::uint64_t>(mesh.material_name_pool.size()) + name.size()
                            > options.limits.max_name_bytes)
                        {
                            set_error_text("glTF 导入：材质名称池超过配额");
                            return AssetError::OutOfBudget;
                        }
                        MeshMaterialSlot slot{};
                        slot.name_offset = static_cast<std::uint32_t>(mesh.material_name_pool.size());
                        slot.name_length = static_cast<std::uint32_t>(name.size());
                        mesh.material_name_pool.append(name);
                        material_slot = static_cast<std::uint32_t>(mesh.material_slots.size());
                        mesh.material_slots.push_back(slot);
                        slot_by_material.emplace(primitive.material, material_slot);
                    }
                }

                MeshSubmesh submesh{};
                submesh.first_index = static_cast<std::uint32_t>(first_index);
                submesh.index_count = index_count;
                submesh.material_slot = material_slot;
                submesh.topology = MeshTopology::TriangleList;
                mesh.submeshes.push_back(submesh);
                total_indices += index_count;
                total_vertices += vertex_count;
                ++result.report.primitives_imported;
            }
        }

        if (mesh.submeshes.empty() || total_vertices == 0 || indices.empty())
        {
            set_error_text("glTF 导入：没有可导入的图元几何");
            return AssetError::InvalidData;
        }
        if (max_index <= 0xFFFFu)
        {
            mesh.indices16.resize(indices.size());
            for (std::size_t index = 0; index < indices.size(); ++index)
            {
                mesh.indices16[index] = static_cast<std::uint16_t>(indices[index]);
            }
        }
        else
        {
            mesh.indices32 = std::move(indices);
        }
        mesh.bounds = compute_mesh_bounds(std::span<const float>(mesh.positions));
        const Result<void> validated = validate_mesh_data(mesh);
        if (!validated)
        {
            return validated.error();
        }

        result.report.meshes_total = static_cast<std::uint32_t>(document.meshes.size());
        result.report.glb_bin_buffers = buffers.glb_bin_buffers();
        result.report.data_uri_buffers = buffers.data_uri_buffers();
        result.report.external_buffers = buffers.external_buffers();
        return result;
    }
} // namespace ID::Asset::Detail
