#pragma once

#include <cstdint>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "Import/Gltf/GltfCommon.hpp"

namespace ID::Asset::Detail
{
    struct GltfDocument;
    class GltfBufferStore;

    /**
     *  glTF 顶点属性语义：决定可接受的 accessor 类型/编码与输出分量数。
     *  `Count` 是哨兵，不是合法语义。
     */
    enum class GltfVertexSemantic : std::uint8_t
    {
        Position    = 0,    // VEC3 FLOAT → f32x3
        Normal      = 1,    // VEC3 FLOAT → f32x3
        Tangent     = 2,    // VEC4 FLOAT → f32x4
        TexCoord    = 3,    // VEC2 FLOAT 或归一化 U8/U16 → f32x2
        Color       = 4,    // VEC3/VEC4 FLOAT 或归一化 U8/U16 → f32x4（VEC3 的 alpha 取 1）

        Count       = 5,
    };

    /**
     *  @brief 读取 accessor 为浮点顶点流并追加到 out 末尾
     *  @param document 已校验的 glTF 文档
     *  @param buffers buffer 解析缓存
     *  @param accessor_index accessor 下标
     *  @param semantic 顶点语义（校验类型/编码并决定输出分量数）
     *  @param limits 配额（`max_vertices`：count 上限先于分配检查）
     *  @param out 输出流；成功时在末尾追加 `count × 分量数` 个 float
     *  @return 成功 `None`；类型/编码/字节范围/稀疏索引非法 `InvalidData`；超配额 `OutOfBudget`；
     *          buffer 外链缺失 `MissingDependency`
     *  @note 支持 `bufferView` 的 byteOffset/byteStride、缺省 `bufferView`（零初始化）与 sparse 覆盖；
     *        稀疏索引必须严格递增且在 `[0, count)` 内
     */
    AssetError read_gltf_vertex_stream(const GltfDocument& document, GltfBufferStore& buffers,
                                       std::uint32_t accessor_index, GltfVertexSemantic semantic,
                                       const GltfImportLimits& limits, std::vector<float>& out);

    /**
     *  @brief 读取索引 accessor 并追加到 out 末尾（`UNSIGNED_BYTE/SHORT/INT` SCALAR，支持稀疏）
     *  @param document 已校验的 glTF 文档
     *  @param buffers buffer 解析缓存
     *  @param accessor_index accessor 下标
     *  @param limits 配额（`max_indices`：count 上限先于分配检查）
     *  @param out 输出流；成功时在末尾追加 `count` 个 u32
     *  @return 成功 `None`；类型/编码/字节范围/稀疏索引非法 `InvalidData`；超配额 `OutOfBudget`；
     *          buffer 外链缺失 `MissingDependency`
     */
    AssetError read_gltf_index_stream(const GltfDocument& document, GltfBufferStore& buffers,
                                      std::uint32_t accessor_index, const GltfImportLimits& limits,
                                      std::vector<std::uint32_t>& out);
} // namespace ID::Asset::Detail
