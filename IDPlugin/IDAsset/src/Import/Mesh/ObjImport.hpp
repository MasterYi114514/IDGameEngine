#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "IDAsset/Core/AssetResult.hpp"
#include "Import/Mesh/ImportCommon.hpp"
#include "Import/Mesh/MaterialData.hpp"
#include "Import/Mesh/ModelData.hpp"
#include "Types/Mesh/MeshData.hpp"

/**
 *  IDAsset 内部：OBJ（含 MTL 关联）导入入口（不进公开 include 路径）。
 *
 *  - 支持 `v`（可选 `w`=1 与 6 值顶点颜色）、`vt`、`vn`、`f`（独立索引、负索引、`v` / `v/vt` /
 *    `v//vn` / `v/vt/vn`）、`o`、`g`、`s`、`usemtl`、`mtllib`；其余已知但非三角网格语句计入
 *    `ImportReport::ignored_statements`，未知语句以 `InvalidData` 拒绝；
 *  - 顶点按完整属性组合（位置、UV、法线、平滑组；平面着色生成法线时再加面序号）重建，不按位置去重；
 *    多边形先验证凸性再扇形三角化，凹面做平面性/自交检查后耳切，非平面凹面显式 `UnsupportedOperation`；
 *  - `load<Mesh>` 对应的多对象必须显式选择（`Select`）或合并（`MergeAll`），默认 `RequireSingle`；
 *    `import_obj_model` 保留对象为节点与网格/材质绑定，不丢弃任何对象；
 *  - 材质槽按首次使用顺序建立，`mtllib` 经 `MeshExternalReader` 相对源文件目录读取并通过 `import_mtl`
 *    解析；缺失外链与缺失材质定义按 `missing_material_policy` 失败或计数；
 *  - 默认属性缺失语义：全部角点缺 UV/法线 → 对应属性流为空；同一网格内部分角点有、部分缺时，
 *    UV 缺混合以 `UnsupportedOperation` 拒绝；法线混合仅在 `generate_missing_normals = true` 时
 *    按平滑组（`s off` 为平面着色）补齐，否则 `UnsupportedOperation` 拒绝；
 *  - 文本限制：`#` 到行尾为注释（含 `#` 的文件名不支持）；`\` 续行以空格拼接；`o`/`g`/`usemtl`
 *    的键为整行剩余文本；`mtllib` 多个文件名按空白分隔（含空格的文件名不支持）；`s` 只接受 `off`
 *    或非负整数；UTF-8 BOM 只跳过首部一个。
 */

namespace ID::Asset::Detail
{
    struct ObjImportOptions
    {
        MeshImportLimits        limits{};
        float                   unit_scale              = 1.0f;                            // 显式尺度；不推断单位
        ObjObjectPolicy         object_policy           = ObjObjectPolicy::RequireSingle;   // 多对象处理策略
        std::string_view        select_key{};                                               // Select 策略的目标键
        bool                    generate_missing_normals = false;                           // 缺失法线按平滑组生成
        DegeneratePolicy        degenerate_policy       = DegeneratePolicy::Reject;
        MissingDependencyPolicy missing_material_policy = MissingDependencyPolicy::Error;
    };

    struct ObjModelImportOptions
    {
        MeshImportLimits        limits{};
        float                   unit_scale              = 1.0f;
        bool                    generate_missing_normals = false;
        DegeneratePolicy        degenerate_policy       = DegeneratePolicy::Reject;
        MissingDependencyPolicy missing_material_policy = MissingDependencyPolicy::Error;
    };

    struct ObjMeshImportResult
    {
        MeshData                    mesh{};
        std::vector<MaterialData>   materials{};        // `mtllib` 解析到的材质定义（按库与声明顺序）
        ImportReport                report{};
    };

    struct ObjModelImportResult
    {
        ModelData                   model{};
        std::vector<MeshData>       meshes{};           // 与 `model.nodes` 一一对应且同序
        std::vector<MaterialData>   materials{};
        ImportReport                report{};
    };

    /**
     *  @brief 解析 OBJ 并产出单个 Mesh canonical 中间数据（多对象按 `object_policy` 显式处理）
     *  @param bytes 源字节；必须是合法 UTF-8
     *  @param source_relative_path OBJ 文件相对路径（解析 `mtllib` 相对引用；内存输入可空）
     *  @param external 外部依赖读取回调；缺失且策略为 `Error` 时按 `MissingDependency` 失败
     *  @param options 尺度、多对象、法线生成、退化、缺失依赖策略与配额
     *  @return 成功返回 Mesh、材质定义与诊断计数；失败：`InvalidData`（语法、越界索引、非有限值、
     *          多对象未显式处理、路径策略、退化面按 Reject）、`UnsupportedOperation`（几何/属性
     *          组合超出默认布局或三角化能力）、`MissingDependency`（缺失 mtllib 或材质定义按 Error）、
     *          `OutOfBudget`（配额）
     */
    Result<ObjMeshImportResult> import_obj_mesh(std::span<const std::byte> bytes,
                                                std::string_view source_relative_path,
                                                const MeshExternalReader& external,
                                                const ObjImportOptions& options = {});

    /**
     *  @brief 解析 OBJ 并产出 Model canonical 中间数据（每个有面对象对应一个节点与一个 Mesh）
     *  @param bytes 源字节；必须是合法 UTF-8
     *  @param source_relative_path OBJ 文件相对路径（解析 `mtllib` 相对引用；内存输入可空）
     *  @param external 外部依赖读取回调
     *  @param options 尺度、法线生成、退化、缺失依赖策略与配额
     *  @return 成功返回 Model、按节点顺序排列的 Mesh 数组、材质定义与诊断计数；失败同
     *          `import_obj_mesh`；有面对象键重复时以 `InvalidData` 拒绝（无法形成唯一稳定子项键）
     */
    Result<ObjModelImportResult> import_obj_model(std::span<const std::byte> bytes,
                                                  std::string_view source_relative_path,
                                                  const MeshExternalReader& external,
                                                  const ObjModelImportOptions& options = {});
} // namespace ID::Asset::Detail
