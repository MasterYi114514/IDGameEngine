#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "IDAssetCore.hpp"
#include "Core/Core.hpp"
#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Core/AssetType.hpp"

/**
 *  Material：材质资源的默认 CPU 数据契约与内置类型（专项设计 4.2 的 TypeCode 9）。
 *
 *  - 字段对应专项设计 4.2 的基色、自发光、透明模式、纹理引用等语义，当前来源是 MTL；
 *    MTL 无法提供的字段（metallic / roughness / double_sided）固定为默认值，不从 Phong 参数臆测推导；
 *    父材质与参数覆盖不在当前表示范围内。
 *  - 纹理引用记录相对路径（相对源文件所在目录、已规范为 `..` 不越界且以 `/` 分隔的 UTF-8 字节），
 *    不读取、不校验贴图文件本身；贴图存在性属于纹理加载阶段的依赖解析。
 *  - `MaterialView::string_pool` 同时承载材质名与全部纹理引用路径，引用通过偏移与长度定位。
 *  - 默认 CPU 载荷是规范 Material 数据块（Schema v1），由 `make_material_view` 解释为只读视图；
 *    默认持久格式是 IDAS v1 容器封装 `material.v1` 载荷，可经 `save_*` 写出并经 IDAS 文件读回。
 *  - 输入格式键：`material.v1`（IDAS v1 容器载荷，默认持久格式）与 `mtl.v1`（MTL 源文件；默认必须
 *    恰好定义一个材质，0 个或多个均返回 `InvalidData`；多材质 MTL 用 `SelectOptions::variant` 指定
 *    材质名，材质名必须满足合法变体键字符集 `[A-Za-z0-9._-]`、长度 1..63；含空格等字符的材质名
 *    当前无法经该通道选择）；显式格式键优先，不偷偷回退到其它解析器。
 *  - 内存与外链基路径：MTL 的贴图引用只记录规范相对路径，不读取贴图文件；内存来源
 *    （`load_memory` / `load_memory_as`）没有基路径也不影响材质加载（不产生外链读取）。
 */

namespace ID::Asset
{
    using MaterialAlphaModeUINT = std::uint8_t;

    /**
     *  透明模式；`Count` 是哨兵与表长。
     *  MTL 只产生 `Opaque` 与 `Blend`：`d >= 1`（或 `Tr <= 0`）为不透明，否则为混合；
     *  `Mask` 留给后续带阈值语义的材质源。
     */
    enum class MaterialAlphaMode : MaterialAlphaModeUINT
    {
        Opaque  = 0,
        Mask    = 1,
        Blend   = 2,

        Count   = 3,
    };

    static_assert(sizeof(MaterialAlphaMode) == sizeof(MaterialAlphaModeUINT),
                  "MaterialAlphaMode 的底层类型必须与转换函数返回类型同宽");

    ID_FORCEINLINE constexpr MaterialAlphaModeUINT to_material_alpha_mode_uint(MaterialAlphaMode mode) noexcept
    {
        return static_cast<MaterialAlphaModeUINT>(mode);
    }

    ID_FORCEINLINE constexpr MaterialAlphaMode to_material_alpha_mode(MaterialAlphaModeUINT value) noexcept
    {
        return static_cast<MaterialAlphaMode>(value);
    }

    using MaterialTextureSlotUINT = std::uint8_t;

    /**
     *  材质纹理槽位；`Count` 是哨兵与表长。`Normal` 对应 MTL 的 `map_Bump` / `bump`。
     */
    enum class MaterialTextureSlot : MaterialTextureSlotUINT
    {
        Diffuse     = 0,    // map_Kd
        Ambient     = 1,    // map_Ka
        Specular    = 2,    // map_Ks
        Emissive    = 3,    // map_Ke
        Normal      = 4,    // map_Bump / bump
        Dissolve    = 5,    // map_d

        Count       = 6,
    };

    static_assert(sizeof(MaterialTextureSlot) == sizeof(MaterialTextureSlotUINT),
                  "MaterialTextureSlot 的底层类型必须与转换函数返回类型同宽");

    ID_FORCEINLINE constexpr MaterialTextureSlotUINT to_material_texture_slot_uint(MaterialTextureSlot slot) noexcept
    {
        return static_cast<MaterialTextureSlotUINT>(slot);
    }

    ID_FORCEINLINE constexpr MaterialTextureSlot to_material_texture_slot(MaterialTextureSlotUINT value) noexcept
    {
        return static_cast<MaterialTextureSlot>(value);
    }

