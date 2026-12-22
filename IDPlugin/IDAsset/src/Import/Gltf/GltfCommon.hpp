#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "Core/Core.hpp"

/**
 *  IDAsset 内部：glTF 2.0 / GLB 导入的公共配额、报告、字节解码与 URI 工具（不进公开 include 路径）。
 *
 *  - 全部配额在分配前检查（数组长度、顶点/索引数、名称池与全部解码字节累计），超限返回 `OutOfBudget`；
 *  - 字节一律按小端显式解码，不做未对齐的整块读取，不依赖主机端序；
 *  - 本组件的导入入口只用返回值与 `AssetError` 表达失败；容器扩容失败（`std::bad_alloc`）由
 *    `GltfBuiltins` 的 codec 回调边界隔离并转换为 `OutOfBudget`，不跨 `noexcept` 回调外泄。
 */

namespace ID::Asset::Detail
{
    // 缺失下标哨兵（glTF 可选索引字段的统一取值）
    inline constexpr std::uint32_t kGltfNoIndex = 0xFFFF'FFFFu;

    /**
     *  glTF accessor.componentType 编码（取值由 glTF 2.0 规范固定）。
     */
    enum class GltfComponentType : std::uint32_t
    {
        Byte            = 5120,
        UnsignedByte    = 5121,
        Short           = 5122,
        UnsignedShort   = 5123,
        UnsignedInt     = 5125,
        Float           = 5126,
    };

    /**
     *  glTF accessor.type 的语义类别（`Count` 是哨兵，不是合法类型）。
     */
    enum class GltfAccessorType : std::uint8_t
    {
        Scalar  = 0,
        Vec2    = 1,
        Vec3    = 2,
        Vec4    = 3,
        Mat2    = 4,
        Mat3    = 5,
        Mat4    = 6,

        Count   = 7,
    };

    ID_FORCEINLINE constexpr std::uint32_t gltf_component_size(GltfComponentType type) noexcept
    {
        switch (type)
        {
        case GltfComponentType::Byte:
        case GltfComponentType::UnsignedByte:   return 1;
        case GltfComponentType::Short:
        case GltfComponentType::UnsignedShort:  return 2;
        case GltfComponentType::UnsignedInt:
        case GltfComponentType::Float:          return 4;
        default:                                return 0;
        }
    }

    ID_FORCEINLINE constexpr std::uint32_t gltf_accessor_components(GltfAccessorType type) noexcept
    {
        switch (type)
        {
        case GltfAccessorType::Scalar:  return 1;
        case GltfAccessorType::Vec2:    return 2;
        case GltfAccessorType::Vec3:    return 3;
        case GltfAccessorType::Vec4:    return 4;
        case GltfAccessorType::Mat2:    return 4;
        case GltfAccessorType::Mat3:    return 9;
        case GltfAccessorType::Mat4:    return 16;
        default:                        return 0;
        }
    }

    /**
     *  导入配额：任一计数或字节数超过上限返回 `OutOfBudget`；检查先于对应分配。
     */
    struct GltfImportLimits
    {
        std::uint64_t   max_source_bytes            = 256ull << 20;     // 输入（.gltf JSON 或 .glb）总字节
        std::uint64_t   max_json_bytes              = 64ull << 20;      // JSON 文本字节（GLB JSON chunk 或明文）
        std::uint64_t   max_total_decoded_bytes     = 256ull << 20;     // 全部 buffer 解码/外链读取累计字节
        std::uint64_t   max_external_file_bytes     = 128ull << 20;     // 单个外链 buffer 文件字节
        std::uint32_t   max_buffers                 = 4'096;
        std::uint32_t   max_buffer_views            = 16'384;
        std::uint32_t   max_accessors               = 16'384;
        std::uint32_t   max_meshes                  = 4'096;
        std::uint32_t   max_primitives              = 16'384;
        std::uint32_t   max_attributes              = 32;               // 单个 primitive 的属性数
        std::uint32_t   max_nodes                   = 1'048'576;
        std::uint32_t   max_materials               = 4'096;
        std::uint32_t   max_textures                = 4'096;
        std::uint32_t   max_images                  = 4'096;
        std::uint32_t   max_vertices                = 4'000'000;
        std::uint32_t   max_indices                 = 24'000'000;
        std::uint32_t   max_submeshes               = 65'535;
        std::uint32_t   max_material_slots          = 4'096;
        std::uint32_t   max_bindings                = 4'194'304;
        std::uint32_t   max_name_bytes              = 1u << 20;         // 名称/材质绑定字符串池字节
        std::uint32_t   max_uri_bytes               = 4'096;            // 单个 uri 字符串字节
    };

