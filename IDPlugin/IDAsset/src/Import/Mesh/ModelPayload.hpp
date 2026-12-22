#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Types/Model.hpp"
#include "Import/Mesh/ModelData.hpp"
#include "Types/Mesh/CanonicalBlock.hpp"

/**
 *  IDAsset 内部：Model 的规范 CPU 块与磁盘 Schema v1 的校验、编码、解码与视图构造
 *  （不进公开 include 路径）。
 *
 *  - 磁盘 Schema v1 是小端固定字段块：64 字节头 + 固定顺序、16 字节对齐的节（92 字节节点记录、
 *    8 字节绑定记录、字符串池字节）；写入逐字段搬运，不做结构体内存转储，解码拒绝非零填充与
 *    非规范偏移，因此同一 Model 只有唯一字节编码；
 *  - CPU 规范块使用本机表示的私有头 + 真实构造的 `ModelNode` / `ModelMaterialBinding` 对象与
 *    字符池；`build_model_view` 只做 O(1) 头部与布局校验；
 *  - 校验覆盖：节点/绑定/池配额、字符串池与各名字段 UTF-8、范围不越界、父索引在界内且无环、
 *    材质绑定段不越界、局部矩阵有限。
 */

namespace ID::Asset::Detail
{
    inline constexpr std::uint32_t  kModelPayloadSchemaVersion  = 1;
    inline constexpr std::size_t    kModelPayloadHeaderBytes    = 64;
    inline constexpr std::size_t    kModelNodeRecordBytes       = 92;     // 7 × u32 + 16 × f32
    inline constexpr std::size_t    kModelBindingRecordBytes    = 8;      // 2 × u32

    /**
     *  Model 载荷的配额上限；任一计数或块字节数超过上限返回 `OutOfBudget`。
     */
    struct ModelPayloadLimits
    {
        std::uint32_t   max_nodes           = 1'048'576;
        std::uint32_t   max_bindings        = 4'194'304;
        std::uint32_t   max_pool_bytes      = 1u << 20;
        std::uint64_t   max_total_bytes     = 512ull << 20;
    };

    /**
     *  @brief 校验 Model 中间数据的全部不变量
     *  @return 通过返回成功；内容非法返回 `InvalidData`，超出配额返回 `OutOfBudget`
     */
    Result<void> validate_model_data(const ModelData& data, const ModelPayloadLimits& limits = {});

    /**
     *  @brief 把 Model 中间数据编码为磁盘 Schema v1 字节块（小端、确定性唯一编码）
     */
    Result<std::vector<std::byte>> encode_model_payload(const ModelData& data,
                                                        const ModelPayloadLimits& limits = {});

    /**
     *  @brief 解码并完整校验磁盘 Schema v1 字节块
     */
    Result<ModelData> decode_model_payload(std::span<const std::byte> bytes,
                                           const ModelPayloadLimits& limits = {});

    /**
     *  @brief 由中间数据构建 CPU 规范块（块内按真实对象寿命构造节点与绑定数组）
     */
    Result<CanonicalBlock> build_model_block(const ModelData& data, const ModelPayloadLimits& limits = {});

    /**
     *  @brief 把 CPU 规范块解包回 owned 中间数据（写出时转换成磁盘 Schema 用）
     *  @return 成功返回与块内容一致的中间数据；块头/布局/内容非法返回 `InvalidData`
     */
    Result<ModelData> unpack_model_block(const void* data, std::size_t size);

    /**
     *  @brief `ID::Asset::make_model_view` 的实现（定义在 ModelPayload.cpp）
     */
    ModelView build_model_view(const void* data, std::size_t size) noexcept;
} // namespace ID::Asset::Detail
