#pragma once

#include <span>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Types/Mesh.hpp"
#include "Types/Mesh/MeshData.hpp"

/**
 *  IDAsset 内部：Mesh canonical 中间数据的不变量校验与 AABB 计算（不进公开 include 路径）。
 *
 *  校验覆盖：属性流长度与整体缺失语义、索引流互斥与规范宽度、索引范围、子网格完整覆盖、
 *  材质槽名范围与 UTF-8、全部浮点有限、AABB 有限且与 positions 精确一致。
 */

namespace ID::Asset::Detail
{
    /**
     *  @brief 按 positions 顺序求局部 AABB
     *  @param positions f32x3 顶点位置流；长度必须是 3 的倍数
     *  @return 顶点数为 0 时返回全 0；否则返回逐分量精确极值
     */
    MeshBounds compute_mesh_bounds(std::span<const float> positions) noexcept;

    /**
     *  @brief 校验 Mesh canonical 中间数据的全部不变量
     *  @param data 待校验数据
     *  @return 通过返回成功；失败返回 `InvalidData`，诊断文本写入线程本地 `last_error()`
     */
    Result<void> validate_mesh_data(const MeshData& data) noexcept;
} // namespace ID::Asset::Detail
