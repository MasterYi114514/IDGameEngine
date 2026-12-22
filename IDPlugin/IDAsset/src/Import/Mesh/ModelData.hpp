#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "IDAsset/Types/Model.hpp"

/**
 *  IDAsset 内部：Model 的 owned 中间数据与视图构造（不进公开 include 路径）。
 *
 *  - 由 OBJ 模型导入产出；`view()` 借用自身容器；
 *  - 节点父索引、名称/网格键/材质绑定名均以 `string_pool` 偏移定位。
 */

namespace ID::Asset::Detail
{
    struct ModelData
    {
        std::string                         string_pool;            // 节点名、网格键与材质绑定名 UTF-8 字节池
        std::vector<ModelNode>              nodes;                  // 节点数组
        std::vector<ModelMaterialBinding>   material_bindings;      // 材质绑定项

        /**
         *  @brief 借用本对象存储的只读视图
         *  @return 视图借用本对象容器；本对象被移动、修改或析构后失效
         */
        [[nodiscard]] ModelView view() const noexcept
        {
            ModelView result{};
            result.string_pool = std::string_view(string_pool);
            result.nodes = std::span<const ModelNode>(nodes);
            result.material_bindings = std::span<const ModelMaterialBinding>(material_bindings);
            return result;
        }
    };
} // namespace ID::Asset::Detail
