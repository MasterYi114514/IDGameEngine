#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "IDAsset/Core/AssetResult.hpp"
#include "Import/Mesh/ImportCommon.hpp"
#include "Types/Mesh/MeshData.hpp"

/**
 *  IDAsset 内部：STL（ASCII / 二进制）解析入口（不进公开 include 路径）。
 *
 *  - 不按首字节 `solid` 判定：二进制候选先做 `size >= 84` 与受检长度 `84 + 50 × triangle_count == size`，
 *    ASCII 候选做完整语法状态机（`solid` / `facet normal` / `outer loop` / 3 个 `vertex` / `endloop` /
 *    `endfacet` / `endsolid`，允许多个 solid 块）；`Auto` 下两者同时成立返回 `AmbiguousFormat`，
 *    由调用方显式指定 `StlFormat::Ascii` 或 `StlFormat::Binary`；
 *  - 校验全部坐标与法线有限、三角数配额与文件长度，不推断单位（`unit_scale` 显式，默认 1.0）、
 *    UV 与材质（STL 无 UV/材质，输出无这些属性流与材质槽）；
 *  - 默认不焊接（每个三角三个独立顶点），`ExactPosition` 按位置与法线精确位模式合并；
 *    法线默认取文件值（只做有限校验、不归一化），可显式按绕序重算；
 *  - 退化（零面积）三角按 `degenerate_policy` 报错或跳过并计数；二进制每三角的 attribute byte count
 *    只计入诊断，不解释为颜色；
 *  - ASCII 语法是行式且关键字大小写敏感（只接受小写 `solid` / `facet normal` / `outer loop` /
 *    `vertex` / `endloop` / `endfacet` / `endsolid`；`solid` 与 `endsolid` 后的名称不参与比较），
 *    不支持把多条关键字写在同一行；二进制头 80 字节不解释、attribute 字段不保留。
 */

namespace ID::Asset::Detail
{
    struct StlImportOptions
    {
        MeshImportLimits    limits{};
        StlFormat           format              = StlFormat::Auto;
        StlNormalSource     normal_source       = StlNormalSource::File;
        StlWeldMode         weld                = StlWeldMode::None;
        float               unit_scale          = 1.0f;
        DegeneratePolicy    degenerate_policy   = DegeneratePolicy::Reject;
    };

    struct StlImportResult
    {
        MeshData        mesh{};
        StlFormat       detected_format = StlFormat::Auto;
        ImportReport    report{};
    };

    /**
     *  @brief 解析 STL 字节并产出 Mesh canonical 中间数据
     *  @param bytes 源字节（二进制 STL 不要求文本编码；ASCII STL 必须是合法 UTF-8）
     *  @param options 格式选择、法线、尺度、焊接、退化策略与配额
     *  @return 成功返回 MeshData、实际识别格式与诊断计数；失败：`InvalidData`（语法、长度不符、
     *          非有限值、非法数值、退化面按 Reject、非法尺度）、`AmbiguousFormat`（Auto 下两种格式
     *          同时成立）、`OutOfBudget`（配额）、`UnsupportedOperation`（未知选项）
     */
    Result<StlImportResult> import_stl(std::span<const std::byte> bytes, const StlImportOptions& options = {});
} // namespace ID::Asset::Detail
