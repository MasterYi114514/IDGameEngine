#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "Types/Mesh/CanonicalBlock.hpp"
#include "Types/Mesh/MeshData.hpp"

/**
 *  IDAsset 内部：Mesh canonical 数据块（Schema v1）的编码与解码（不进公开 include 路径）。
 *
 *  块布局（固定 128 字节小端头 + 固定顺序的 16 字节对齐节，节间零填充）：
 *
 *    头偏移  大小  字段
 *      0      4   magic = "MESH"
 *      4      2   schema_version = 1
 *      6      2   header_bytes = 128
 *      8      4   flags：bit0 有法线、bit1 有切线、bit2 有 UV、bit3 有颜色、bit4 索引为 u32
 *     12      4   vertex_count
 *     16      4   index_count
 *     20      4   submesh_count
 *     24      4   material_slot_count
 *     28      4   name_pool_bytes
 *     32      4   positions_offset      （f32x3）
 *     36      4   normals_offset        （f32x3；0 表示缺失）
 *     40      4   tangents_offset       （f32x4；0 表示缺失）
 *     44      4   texcoords_offset      （f32x2；0 表示缺失）
 *     48      4   colors_offset         （f32x4 RGBA；0 表示缺失）
 *     52      4   indices_offset        （u16 或 u32；0 表示无索引）
 *     56      4   submeshes_offset      （每项 16 字节：first_index/index_count/material_slot/topology，各 u32）
 *     60      4   material_slots_offset （每项 8 字节：name_offset/name_length，各 u32）
 *     64      4   name_pool_offset      （UTF-8 字节）
 *     68      4   total_bytes
 *     72     12   bounds_min（f32 x3）
 *     84     12   bounds_max（f32 x3）
 *     96     32   reserved（写入全 0；读取要求全 0）
 *
 *  - 节顺序固定为 positions、normals、tangents、texcoords、colors、indices、submeshes、
 *    material_slots、name_pool；每个存在的节起点 16 字节对齐，缺失（计数为 0）时偏移写 0；
 *    `total_bytes` 等于最后一个存在节的末尾（无尾部填充）。解码要求偏移与计数精确等于该规范布局，
 *    因此同一 Mesh 只有唯一字节编码；
 *  - 解码对全部计数做 64 位溢出检查后应用 `MeshPayloadLimits` 配额，并调用 `validate_mesh_data`
 *    检查索引范围、规范索引宽度、子网格覆盖、材质名范围与 UTF-8、浮点有限与 AABB 一致性；
 *  - 读写只按小端字节序逐字段搬运，不做结构体内存转储，不依赖主机端序与对齐。
 */

namespace ID::Asset::Detail
{
    inline constexpr std::uint32_t  kMeshPayloadSchemaVersion   = 1;
    inline constexpr std::size_t    kMeshPayloadHeaderBytes     = 128;

    inline constexpr std::uint32_t  kMeshPayloadFlagHasNormals  = 1u << 0;
    inline constexpr std::uint32_t  kMeshPayloadFlagHasTangents = 1u << 1;
    inline constexpr std::uint32_t  kMeshPayloadFlagHasTexcoords = 1u << 2;
    inline constexpr std::uint32_t  kMeshPayloadFlagHasColors   = 1u << 3;
    inline constexpr std::uint32_t  kMeshPayloadFlagIndexIsU32  = 1u << 4;
    inline constexpr std::uint32_t  kMeshPayloadKnownFlagsMask  = 0x1Fu;

    /**
     *  解码与编码的配额上限；任一计数或块字节数超过上限返回 `OutOfBudget`。
     */
    struct MeshPayloadLimits
    {
        std::uint32_t   max_vertices           = 4'000'000;
        std::uint32_t   max_indices            = 24'000'000;
        std::uint32_t   max_submeshes          = 65'535;
        std::uint32_t   max_material_slots     = 4'096;
        std::uint32_t   max_name_pool_bytes    = 1u << 20;
        std::uint64_t   max_total_bytes        = 512ull << 20;
    };

    /**
     *  @brief 把 Mesh canonical 中间数据编码为规范数据块
     *  @param data 已构造的中间数据；编码前先按 `validate_mesh_data` 校验
     *  @param limits 配额上限
     *  @return 成功返回规范字节块（确定性的唯一字节序列）；校验失败返回 `InvalidData`，
     *          超出配额返回 `OutOfBudget`
     */
    Result<std::vector<std::byte>> encode_mesh_payload(const MeshData& data,
                                                       const MeshPayloadLimits& limits = {});

    /**
     *  @brief 解码并完整校验规范 Mesh 数据块
     *  @param bytes 待解码字节块
     *  @param limits 配额上限
     *  @return 成功返回 owned canonical 中间数据；头部/布局/内容非法返回 `InvalidData`，
     *          未知 schema 版本返回 `UnsupportedVersion`，超出配额返回 `OutOfBudget`
     */
    Result<MeshData> decode_mesh_payload(std::span<const std::byte> bytes,
                                         const MeshPayloadLimits& limits = {});

    /**
     *  @brief 由中间数据构建 CPU 规范块（与磁盘 Schema v1 同字节布局）
     *  @param data 已构造的中间数据；先按 `validate_mesh_data` 校验并应用配额
     *  @param limits 配额上限
     *  @return 成功返回 16 字节对齐的 owned 块，块内的浮点流、索引流与描述符数组按真实对象寿命
     *          构造（不是文件字节强转）；校验失败返回 `InvalidData`，超配额/分配失败返回 `OutOfBudget`
     *  @note 块的字节布局即 `make_mesh_view` 解释的 CPU 规范块；所有权由调用方经
     *        `AssetBuilder::adopt_payload` 交给库或调用 `destroy_canonical_block` 释放
     */
    Result<CanonicalBlock> build_mesh_block(const MeshData& data, const MeshPayloadLimits& limits = {}) noexcept;

    /**
     *  @brief `ID::Asset::make_mesh_view` 的实现（定义在 MeshCanonical.cpp）
     */
    MeshView build_mesh_view(const void* data, std::size_t size) noexcept;
} // namespace ID::Asset::Detail
