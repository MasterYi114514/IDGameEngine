#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetResult.hpp"

/**
 *  IDAsset 内部：OBJ 多边形面的三角化（不进公开 include 路径）。
 *
 *  - 凸面先用 Newell 法向与逐角叉积验证（全部非负），通过后以扇形三角化（仅用于已验证的凸面）；
 *  - 凹面要求平面（相对平面度容差 `1e-5 × 包围直径`）、简单（无自交或重合边）后投影到 2D 做耳切；
 *    非平面凹面以 `UnsupportedOperation` 显式拒绝，自交/退化/无法耳切以 `InvalidData` 拒绝；
 *  - 输出三角形角点下标保持输入多边形的绕序；共线/重复角点（同向）在三角化前合并并计数，
 *    折返角点（反向共线）以 `InvalidData` 拒绝。
 */

namespace ID::Asset::Detail
{
    struct PolygonTriangulation
    {
        bool                        is_degenerate       = false;    // 零面积/全部共线：由调用方按退化策略处理
        bool                        is_concave          = false;    // true 表示走了凹面耳切路径
        std::uint32_t               collinear_dropped   = 0;        // 合并掉的共线/重复角点数
        std::vector<std::uint32_t>  corner_indices;                 // 每 3 个一组，指向输入角点下标
    };

    /**
     *  @brief 三角化一个面多边形
     *  @param corners_xyz 角点位置流（f32x3），长度必须是 3 的倍数且角点数 >= 3
     *  @param corner_count 角点数
     *  @return 成功返回三角化结果（含零面标志）；失败：`InvalidData`（折返、自交、无法耳切、
     *          角点数非法），`UnsupportedOperation`（凹且非平面）
     */
    Result<PolygonTriangulation> triangulate_polygon(std::span<const float> corners_xyz, std::uint32_t corner_count);
} // namespace ID::Asset::Detail
