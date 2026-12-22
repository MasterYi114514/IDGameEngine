#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Types/Material.hpp"
#include "Import/Mesh/MaterialData.hpp"
#include "Types/Mesh/CanonicalBlock.hpp"

/**
 *  IDAsset 内部：Material 的规范 CPU 块与磁盘 Schema v1 的校验、编码、解码与视图构造
 *  （不进公开 include 路径）。
 *
 *  - 磁盘 Schema v1 是小端固定字段块：128 字节头（含全部标量字段）、48 字节纹理记录与
 *    16 字节对齐的节，逐字段搬运且不写 C++ padding；解码拒绝非零填充与非规范偏移；
 *  - 规范字符串池 = 纹理路径字节池（`MaterialData::string_pool`）+ 材质名；纹理引用与材质名的
 *    偏移相对池首，因此纹理路径偏移语义不变；
 *  - CPU 规范块用本机表示的私有头加真实构造的 `MaterialTextureRef` 对象与字符池，由
 *    `build_material_view` 做 O(1) 头部与布局校验；
 *  - 校验覆盖：标量有限、`illum` 0..10、透明模式与纹理槽枚举合法、路径 `-o/-s/-bm` 有限、
 *    名称与路径范围不越界且为合法 UTF-8。
 */

namespace ID::Asset::Detail
{
    inline constexpr std::uint32_t  kMaterialPayloadSchemaVersion   = 1;
    inline constexpr std::size_t    kMaterialPayloadHeaderBytes     = 128;
    inline constexpr std::size_t    kMaterialTextureRecordBytes     = 48;

    /**
     *  Material 载荷的配额上限；任一计数或块字节数超过上限返回 `OutOfBudget`。
     */
    struct MaterialPayloadLimits
    {
        std::uint32_t   max_textures        = 4'096;
        std::uint32_t   max_pool_bytes      = 1u << 20;
        std::uint64_t   max_total_bytes     = 64ull << 20;
    };

    /**
     *  @brief 校验 Material 中间数据的全部不变量
     */
    Result<void> validate_material_data(const MaterialData& data, const MaterialPayloadLimits& limits = {}) noexcept;

    /**
     *  @brief 把 Material 中间数据编码为磁盘 Schema v1 字节块（小端、确定性唯一编码）
     */
    Result<std::vector<std::byte>> encode_material_payload(const MaterialData& data,
                                                           const MaterialPayloadLimits& limits = {});

    /**
     *  @brief 解码并完整校验磁盘 Schema v1 字节块
     */
    Result<MaterialData> decode_material_payload(std::span<const std::byte> bytes,
                                                 const MaterialPayloadLimits& limits = {});

    /**
     *  @brief 由中间数据构建 CPU 规范块（块内按真实对象寿命构造纹理引用数组）
     */
    Result<CanonicalBlock> build_material_block(const MaterialData& data,
                                                const MaterialPayloadLimits& limits = {}) noexcept;

    /**
     *  @brief 把 CPU 规范块解包回 owned 中间数据（写出时转换成磁盘 Schema 用）
     *  @return 成功返回与块内容一致的中间数据；块头/布局/内容非法返回 `InvalidData`
     */
    Result<MaterialData> unpack_material_block(const void* data, std::size_t size);

    /**
     *  @brief `ID::Asset::make_material_view` 的实现（定义在 MaterialPayload.cpp）
     */
    MaterialView build_material_view(const void* data, std::size_t size) noexcept;
} // namespace ID::Asset::Detail