    /**
     *  导入诊断计数：全部字段为 0 表示没有发生对应情况。
     */
    struct GltfImportReport
    {
        std::uint32_t   meshes_total                = 0;    // 文档声明的网格数
        std::uint32_t   primitives_imported         = 0;    // 实际导入的图元数
        std::uint32_t   ignored_custom_attributes   = 0;    // 按规范忽略的 `_` 前缀应用自定义属性数
        std::uint32_t   glb_bin_buffers             = 0;    // 来自 GLB BIN chunk 的 buffer 数
        std::uint32_t   data_uri_buffers            = 0;    // 来自 data URI 的 buffer 数
        std::uint32_t   external_buffers            = 0;    // 经挂载根读取的外链 buffer 数
        std::uint32_t   skipped_embedded_textures   = 0;    // 因内嵌（data URI / bufferView）无路径而未写入的纹理引用数
        std::uint32_t   unmapped_textures           = 0;    // Material 视图无对应槽位而未表示的纹理引用数
        std::uint32_t   node_count                  = 0;    // 模型节点数
    };

    // ---- 小端字节解码（调用方保证 src 指向的元素字节数足够） ----

    ID_FORCEINLINE std::uint8_t gltf_load_u8(const std::byte* source) noexcept
    {
        return std::to_integer<std::uint8_t>(source[0]);
    }

    ID_FORCEINLINE std::uint16_t gltf_load_u16_le(const std::byte* source) noexcept
    {
        const std::uint32_t low = std::to_integer<std::uint8_t>(source[0]);
        const std::uint32_t high = std::to_integer<std::uint8_t>(source[1]);
        return static_cast<std::uint16_t>(low | (high << 8));
    }

    ID_FORCEINLINE std::uint32_t gltf_load_u32_le(const std::byte* source) noexcept
    {
        const std::uint32_t b0 = std::to_integer<std::uint8_t>(source[0]);
        const std::uint32_t b1 = std::to_integer<std::uint8_t>(source[1]);
        const std::uint32_t b2 = std::to_integer<std::uint8_t>(source[2]);
        const std::uint32_t b3 = std::to_integer<std::uint8_t>(source[3]);
        return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
    }

    ID_FORCEINLINE float gltf_load_f32_le(const std::byte* source) noexcept
    {
        return std::bit_cast<float>(gltf_load_u32_le(source));
    }

    // ---- 受检 64 位算术 ----

    ID_FORCEINLINE constexpr bool gltf_checked_add(std::uint64_t left, std::uint64_t right,
                                                   std::uint64_t& out) noexcept
    {
        if (left > static_cast<std::uint64_t>(-1) - right)
        {
            return false;
        }
        out = left + right;
        return true;
    }

    ID_FORCEINLINE constexpr bool gltf_checked_mul(std::uint64_t left, std::uint64_t right,
                                                   std::uint64_t& out) noexcept
    {
        if (right != 0 && left > static_cast<std::uint64_t>(-1) / right)
        {
            return false;
        }
        out = left * right;
        return true;
    }

    // ---- URI 与 data URI 工具 ----

    /**
     *  @brief 百分号解码 URI 引用（`%XX` → 字节）
     *  @param uri 原始 URI 字符串（不含 scheme 前缀检查）
     *  @param out 解码结果（按字节写入，覆盖原内容）
     *  @return 全部 `%` 后都有两位十六进制数字时返回 true；否则返回 false（不写越界）
     */
    bool percent_decode_uri(std::string_view uri, std::string& out);

    /**
     *  @brief 解码 `data:...;base64,...` 形式的 data URI
     *  @param uri 完整 data URI 字符串
     *  @param max_decoded_bytes 解码字节上限；超出时不分配并返回 `OutOfBudget`
     *  @param out 解码结果（覆盖原内容）
     *  @return 成功 `None`；非 data URI、缺少 `;base64`、非 4 字节对齐或非法字符返回 `InvalidData`；
     *          解码字节数超过上限返回 `OutOfBudget`
     */
    AssetError decode_base64_data_uri(std::string_view uri, std::uint64_t max_decoded_bytes,
                                      std::vector<std::byte>& out);
} // namespace ID::Asset::Detail
