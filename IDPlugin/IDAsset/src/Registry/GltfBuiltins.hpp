#pragma once

#include <cstdint>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"
#include "Registry/Registry.hpp"

/**
 *  IDAsset 内部：glTF 2.0 / GLB 内置格式族的固定注册入口（不进公开 include 路径）。
 *
 *  - 在 `register_builtin_formats` 的固定表中登记一个 registrar，由 `registry_initialize` 在冻结前
 *    注册全部 glTF/GLB codec；不引入静态初始化或隐式副作用；
 *  - 格式键：`gltf.v2`（扩展名 `gltf`）、`glb.v2`（扩展名 `glb`）、`gltf-merge.v2` 与 `glb-merge.v2`
 *    （无扩展名，只按显式格式键选择，用于合并 glTF 多网格）；容器形态由内容判定（`glTF` 魔数为 GLB，
 *    否则按 JSON 解析），格式键只决定选路、缓存键与 IDAS META.format，不是 TypeCode；
 *  - codec 身份保留给内置实现：消费者注册同名 codec 视为冲突，`bind_builtin_format_context` 会把
 *    当前 Manager 挂载表绑定为这些 codec 的外链读取上下文；
 *  - 回调在 `noexcept` 边界内把 `std::bad_alloc` 转换为 `OutOfBudget`，其它异常转换为 `InvalidData`，
 *    不让异常越过 ABI 边界触发 `std::terminate`。
 */

namespace ID::Asset::Detail
{
    // 内置源格式键（进入缓存键与 IDAS META.format）
    inline constexpr std::string_view kFormatGltfV2        = "gltf.v2";
    inline constexpr std::string_view kFormatGlbV2         = "glb.v2";
    inline constexpr std::string_view kFormatGltfMergeV2   = "gltf-merge.v2";
    inline constexpr std::string_view kFormatGlbMergeV2    = "glb-merge.v2";

    // 内置 codec 身份（进入缓存键；不是函数地址）
    inline constexpr std::string_view kCodecGltfMeshV2         = "idasset.gltf.mesh.v2";
    inline constexpr std::string_view kCodecGlbMeshV2          = "idasset.glb.mesh.v2";
    inline constexpr std::string_view kCodecGltfMeshMergeV2    = "idasset.gltf.merge.mesh.v2";
    inline constexpr std::string_view kCodecGlbMeshMergeV2     = "idasset.glb.merge.mesh.v2";
    inline constexpr std::string_view kCodecGltfModelV2        = "idasset.gltf.model.v2";
    inline constexpr std::string_view kCodecGlbModelV2         = "idasset.glb.model.v2";
    inline constexpr std::string_view kCodecGltfMaterialV2     = "idasset.gltf.material.v2";
    inline constexpr std::string_view kCodecGlbMaterialV2      = "idasset.glb.material.v2";

    /**
     *  @brief 注册 Mesh / Model / Material 的 glTF 与 GLB 内置源格式 codec
     *  @param registry 目标注册表（尚未冻结；由 `registry_initialize` 调用）
     *  @return 全部成功返回 None；首个注册错误原样返回（调用方按初始化失败回滚）
     */
    AssetError register_builtin_gltf_formats(Registry& registry) noexcept;

    /**
     *  @brief 该 codec 身份是否属于 glTF/GLB 内置格式 codec（保留身份，禁止消费者占用）
     */
    bool is_builtin_gltf_codec_id(std::string_view codec_id) noexcept;
} // namespace ID::Asset::Detail
