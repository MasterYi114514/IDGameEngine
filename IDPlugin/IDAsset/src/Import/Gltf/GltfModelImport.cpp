#include "Import/Gltf/GltfImport.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "Import/Gltf/GltfDocument.hpp"
#include "Import/Mesh/ModelPayload.hpp"

/**
 *  IDAsset 内部：glTF / GLB → Model 中间数据导入。
 *
 *  - 保留 glTF 全部节点（不按 scene 裁剪）：父子关系由各节点 `children` 推出，每个节点至多一个父节点，
 *    根节点父索引为 `kModelRootParent`；`scenes` / `scene` 不进入 Model 视图（ModelNode 无场景字段）；
 *  - 局部变换：`matrix` 原样按列主序复制；TRS 按 `M = T × R × S` 合成（四元数 XYZW，零长度拒绝、
 *    非单位长度按归一化后使用）；`matrix` 与 TRS 同时出现已在文档解析期拒绝；
 *  - 网格子项键 = 唯一网格名，网格无名或重名时用十进制下标（与 Mesh 导入的 variant 选择规则一致）；
 *  - 每节点材质绑定为该节点网格各 primitive 引用材质名的去重列表（保持首次使用顺序）；
 *  - 模型不读取 buffer / 几何数据，因此外链缺失不影响 Model 载入。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        AssetError append_pool_string(std::string& pool, std::string_view text, std::uint32_t max_bytes,
                                      std::uint32_t& out_offset, std::uint32_t& out_length)
        {
            const std::uint64_t total = static_cast<std::uint64_t>(pool.size()) + text.size();
            if (total > max_bytes)
            {
                set_error_text("glTF 导入：模型字符串池超过配额");
                return AssetError::OutOfBudget;
            }
            if (total > 0xFFFF'FFFFull)
            {
                set_error_text("glTF 导入：模型字符串池超出 32 位长度上限");
                return AssetError::OutOfBudget;
            }
            out_offset = static_cast<std::uint32_t>(pool.size());
            out_length = static_cast<std::uint32_t>(text.size());
            pool.append(text.data(), text.size());
            return AssetError::None;
        }

        AssetError compute_local_matrix(const GltfNode& node, std::array<float, 16>& out)
        {
            if (node.has_matrix)
            {
                out = node.matrix;
                return AssetError::None;
            }
            const double x = static_cast<double>(node.rotation[0]);
            const double y = static_cast<double>(node.rotation[1]);
            const double z = static_cast<double>(node.rotation[2]);
            const double w = static_cast<double>(node.rotation[3]);
            const double length_squared = x * x + y * y + z * z + w * w;
            if (!std::isfinite(length_squared) || length_squared <= 0.0)
            {
                set_error_text("glTF 导入：node.rotation 不是合法四元数");
                return AssetError::InvalidData;
            }
            const double inverse_length = 1.0 / std::sqrt(length_squared);
            if (!std::isfinite(inverse_length))
            {
                set_error_text("glTF 导入：node.rotation 归一化失败");
                return AssetError::InvalidData;
            }
            const double qx = x * inverse_length;
            const double qy = y * inverse_length;
            const double qz = z * inverse_length;
            const double qw = w * inverse_length;
            const double r00 = 1.0 - 2.0 * (qy * qy + qz * qz);
            const double r01 = 2.0 * (qx * qy - qw * qz);
            const double r02 = 2.0 * (qx * qz + qw * qy);
            const double r10 = 2.0 * (qx * qy + qw * qz);
            const double r11 = 1.0 - 2.0 * (qx * qx + qz * qz);
            const double r12 = 2.0 * (qy * qz - qw * qx);
            const double r20 = 2.0 * (qx * qz - qw * qy);
            const double r21 = 2.0 * (qy * qz + qw * qx);
            const double r22 = 1.0 - 2.0 * (qx * qx + qy * qy);
            const double sx = static_cast<double>(node.scale[0]);
            const double sy = static_cast<double>(node.scale[1]);
            const double sz = static_cast<double>(node.scale[2]);
            const double tx = static_cast<double>(node.translation[0]);
            const double ty = static_cast<double>(node.translation[1]);
            const double tz = static_cast<double>(node.translation[2]);

            // 列主序 4x4：列为 R 的三列分别乘 scale，末列为平移
            const double values[16] = {
                r00 * sx, r10 * sx, r20 * sx, 0.0,
                r01 * sy, r11 * sy, r21 * sy, 0.0,
                r02 * sz, r12 * sz, r22 * sz, 0.0,
                tx, ty, tz, 1.0,
            };
            for (std::size_t index = 0; index < 16; ++index)
            {
                const float converted = static_cast<float>(values[index]);
                if (!std::isfinite(converted))
                {
                    set_error_text("glTF 导入：node 局部变换包含溢出或非有限值");
                    return AssetError::InvalidData;
                }
                out[index] = converted;
            }
            return AssetError::None;
        }

        AssetError append_bindings(const GltfDocument& document, const GltfMesh& mesh,
                                   const GltfModelImportOptions& options, ModelData& model,
                                   std::uint32_t& out_first, std::uint32_t& out_count)
        {
            out_first = static_cast<std::uint32_t>(model.material_bindings.size());
            std::vector<std::string_view> seen;
            for (const GltfPrimitive& primitive : mesh.primitives)
            {
                if (primitive.material == kGltfNoIndex)
                {
                    continue;
                }
                const std::string& name = document.materials[primitive.material].name;
                bool already = false;
                for (const std::string_view known : seen)
                {
                    if (known == name)
                    {
                        already = true;
                        break;
                    }
                }
                if (already)
                {
                    continue;
                }
                seen.emplace_back(name);
                if (model.material_bindings.size() >= options.limits.max_bindings)
                {
                    set_error_text("glTF 导入：模型材质绑定数超过配额");
                    return AssetError::OutOfBudget;
                }
                ModelMaterialBinding binding{};
                const AssetError pool_error = append_pool_string(model.string_pool, name,
                                                                 options.limits.max_name_bytes,
                                                                 binding.name_offset, binding.name_length);
                if (pool_error != AssetError::None)
                {
                    return pool_error;
                }
                model.material_bindings.push_back(binding);
            }
            out_count = static_cast<std::uint32_t>(model.material_bindings.size() - out_first);
            return AssetError::None;
        }
    } // namespace

    Result<GltfModelImportResult> import_gltf_model(ByteView input, const GltfImportSource& source,
                                                    const GltfModelImportOptions& options)
    {
        (void)source;
        Result<GltfDocument> parsed = parse_gltf_document(input, options.limits);
        if (!parsed)
        {
            return parsed.error();
        }
        const GltfDocument& document = parsed.value();
        const std::size_t node_count = document.nodes.size();

        std::vector<std::uint32_t> parent(node_count, kModelRootParent);
        std::vector<std::uint8_t> has_parent(node_count, 0);
        for (std::size_t index = 0; index < node_count; ++index)
        {
            for (const std::uint32_t child : document.nodes[index].children)
            {
                if (child >= node_count)
                {
                    set_error_text("glTF 导入：node.children 引用越界");
                    return AssetError::InvalidData;
                }
                if (static_cast<std::size_t>(child) == index)
                {
                    set_error_text("glTF 导入：节点不能把自己列为子节点");
                    return AssetError::InvalidData;
                }
                if (has_parent[child] != 0)
                {
                    set_error_text("glTF 导入：节点被多个父节点引用（非严格树）");
                    return AssetError::InvalidData;
                }
                has_parent[child] = 1;
                parent[child] = static_cast<std::uint32_t>(index);
            }
        }

        std::unordered_map<std::string, std::uint32_t> name_counts;
        for (const GltfMesh& mesh : document.meshes)
        {
            if (!mesh.name.empty())
            {
                ++name_counts[mesh.name];
            }
        }
        std::vector<std::string> mesh_keys(document.meshes.size());
        for (std::size_t index = 0; index < document.meshes.size(); ++index)
        {
            const GltfMesh& mesh = document.meshes[index];
            const auto found = mesh.name.empty() ? name_counts.end() : name_counts.find(mesh.name);
            if (found != name_counts.end() && found->second == 1u)
            {
                mesh_keys[index] = mesh.name;
            }
            else
            {
                mesh_keys[index] = std::to_string(index);
            }
        }

        GltfModelImportResult result{};
        ModelData& model = result.model;
        model.nodes.reserve(node_count);
        for (std::size_t index = 0; index < node_count; ++index)
        {
            const GltfNode& source_node = document.nodes[index];
            ModelNode node{};
            node.parent = parent[index];

            AssetError error = append_pool_string(model.string_pool, source_node.name,
                                                  options.limits.max_name_bytes,
                                                  node.name_offset, node.name_length);
            if (error != AssetError::None)
            {
                return error;
            }
            if (source_node.mesh != kGltfNoIndex)
            {
                if (source_node.mesh >= document.meshes.size())
                {
                    set_error_text("glTF 导入：node.mesh 越界");
                    return AssetError::InvalidData;
                }
                error = append_pool_string(model.string_pool, mesh_keys[source_node.mesh],
                                           options.limits.max_name_bytes,
                                           node.mesh_key_offset, node.mesh_key_length);
                if (error != AssetError::None)
                {
                    return error;
                }
                error = append_bindings(document, document.meshes[source_node.mesh], options, model,
                                        node.material_binding_first, node.material_binding_count);
                if (error != AssetError::None)
                {
                    return error;
                }
            }
            else
            {
                node.mesh_key_offset = 0;
                node.mesh_key_length = 0;
                node.material_binding_first = static_cast<std::uint32_t>(model.material_bindings.size());
                node.material_binding_count = 0;
            }

            error = compute_local_matrix(source_node, node.local_matrix);
            if (error != AssetError::None)
            {
                return error;
            }
            model.nodes.push_back(node);
        }

        const Result<void> validated = validate_model_data(model);
        if (!validated)
        {
            return validated.error();
        }
        result.report.node_count = static_cast<std::uint32_t>(node_count);
        result.report.meshes_total = static_cast<std::uint32_t>(document.meshes.size());
        return result;
    }
} // namespace ID::Asset::Detail
