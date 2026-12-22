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
 *  Mesh：三角网格几何资源的默认 CPU 数据契约与内置类型（专项设计 4.2 的 TypeCode 6）。
 *
 *  - 默认布局为分流（SoA）：position/normal 各为 f32x3、tangent 为 f32x4、UV 为 f32x2、颜色为
 *    f32x4（RGBA）；每类属性流要么为空（表示该属性整体缺失），要么长度严格等于 `顶点数 × 分量数`，
 *    不存在逐顶点、逐角点的“部分缺失”表示（源文件里混合存在/缺失的属性由导入层显式拒收或按显式选项补齐）。
 *  - 索引流按最大值选择 u16 或 u32：`indices16` 与 `indices32` 恰有其一非空（空网格两者皆空）；
 *    u32 流的最大索引必须大于 0xFFFF（规范宽度：同一网格只有一种合法编码宽度）。
 *  - 子网格（`MeshSubmesh`）按索引流内 `[first_index, first_index + index_count)` 划分，拓扑固定为
 *    三角列表（`MeshTopology::TriangleList`），`index_count` 必须是 3 的倍数；子网格必须首尾相接、
 *    不重叠且完整覆盖索引流。`material_slot` 是 `MeshView::material_slots` 的下标，
 *    `kMeshNoMaterialSlot` 表示该子网格未绑定材质。
 *  - 材质槽名为 UTF-8 字节，存放在 `MeshView::material_name_pool` 连续字节池中，槽描述符给出偏移与长度。
 *  - 坐标默认右手、Y 向上、米、弧度、正面逆时针（专项设计 4.1）；源文件无单位时由调用方显式给出尺度，
 *    导入层不推断单位、不做隐式镜像或轴变换。
 *  - 默认 CPU 载荷即规范 Mesh 数据块（Schema v1：128 字节小端头 + 16 字节对齐节），`make_mesh_view`
 *    把该块解释为只读视图；当前支持面（Windows/Linux x86、x64）均为小端目标。默认持久格式是 IDAS v1
 *    容器封装该规范块（载荷格式键 `mesh.v1`），可由 `save_*` 写出并经 IDAS 文件读回。
 *  - 源格式与选路：`obj.v1`（OBJ+MTL，默认只接受单一有面对象，多对象返回 `InvalidData`）、
 *    `obj-merge.v1`（合并全部有面对象，对象边界保留为子网格）、`stl.v1`（自动识别 ASCII/二进制，
 *    两种语法同时成立时返回 `AmbiguousFormat`）、`stl-ascii.v1`、`stl-binary.v1`；显式
 *    `SelectOptions::format_key` 优先，不偷偷回退到其它解析器，空键按 IDAS 标识 → 扩展名候选 +
 *    有界探测 → 唯一匹配选路；默认持久格式是 `mesh.v1`（IDAS v1 容器载荷）。
 *  - 内存与外链基路径：OBJ 的 `mtllib` 外链只按源文件相对目录在已挂载根内有界读取；内存来源
 *    （`load_memory` / `load_memory_as`）没有基路径，需要外链时返回 `MissingDependency`（不静默跳过）。
 *    材质定义由独立的 `Material` 资源承载，Mesh 只记录材质槽名。
 *  - 自定义布局（例如消费者自有交错 `Vertex[]`，同 `TypeCode = 6` 的另一 `LayoutKey`）可复用内置
 *    OBJ/STL 解析：`IDAsset/Codec/AssetMeshBuild.hpp` 的 `visit_mesh_source_canonical` /
 *    `build_mesh_layout_from_source` 把源字节解析为 canonical `MeshView` 并同步交给消费者 build，
 *    由通用 `AssetBuilder` 接管自有载荷；本头不暴露任何私有容器。
 */

namespace ID::Asset
{
    using MeshTopologyUINT = std::uint32_t;

