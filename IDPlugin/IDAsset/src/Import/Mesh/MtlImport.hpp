#pragma once

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

#include "IDAsset/Core/AssetResult.hpp"
#include "Import/Mesh/ImportCommon.hpp"
#include "Import/Mesh/MaterialData.hpp"

/**
 *  IDAsset 内部：MTL 材质库解析入口（不进公开 include 路径）。
 *
 *  支持语句：`newmtl`、`Ka`、`Kd`、`Ks`、`Ke`、`Ns`、`d`、`Tr`、`illum`、`Ni`（校验后计入忽略）、
 *  `map_Kd`、`map_Ka`、`map_Ks`、`map_Ke`、`map_d`、`map_Bump`、`bump`。
 *  纹理引用记录相对 MTL 所在目录规范后的路径；`-o`、`-s`、`-clamp`、`-bm` 进入视图，
 *  其余已解析的 map 选项计入 `ImportReport::unsupported_mtl_options`（不静默），
 *  未识别的 `-` 选项以 `UnsupportedOperation` 拒绝；未知语句以 `InvalidData` 拒绝。
 */

namespace ID::Asset::Detail
{
    struct MtlImportOptions
    {
        MeshImportLimits limits{};
    };

    struct MtlImportResult
    {
        std::vector<MaterialData>   materials{};
        ImportReport                report{};
    };

    /**
     *  @brief 解析 MTL 字节
     *  @param bytes 源字节；必须是合法 UTF-8
     *  @param source_relative_path MTL 文件相对路径（用于解析贴图相对引用；内存输入可为空）
     *  @param options 配额与选项
     *  @return 成功返回材质列表与诊断计数；失败：`InvalidData`（UTF-8/语法/数值/路径策略/重名）、
     *          `UnsupportedOperation`（spectral/xyz 颜色、d -halo、未知 map 选项）、`OutOfBudget`（配额）
     */
    Result<MtlImportResult> import_mtl(std::span<const std::byte> bytes, std::string_view source_relative_path,
                                       const MtlImportOptions& options = {});
} // namespace ID::Asset::Detail
