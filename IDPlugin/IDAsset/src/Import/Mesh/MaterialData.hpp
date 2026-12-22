#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "IDAsset/Types/Material.hpp"

/**
 *  IDAsset 内部：Material 的 owned 中间数据与视图构造（不进公开 include 路径）。
 *
 *  - 由 MTL 解析器产出；`view()` 借用自身容器，不复制字符串或数组；
 *  - 纹理引用通过偏移与长度指向 `string_pool`，路径为相对源文件目录、已规范的 UTF-8 字节。
 */

namespace ID::Asset::Detail
{
    struct MaterialData
    {
        std::string                         name;                                   // newmtl 名
        std::array<float, 4>                base_color      { 1.0f, 1.0f, 1.0f, 1.0f };
        std::array<float, 3>                emissive        { 0.0f, 0.0f, 0.0f };
        std::array<float, 3>                ambient         { 0.0f, 0.0f, 0.0f };
        std::array<float, 3>                specular        { 0.0f, 0.0f, 0.0f };
        float                               metallic        = 0.0f;                 // MTL 无对应：固定默认
        float                               roughness       = 1.0f;                 // MTL 无对应：固定默认
        float                               shininess       = 0.0f;
        float                               opacity         = 1.0f;
        std::uint32_t                       illum           = 2;
        MaterialAlphaMode                   alpha_mode      = MaterialAlphaMode::Opaque;
        bool                                double_sided    = false;                // MTL 无对应：固定默认
        std::string                         string_pool;                            // 纹理路径字节池
        std::vector<MaterialTextureRef>     textures;                              // 纹理引用（偏移指向 string_pool）

        /**
         *  @brief 借用本对象存储的只读视图
         *  @return 视图借用本对象容器；本对象被移动、修改或析构后失效
         */
        [[nodiscard]] MaterialView view() const noexcept
        {
            MaterialView result{};
            result.name = std::string_view(name);
            result.base_color = base_color;
            result.emissive = emissive;
            result.ambient = ambient;
            result.specular = specular;
            result.metallic = metallic;
            result.roughness = roughness;
            result.shininess = shininess;
            result.opacity = opacity;
            result.illum = illum;
            result.alpha_mode = alpha_mode;
            result.double_sided = double_sided;
            result.string_pool = std::string_view(string_pool);
            result.textures = std::span<const MaterialTextureRef>(textures);
            return result;
        }
    };
} // namespace ID::Asset::Detail