    /**
     *  图元拓扑；`Count` 是哨兵与表长，不是合法拓扑。
     *  当前只实现三角列表，其它取值在导入与解码时显式拒绝（`UnsupportedOperation` / `InvalidData`）。
     */
    enum class MeshTopology : MeshTopologyUINT
    {
        TriangleList    = 0,

        Count           = 1,
    };

    static_assert(sizeof(MeshTopology) == sizeof(MeshTopologyUINT), "MeshTopology 的底层类型必须与转换函数返回类型同宽");

    ID_FORCEINLINE constexpr MeshTopologyUINT to_mesh_topology_uint(MeshTopology topology) noexcept
    {
        return static_cast<MeshTopologyUINT>(topology);
    }

    ID_FORCEINLINE constexpr MeshTopology to_mesh_topology(MeshTopologyUINT value) noexcept
    {
        return static_cast<MeshTopology>(value);
    }

    // 子网格未绑定材质的哨兵（不得作为材质槽下标使用）
    inline constexpr std::uint32_t kMeshNoMaterialSlot = 0xFFFF'FFFFu;

    /**
     *  局部空间轴对齐包围盒；空网格的 min 与 max 全为 0。
     *  非空网格要求六个分量有限且逐分量 `min <= max`，并等于对 positions 顺序求得的精确极值。
     */
    struct MeshBounds
    {
        std::array<float, 3>    min { 0.0f, 0.0f, 0.0f };
        std::array<float, 3>    max { 0.0f, 0.0f, 0.0f };
    };

    static_assert(std::is_trivially_copyable_v<MeshBounds>, "MeshBounds 必须可平凡复制");
    static_assert(std::is_standard_layout_v<MeshBounds>, "MeshBounds 必须标准布局");
    static_assert(sizeof(MeshBounds) == 6 * sizeof(float), "MeshBounds 只含六个 f32 分量且无填充");

    /**
     *  子网格范围描述符：描述索引流内一段三角形区间及其材质槽。
     */
    struct MeshSubmesh
    {
        std::uint32_t   first_index     = 0;                        // 索引流内起始下标
        std::uint32_t   index_count     = 0;                        // 索引数，必须是 3 的倍数
        std::uint32_t   material_slot   = kMeshNoMaterialSlot;      // 材质槽下标或哨兵
        MeshTopology    topology        = MeshTopology::TriangleList;
    };

    static_assert(std::is_trivially_copyable_v<MeshSubmesh>, "MeshSubmesh 必须可平凡复制");
    static_assert(std::is_standard_layout_v<MeshSubmesh>, "MeshSubmesh 必须标准布局");
    static_assert(sizeof(MeshSubmesh) == 4 * sizeof(std::uint32_t), "MeshSubmesh 只含四个 32 位字段且无填充");

    /**
     *  材质槽描述符：槽名 UTF-8 字节在 `MeshView::material_name_pool` 中的偏移与长度。
     */
    struct MeshMaterialSlot
    {
        std::uint32_t   name_offset = 0;    // 相对名称池的字节偏移
        std::uint32_t   name_length = 0;    // 字节数；0 表示无名称
    };

    static_assert(std::is_trivially_copyable_v<MeshMaterialSlot>, "MeshMaterialSlot 必须可平凡复制");
    static_assert(std::is_standard_layout_v<MeshMaterialSlot>, "MeshMaterialSlot 必须标准布局");
    static_assert(sizeof(MeshMaterialSlot) == 2 * sizeof(std::uint32_t), "MeshMaterialSlot 只含两个 32 位字段且无填充");

