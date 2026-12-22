#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Core/AssetType.hpp"

/**
 *  Model：层次模型资源的默认 CPU 数据契约与内置类型（专项设计 4.2 的 TypeCode 7）。
 *
 *  - 节点保存父索引、稳定子项键、局部变换与网格/材质绑定；OBJ 没有节点变换，导入层给出单位矩阵，
 *    所有节点父索引为根哨兵 `kModelRootParent`；子项键为源文件中的对象/组名（`o` / `g`）。
 *  - 网格绑定写成稳定子项键（字符串池偏移/长度），由模型装配层映射到具体 Mesh 资源；
 *    几何数据不在 Model 载荷内：`load<Model>` 保留 OBJ 的全部有面对象为节点（不丢弃任何对象），
 *    每个节点的网格由 Mesh 资源单独加载（多对象 OBJ 的 `load<Mesh>` 默认拒绝并要求显式策略）。
 *  - 材质绑定是节点使用的材质名列表（全局数组内按节点分段，同一节点内去重、保持首次使用顺序）。
 *  - 字符串池承载节点名、网格键与材质绑定名，全部为 UTF-8 字节。
 *  - OBJ 不产生骨架与动画引用，`ModelView` 不包含对应字段。默认 CPU 载荷是规范 Model 数据块
 *    （Schema v1），由 `make_model_view` 解释为只读视图；默认持久格式是 IDAS v1 容器封装 `model.v1`
 *    载荷，可经 `save_*` 写出并经 IDAS 文件读回。
 *  - 输入格式键：`model.v1`（IDAS v1 容器载荷，默认持久格式）与 `obj.v1`（OBJ 模型导入，保留全部
 *    有面对象为节点）；显式 `SelectOptions::format_key` 优先，不偷偷回退到其它解析器。
 *  - 内存与外链基路径：`mtllib` 外链只按源文件相对目录在已挂载根内有界读取；内存来源
 *    （`load_memory` / `load_memory_as`）没有基路径，需要外链时返回 `MissingDependency`（不静默跳过）。
 */

namespace ID::Asset
{
    // 节点无父节点（根）的哨兵
    inline constexpr std::uint32_t kModelRootParent = 0xFFFF'FFFFu;

    /**
     *  模型节点：父索引、稳定键与局部变换。
     *  `local_matrix` 为列主序 4x4 矩阵（列向量乘法），默认单位矩阵。
     *  允许尾部填充：该结构是视图描述符，不参与逐字节搬运或磁盘布局契约。
     */
    struct ModelNode
    {
        std::uint32_t           parent                  = kModelRootParent;     // 父节点下标或根哨兵
        std::uint32_t           name_offset             = 0;                    // 节点名相对 string_pool 的偏移
        std::uint32_t           name_length             = 0;                    // 节点名字节数
        std::uint32_t           mesh_key_offset         = 0;                    // 网格子项键相对 string_pool 的偏移
        std::uint32_t           mesh_key_length         = 0;                    // 网格子项键字节数
        std::uint32_t           material_binding_first  = 0;                    // 材质绑定数组起始下标
        std::uint32_t           material_binding_count  = 0;                    // 材质绑定项数
        std::array<float, 16>   local_matrix            { 1.0f, 0.0f, 0.0f, 0.0f,
                                                          0.0f, 1.0f, 0.0f, 0.0f,
                                                          0.0f, 0.0f, 1.0f, 0.0f,
                                                          0.0f, 0.0f, 0.0f, 1.0f };     // 列主序局部变换
    };

    static_assert(std::is_trivially_copyable_v<ModelNode>, "ModelNode 必须可平凡复制");
    static_assert(std::is_standard_layout_v<ModelNode>, "ModelNode 必须标准布局");

    /**
     *  材质绑定项：材质名在 `ModelView::string_pool` 中的偏移与长度。
     */
    struct ModelMaterialBinding
    {
        std::uint32_t name_offset = 0;      // 相对字符串池的字节偏移
        std::uint32_t name_length = 0;      // 字节数
    };

    static_assert(std::is_trivially_copyable_v<ModelMaterialBinding>, "ModelMaterialBinding 必须可平凡复制");
    static_assert(std::is_standard_layout_v<ModelMaterialBinding>, "ModelMaterialBinding 必须标准布局");
    static_assert(sizeof(ModelMaterialBinding) == 2 * sizeof(std::uint32_t),
                  "ModelMaterialBinding 只含两个 32 位字段且无填充");

    /**
     *  Model 的只读 CPU 视图：全部视图借用自底层不可变数据，本视图不拥有任何内存。
     *  @note 借用自租约或导入结果，不得超过提供方寿命；默认视图为空
     */
    struct ModelView
    {
        std::string_view                            string_pool{};          // 名称与键的 UTF-8 字节池
        std::span<const ModelNode>                  nodes{};                // 节点数组（父子关系按索引）
        std::span<const ModelMaterialBinding>       material_bindings{};   // 节点材质绑定段的内容
    };

    static_assert(std::is_trivially_copyable_v<ModelView>, "ModelView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<ModelView>, "ModelView 必须标准布局");

    /**
     *  Model 的语义类型键（TypeKey，注册表与持久 META 使用）。
     */
    inline constexpr std::string_view kTypeKeyModel = "id.model";

    /**
     *  Model 类型标签；只用于模板参数与 traits 接线，不承载数据。
     */
    struct Model
    {
    };

    /**
     *  @brief 把规范 Model 数据块解释为只读视图
     *  @param data CPU 规范块起址（必须按 16 字节对齐）；空块或非法块返回空视图
     *  @param size 块字节数；必须等于头部 total_bytes
     *  @return 视图的 span/string_view 借用该块内已构造的对象；借用的寿命不得超过提供方（租约/修订）
     *  @note 只做 O(1) 的头部与布局校验，父索引无环、字符串池 UTF-8、绑定范围等不变量由加载/
     *        反序列化路径保证
     */
    ID_ASSET_API ModelView make_model_view(const void* data, std::size_t size) noexcept;

    template <>
    struct AssetTraits<Model>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = AssetType::Model;
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = ModelView;

        static View make_view(const void* data, std::size_t size) noexcept
        {
            return make_model_view(data, size);
        }
    };

    static_assert(IsAssetType<Model>, "AssetTraits<Model> 接线不完整");
    static_assert(IsAssetType<Model> && AssetTraits<Model>::kType == AssetType::Model,
                  "Model 的类型编号必须是内置编号 7");
} // namespace ID::Asset