    /**
     *  单个纹理引用：槽位、相对路径（字符串池偏移/长度）与 MTL map 选项中有表示的部分。
     *  `offset` 对应 `-o`（默认 0,0,0），`scale` 对应 `-s`（默认 1,1,1），
     *  `bump_multiplier` 对应 `-bm`（默认 1）；`is_clamped` 对应 `-clamp on`。
     *  允许尾部填充：该结构是视图描述符，不参与逐字节搬运或磁盘布局契约。
     */
    struct MaterialTextureRef
    {
        MaterialTextureSlot     slot                = MaterialTextureSlot::Diffuse;
        std::uint32_t           path_offset         = 0;                        // 相对 string_pool 的字节偏移
        std::uint32_t           path_length         = 0;                        // 字节数
        std::array<float, 3>    offset              { 0.0f, 0.0f, 0.0f };       // -o
        std::array<float, 3>    scale               { 1.0f, 1.0f, 1.0f };       // -s
        float                   bump_multiplier     = 1.0f;                     // -bm
        bool                    is_clamped          = false;                    // -clamp on
    };

    static_assert(std::is_trivially_copyable_v<MaterialTextureRef>, "MaterialTextureRef 必须可平凡复制");
    static_assert(std::is_standard_layout_v<MaterialTextureRef>, "MaterialTextureRef 必须标准布局");

    /**
     *  Material 的只读 CPU 视图：全部视图借用自底层不可变数据，本视图不拥有任何内存。
     *  @note 借用自租约或导入结果，不得超过提供方寿命；默认视图为空
     */
    struct MaterialView
    {
        std::string_view                        name{};                         // 材质名（newmtl）
        std::array<float, 4>                    base_color  { 1.0f, 1.0f, 1.0f, 1.0f };   // 基色 RGB + 不透明度 A
        std::array<float, 3>                    emissive    { 0.0f, 0.0f, 0.0f };         // Ke
        std::array<float, 3>                    ambient     { 0.0f, 0.0f, 0.0f };         // Ka（MTL 专用）
        std::array<float, 3>                    specular    { 0.0f, 0.0f, 0.0f };         // Ks（MTL 专用）
        float                                   metallic    = 0.0f;                       // MTL 无对应：固定默认，不推断
        float                                   roughness   = 1.0f;                       // MTL 无对应：固定默认，不推断
        float                                   shininess   = 0.0f;                       // Ns（MTL 专用）
        float                                   opacity     = 1.0f;                       // d（Tr 换算为 1 - Tr）
        std::uint32_t                           illum       = 2;                          // illum 模型编号（0..10）
        MaterialAlphaMode                       alpha_mode  = MaterialAlphaMode::Opaque;  // 由 opacity 判定
        bool                                    double_sided = false;                     // MTL 无对应：固定默认
        std::string_view                        string_pool{};                           // 名称与纹理路径 UTF-8 字节池
        std::span<const MaterialTextureRef>     textures{};                             // 纹理引用
    };

    static_assert(std::is_trivially_copyable_v<MaterialView>, "MaterialView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<MaterialView>, "MaterialView 必须标准布局");

    /**
     *  Material 的语义类型键（TypeKey，注册表与持久 META 使用）。
     */
    inline constexpr std::string_view kTypeKeyMaterial = "id.material";

    /**
     *  Material 类型标签；只用于模板参数与 traits 接线，不承载数据。
     */
    struct Material
    {
    };

    /**
     *  @brief 把规范 Material 数据块解释为只读视图
     *  @param data CPU 规范块起址（必须按 16 字节对齐）；空块或非法块返回空视图
     *  @param size 块字节数；必须等于头部 total_bytes
     *  @return 视图的 span/string_view 借用该块内已构造的对象；借用的寿命不得超过提供方（租约/修订）
     *  @note 只做 O(1) 的头部与布局校验，浮点有限、枚举合法、路径范围与 UTF-8 等不变量由加载/
     *        反序列化路径保证
     */
    ID_ASSET_API MaterialView make_material_view(const void* data, std::size_t size) noexcept;

    template <>
    struct AssetTraits<Material>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = AssetType::Material;
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = MaterialView;

        static View make_view(const void* data, std::size_t size) noexcept
        {
            return make_material_view(data, size);
        }
    };

    static_assert(IsAssetType<Material>, "AssetTraits<Material> 接线不完整");
    static_assert(IsAssetType<Material> && AssetTraits<Material>::kType == AssetType::Material,
                  "Material 的类型编号必须是内置编号 9");
} // namespace ID::Asset