    /**
     *  Mesh 的只读 CPU 视图：全部 span 借用自底层不可变数据，本视图不拥有任何内存。
     *  @note 借用自租约或导入结果，不得超过提供方寿命；默认视图为空
     *  @note 属性流长度不变量：positions 为 `顶点数 × 3`，normals 为 `0` 或 `顶点数 × 3`，
     *        tangents 为 `0` 或 `顶点数 × 4`，texcoords 为 `0` 或 `顶点数 × 2`，
     *        colors 为 `0` 或 `顶点数 × 4`（RGBA）
     */
    struct MeshView
    {
        MeshBounds                          bounds{};               // 局部空间 AABB
        std::span<const float>              positions{};            // f32x3 分流
        std::span<const float>              normals{};              // f32x3 分流；空表示整体缺失
        std::span<const float>              tangents{};             // f32x4 分流；空表示整体缺失
        std::span<const float>              texcoords{};            // f32x2 分流；空表示整体缺失
        std::span<const float>              colors{};               // f32x4（RGBA）；空表示整体缺失
        std::span<const std::uint16_t>      indices16{};            // 16 位索引流
        std::span<const std::uint32_t>      indices32{};            // 32 位索引流
        std::span<const MeshSubmesh>        submeshes{};            // 子网格范围（首尾相接覆盖索引流）
        std::span<const MeshMaterialSlot>   material_slots{};       // 材质槽表
        std::string_view                    material_name_pool{};   // 材质槽名 UTF-8 字节池
    };

    static_assert(std::is_trivially_copyable_v<MeshView>, "MeshView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<MeshView>, "MeshView 必须标准布局");

    /**
     *  Mesh 的语义类型键（TypeKey，注册表与持久 META 使用）。
     */
    inline constexpr std::string_view kTypeKeyMesh = "id.mesh";

    /**
     *  Mesh 类型标签；只用于模板参数与 traits 接线，不承载数据。
     */
    struct Mesh
    {
    };

    /**
     *  @brief 把规范 Mesh 数据块解释为只读视图
     *  @param data CPU 规范块起址（必须按 16 字节对齐）；空块或非法块返回空视图
     *  @param size 块字节数；必须等于头部 total_bytes
     *  @return 视图的 span/string_view 借用该块内已构造的对象；借用的寿命不得超过提供方（租约/修订）
     *  @note 只做 O(1) 的头部、标志、节偏移与总长校验，不逐元素检查内容不变量（索引范围、子网格覆盖、
     *        AABB 一致性等由加载/反序列化路径保证）；传入未校验字节时视图内容不负语义校验责任
     */
    ID_ASSET_API MeshView make_mesh_view(const void* data, std::size_t size) noexcept;

    /**
     *  @brief 顶点数（positions 的分量数除以 3）
     *  @param view 已满足长度不变量的视图
     *  @return 顶点数；positions 长度为 3 的倍数由契约保证
     */
    ID_FORCEINLINE constexpr std::size_t mesh_vertex_count(const MeshView& view) noexcept
    {
        return view.positions.size() / 3;
    }

    /**
     *  @brief 索引数（u16 与 u32 流恰有其一非空）
     *  @param view 已满足长度不变量的视图
     *  @return 索引数；空网格返回 0
     */
    ID_FORCEINLINE constexpr std::size_t mesh_index_count(const MeshView& view) noexcept
    {
        return view.indices32.empty() ? view.indices16.size() : view.indices32.size();
    }

    /**
     *  @brief 取第 index 个索引值
     *  @param view 已满足长度不变量的视图
     *  @param index 索引下标，必须小于 `mesh_index_count(view)`
     *  @return 索引值
     *  @note 不检查下标范围；越界属调用方违约
     */
    ID_FORCEINLINE constexpr std::uint32_t mesh_index_at(const MeshView& view, std::size_t index) noexcept
    {
        if (!view.indices32.empty())
        {
            return view.indices32[index];
        }
        return static_cast<std::uint32_t>(view.indices16[index]);
    }

    template <>
    struct AssetTraits<Mesh>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = AssetType::Mesh;
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = MeshView;

        static View make_view(const void* data, std::size_t size) noexcept
        {
            return make_mesh_view(data, size);
        }
    };

    static_assert(IsAssetType<Mesh>, "AssetTraits<Mesh> 接线不完整");
    static_assert(IsAssetType<Mesh> && AssetTraits<Mesh>::kType == AssetType::Mesh, "Mesh 的类型编号必须是内置编号 6");
} // namespace ID::Asset
