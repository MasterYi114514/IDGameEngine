#include "Import/Gltf/GltfImport.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "Import/Gltf/GltfCommon.hpp"
#include "Import/Gltf/GltfDocument.hpp"
#include "Import/Mesh/MaterialPayload.hpp"

/**
 *  IDAsset 内部：glTF / GLB → Material 中间数据导入。
 *
 *  - PBR 金属-粗糙度字段映射：`baseColorFactor` → base_color（alpha 同步为 opacity）、
 *    `metallicFactor` → metallic、`roughnessFactor` → roughness、`emissiveFactor` → emissive、
 *    `alphaMode` → Opaque/Mask/Blend、`doubleSided` → double_sided；`alphaCutoff`、ambient、specular、
 *    shininess 与 MTL 专用的 illum 无 glTF 对应，illum 写默认值 2，其余写默认值；
 *  - 纹理槽映射：`baseColorTexture` → Diffuse、`emissiveTexture` → Emissive、`normalTexture` → Normal，
 *    只有 `texCoord == 0` 可表示（其它 UV 集合返回 `UnsupportedOperation`）；
 *    纹理引用的地址取图像的相对文件 URI（百分号解码并相对源文件目录规范化）；内嵌图像
 *    （data URI 或 bufferView）没有可记录的相对路径，不写入引用并计入 `skipped_embedded_textures`；
 *    `occlusionTexture` 与 `metallicRoughnessTexture` 没有对应材质槽，计入 `unmapped_textures`；
 *  - 多材质文件必须用 `select_variant` 指定材质名，空 variant 只接受恰好一个材质。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        bool is_data_uri_text(std::string_view uri) noexcept
        {
            return uri.size() >= 5u && uri.compare(0, 5, "data:") == 0;
        }

        AssetError select_material(const GltfDocument& document, std::string_view variant,
                                   std::uint32_t& out_index)
        {
            if (variant.empty())
            {
                if (document.materials.size() != 1u)
                {
                    set_error_text(document.materials.empty()
                        ? "glTF Material 导入：文件中没有材质定义"
                        : "glTF Material 导入：文件含多个材质，需用 variant 指定材质名");
                    return AssetError::InvalidData;
                }
                out_index = 0;
                return AssetError::None;
            }
            std::uint32_t matched = kGltfNoIndex;
            for (std::uint32_t index = 0; index < static_cast<std::uint32_t>(document.materials.size()); ++index)
            {
                if (document.materials[index].name == variant)
                {
                    if (matched != kGltfNoIndex)
                    {
                        set_error_text("glTF Material 导入：variant 匹配多个同名材质");
                        return AssetError::InvalidData;
                    }
                    matched = index;
                }
            }
            if (matched == kGltfNoIndex)
            {
                set_error_text("glTF Material 导入：未找到 variant 指定的材质名");
                return AssetError::InvalidData;
            }
            out_index = matched;
            return AssetError::None;
        }

        AssetError append_texture_ref(const GltfDocument& document, const GltfImportSource& source,
                                      const GltfImportLimits& limits, const GltfTextureInfo& info,
                                      MaterialTextureSlot slot, MaterialData& material,
                                      GltfImportReport& report)
        {
            if (!info.present)
            {
                return AssetError::None;
            }
            if (info.tex_coord != 0u)
            {
                set_error_text("glTF Material 导入：只支持 texCoord 0（TEXCOORD_0）");
                return AssetError::UnsupportedOperation;
            }
            if (info.index >= document.textures.size())
            {
                set_error_text("glTF Material 导入：纹理引用下标越界");
                return AssetError::InvalidData;
            }
            const GltfTexture& texture = document.textures[info.index];
            if (texture.source == kGltfNoIndex)
            {
                set_error_text("glTF Material 导入：纹理缺少 source 图像");
                return AssetError::InvalidData;
            }
            if (texture.source >= document.images.size())
            {
                set_error_text("glTF Material 导入：纹理 source 越界");
                return AssetError::InvalidData;
            }
            const GltfImage& image = document.images[texture.source];
            if (!image.has_uri || is_data_uri_text(image.uri))
            {
                ++report.skipped_embedded_textures;
                return AssetError::None;
            }
            if (source.source_relative_path.empty())
            {
                set_error_text("glTF Material 导入：内存来源无法解析外部图像相对路径");
                return AssetError::MissingDependency;
            }
            std::string decoded;
            if (!percent_decode_uri(image.uri, decoded))
            {
                set_error_text("glTF Material 导入：image.uri 百分号编码非法");
                return AssetError::InvalidData;
            }
            const std::string_view base_dir = parent_directory_of(source.source_relative_path);
            const std::optional<std::string> resolved = resolve_relative_reference(base_dir, decoded);
            if (!resolved)
            {
                set_error_text("glTF Material 导入：图像路径越出挂载根或被路径策略拒绝");
                return AssetError::InvalidData;
            }
            if (static_cast<std::uint64_t>(material.string_pool.size()) + resolved->size()
                > limits.max_name_bytes)
            {
                set_error_text("glTF Material 导入：材质字符串池超过配额");
                return AssetError::OutOfBudget;
            }
            MaterialTextureRef reference{};
            reference.slot = slot;
            reference.path_offset = static_cast<std::uint32_t>(material.string_pool.size());
            reference.path_length = static_cast<std::uint32_t>(resolved->size());
            material.string_pool.append(*resolved);
            material.textures.push_back(reference);
            return AssetError::None;
        }
    } // namespace

    Result<GltfMaterialImportResult> import_gltf_material(ByteView input, const GltfImportSource& source,
                                                          const GltfMaterialImportOptions& options)
    {
        Result<GltfDocument> parsed = parse_gltf_document(input, options.limits);
        if (!parsed)
        {
            return parsed.error();
        }
        const GltfDocument& document = parsed.value();

        std::uint32_t material_index = 0;
        const AssetError select_error = select_material(document, options.select_variant, material_index);
        if (select_error != AssetError::None)
        {
            return select_error;
        }
        const GltfMaterial& gltf_material = document.materials[material_index];

        GltfMaterialImportResult result{};
        MaterialData& material = result.material;
        material.name = gltf_material.name;
        material.base_color = gltf_material.base_color;
        material.emissive = gltf_material.emissive;
        material.metallic = gltf_material.metallic;
        material.roughness = gltf_material.roughness;
        material.opacity = gltf_material.base_color[3];
        material.illum = 2;
        material.double_sided = gltf_material.double_sided;
        switch (gltf_material.alpha_mode)
        {
        case GltfMaterial::AlphaMode::Opaque:   material.alpha_mode = MaterialAlphaMode::Opaque;  break;
        case GltfMaterial::AlphaMode::Mask:     material.alpha_mode = MaterialAlphaMode::Mask;    break;
        case GltfMaterial::AlphaMode::Blend:    material.alpha_mode = MaterialAlphaMode::Blend;   break;
        default:                                                                                  break;
        }

        AssetError error = append_texture_ref(document, source, options.limits,
                                              gltf_material.base_color_texture, MaterialTextureSlot::Diffuse,
                                              material, result.report);
        if (error != AssetError::None)
        {
            return error;
        }
        error = append_texture_ref(document, source, options.limits,
                                   gltf_material.emissive_texture, MaterialTextureSlot::Emissive,
                                   material, result.report);
        if (error != AssetError::None)
        {
            return error;
        }
        error = append_texture_ref(document, source, options.limits,
                                   gltf_material.normal_texture, MaterialTextureSlot::Normal,
                                   material, result.report);
        if (error != AssetError::None)
        {
            return error;
        }
        if (gltf_material.has_metallic_roughness_texture)
        {
            ++result.report.unmapped_textures;
        }
        if (gltf_material.has_occlusion_texture)
        {
            ++result.report.unmapped_textures;
        }

        const Result<void> validated = validate_material_data(material);
        if (!validated)
        {
            return validated.error();
        }
        result.report.meshes_total = static_cast<std::uint32_t>(document.meshes.size());
        return result;
    }
} // namespace ID::Asset::Detail
