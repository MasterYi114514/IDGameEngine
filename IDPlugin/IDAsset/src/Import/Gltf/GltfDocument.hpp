#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "Import/Gltf/GltfCommon.hpp"

/**
 *  IDAsset 内部：glTF 2.0 / GLB 文档解析与结构校验（不进公开 include 路径）。
 *
 *  - 容器形态由输入内容判定：以 `glTF` 魔数开头按 GLB 解析（版本 2、长度一致、JSON chunk 必须
 *    是首个且唯一、BIN chunk 至多一个且紧跟 JSON、未知 chunk 类型按规范忽略），否则按 JSON 文本解析；
 *    两者都只去掉恰好一个首部 UTF-8 BOM；
 *  - JSON DOM 由 `IDJson` 解析（本组件不造第二套 JSON 解析器），不保留 DOM 指针：全部字段复制进
 *    本文件的强类型文档结构，DOM 在解析结束时析构；
 *  - `asset.version` 只接受 `2.0`，更小或更大的版本返回 `UnsupportedVersion`；`extensionsRequired`
 *    当前支持集合为空，任何必需扩展都返回 `UnsupportedOperation`（`extensionsUsed` 中的可选扩展忽略）；
 *  - 结构校验覆盖：全部数组长度配额、索引越界、bufferView 范围、accessor/sparse 取值范围与
 *    `byteStride` 基本约束、节点父子单亲、纹理/材质/图像引用；按语义是否可表示（如拓扑、属性流、
 *    TEXCOORD 集合）的判断留在各导入器，避免未使用的数据阻断其它类型的加载。
 */

namespace ID::Asset::Detail
{
    struct GltfSparseAccessor
    {
        bool            present                     = false;
        std::uint32_t   count                       = 0;
        std::uint32_t   indices_buffer_view         = kGltfNoIndex;
        std::uint64_t   indices_byte_offset         = 0;
        GltfComponentType indices_component_type    = GltfComponentType::UnsignedByte;
        std::uint32_t   values_buffer_view          = kGltfNoIndex;
        std::uint64_t   values_byte_offset          = 0;
    };

    struct GltfAccessor
    {
        bool                has_buffer_view = false;
        std::uint32_t       buffer_view     = kGltfNoIndex;
        std::uint64_t       byte_offset     = 0;
        GltfComponentType   component_type  = GltfComponentType::Float;
        bool                normalized      = false;
        std::uint32_t       count           = 0;
        GltfAccessorType    type            = GltfAccessorType::Scalar;
        GltfSparseAccessor  sparse{};
    };

    struct GltfBufferView
    {
        std::uint32_t   buffer          = kGltfNoIndex;
        std::uint64_t   byte_offset     = 0;
        std::uint64_t   byte_length     = 0;
        bool            has_byte_stride = false;
        std::uint32_t   byte_stride     = 0;
    };

    struct GltfBuffer
    {
        bool            has_uri     = false;
        std::string     uri{};
        std::uint64_t   byte_length = 0;
    };

    struct GltfAttribute
    {
        std::string     name{};
        std::uint32_t   accessor = kGltfNoIndex;
    };

    struct GltfPrimitive
    {
        std::vector<GltfAttribute>  attributes{};
        std::uint32_t               indices     = kGltfNoIndex;
        std::uint32_t               material    = kGltfNoIndex;
        std::uint32_t               mode        = 4;            // 4 = TRIANGLES（规范默认值）
    };

    struct GltfMesh
    {
        std::string                 name{};
        std::vector<GltfPrimitive>  primitives{};
    };

    struct GltfNode
    {
        std::string                 name{};
        std::vector<std::uint32_t>  children{};
        std::uint32_t               mesh        = kGltfNoIndex;
        bool                        has_matrix  = false;
        std::array<float, 16>       matrix{};
        bool                        has_trs     = false;
        std::array<float, 3>        translation{ 0.0f, 0.0f, 0.0f };
        std::array<float, 4>        rotation{ 0.0f, 0.0f, 0.0f, 1.0f };      // glTF 四元数 XYZW
        std::array<float, 3>        scale{ 1.0f, 1.0f, 1.0f };
    };

    struct GltfTextureInfo
    {
        bool            present     = false;
        std::uint32_t   index       = kGltfNoIndex;
        std::uint32_t   tex_coord   = 0;
    };

    struct GltfMaterial
    {
        enum class AlphaMode : std::uint8_t
        {
            Opaque  = 0,
            Mask    = 1,
            Blend   = 2,
        };

        std::string                 name{};
        std::array<float, 4>        base_color{ 1.0f, 1.0f, 1.0f, 1.0f };
        float                       metallic    = 1.0f;
        float                       roughness   = 1.0f;
        std::array<float, 3>        emissive{ 0.0f, 0.0f, 0.0f };
        GltfTextureInfo             base_color_texture{};
        GltfTextureInfo             emissive_texture{};
        GltfTextureInfo             normal_texture{};
        bool                        has_occlusion_texture          = false;
        bool                        has_metallic_roughness_texture = false;
        AlphaMode                   alpha_mode  = AlphaMode::Opaque;
        bool                        double_sided = false;
    };

    struct GltfTexture
    {
        std::uint32_t   source = kGltfNoIndex;      // images 下标；缺省表示无图像来源
    };

    struct GltfImage
    {
        bool            has_uri     = false;
        std::string     uri{};
        std::uint32_t   buffer_view = kGltfNoIndex;
    };

    /**
     *  解析后的 glTF 文档（owned 容器 + 指向输入缓冲的 GLB BIN chunk 视图）。
     *  @note `glb_bin` 只在输入缓冲存活期间有效；导入调用内输入由调用方持有
     */
    struct GltfDocument
    {
        std::vector<GltfBuffer>         buffers{};
        std::vector<GltfBufferView>     buffer_views{};
        std::vector<GltfAccessor>       accessors{};
        std::vector<GltfMesh>           meshes{};
        std::vector<GltfNode>           nodes{};
        std::vector<GltfMaterial>       materials{};
        std::vector<GltfTexture>        textures{};
        std::vector<GltfImage>          images{};
        bool                            has_glb_bin = false;
        ByteView                        glb_bin{};
    };

    /**
     *  @brief 解析 glTF 2.0 JSON 或 GLB 容器为强类型文档并做结构校验
     *  @param input 完整文件字节（JSON 文本或 GLB）
     *  @param limits 配额（源字节、JSON 字节、数组长度与命名长度）
     *  @return 成功返回文档；JSON/容器结构非法 `InvalidData`；版本不支持 `UnsupportedVersion`；
     *          `extensionsRequired` 含不支持扩展 `UnsupportedOperation`；超配额 `OutOfBudget`
     */
    Result<GltfDocument> parse_gltf_document(ByteView input, const GltfImportLimits& limits);
} // namespace ID::Asset::Detail
