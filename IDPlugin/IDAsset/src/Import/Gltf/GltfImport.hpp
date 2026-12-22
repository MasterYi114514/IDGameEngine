#pragma once

#include <string_view>

#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "Import/Gltf/GltfCommon.hpp"
#include "Import/Mesh/ImportCommon.hpp"
#include "Import/Mesh/MaterialData.hpp"
#include "Import/Mesh/ModelData.hpp"
#include "Types/Mesh/MeshData.hpp"

/**
 *  IDAsset 内部：glTF 2.0 / GLB 源格式导入入口（不进公开 include 路径）。
 *
 *  - glTF/GLB 为只读源格式（`gltf.v2` / `glb.v2`，合并网格为 `gltf-merge.v2` / `glb-merge.v2`），
 *    没有反向导出；持久化统一走各类型的默认 IDAS 载荷；
 *  - `Mesh`：每个 primitive 产生一个子网格，子网格按 primitive 顺序首尾相接；非索引图元按顶点顺序
 *    生成索引；索引宽度按合并后的最大索引选择 u16/u32；多网格文件用 `select_variant` 指定网格名
 *    或十进制下标，或用 `merge_all_meshes` 合并全部网格；属性流（法线/切线/UV/颜色）在多图元间
 *    必须一致地存在或缺失，否则 `UnsupportedOperation`；
 *  - `Model`：保留 glTF 全部节点（父索引、名称、局部矩阵/TRS）、网格子项键与材质名绑定；子项键为
 *    唯一网格名，网格无名或重名时为十进制下标；模型不读取几何与 buffer；
 *  - `Material`：baseColor/metallic/roughness/emissive/alphaMode/doubleSided 映射到默认材质字段；
 *    baseColor→Diffuse、emissive→Emissive、normal→Normal 三个槽写入相对路径纹理引用，内嵌图像
 *    （data URI / bufferView）与 occlusion、metallicRoughness 两个槽当前无对应表示，只在报告计数；
 *  - 未知必需扩展（`extensionsRequired` 非空）拒绝为 `UnsupportedOperation`；全部失败都不留下半成品。
 */

namespace ID::Asset::Detail
{
    /**
     *  导入来源上下文：源文件相对路径（内存来源为空）与外链读取回调。
     */
    struct GltfImportSource
    {
        std::string_view    source_relative_path{};     // 相对挂载根、`/` 分隔；内存来源为空
        MeshExternalReader  external{};                 // 外链读取；`read_file` 为空表示不可用
    };

    struct GltfMeshImportOptions
    {
        GltfImportLimits    limits{};
        bool                merge_all_meshes    = false;    // true = 按 meshes 顺序合并全部网格
        std::string_view    select_variant{};               // 单网格选择：网格名或十进制下标
    };

    struct GltfModelImportOptions
    {
        GltfImportLimits    limits{};
    };

    struct GltfMaterialImportOptions
    {
        GltfImportLimits    limits{};
        std::string_view    select_variant{};               // 材质名；多材质文件必须指定（无名材质无法经 variant 选择）
    };

    struct GltfMeshImportResult
    {
        MeshData            mesh{};
        GltfImportReport    report{};
    };

    struct GltfModelImportResult
    {
        ModelData           model{};
        GltfImportReport    report{};
    };

    struct GltfMaterialImportResult
    {
        MaterialData        material{};
        GltfImportReport    report{};
    };

    /**
     *  @brief 有界前缀探测：glTF JSON 文本（可选 BOM + 空白后以 `{` 开头）
     */
    ProbeResult probe_gltf_json(ByteView prefix) noexcept;

    /**
     *  @brief 有界前缀探测：GLB 容器（`glTF` 魔数）
     */
    ProbeResult probe_glb(ByteView prefix) noexcept;

    /**
     *  @brief 解析 glTF/GLB 为单个（或合并的）Mesh 中间数据
     *  @param input 完整文件字节
     *  @param source 源上下文（外链 buffer 需要相对路径与读取回调）
     *  @param options 配额、是否合并全部网格、单选网格的 variant
     *  @return 成功返回 Mesh 与报告；JSON/结构/数据非法 `InvalidData`；不支持的必需扩展、非三角拓扑、
     *          属性流组合或网格选择缺失 `UnsupportedOperation`；外链缺失 `MissingDependency`；
     *          版本不支持 `UnsupportedVersion`；超配额 `OutOfBudget`
     */
    Result<GltfMeshImportResult> import_gltf_mesh(ByteView input, const GltfImportSource& source,
                                                  const GltfMeshImportOptions& options);

    /**
     *  @brief 解析 glTF/GLB 为 Model 中间数据（全部节点、父子关系、局部变换、网格键与材质绑定）
     *  @return 成功返回 Model 与报告；错误码同 `import_gltf_mesh`（不读取 buffer，故不产生外链错误）
     */
    Result<GltfModelImportResult> import_gltf_model(ByteView input, const GltfImportSource& source,
                                                    const GltfModelImportOptions& options);

    /**
     *  @brief 解析 glTF/GLB 中选定的 Material（空 variant 要求文件恰好一个材质）
     *  @return 成功返回 Material 与报告；多个材质未指定或名称不唯一 `InvalidData`；纹理 texCoord
     *          非 0 `UnsupportedOperation`；外部图像路径在内存来源下不可解析 `MissingDependency`
     */
    Result<GltfMaterialImportResult> import_gltf_material(ByteView input, const GltfImportSource& source,
                                                          const GltfMaterialImportOptions& options);
} // namespace ID::Asset::Detail
