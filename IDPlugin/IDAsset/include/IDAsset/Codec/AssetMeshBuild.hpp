#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "IDAssetCore.hpp"
#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/Mesh.hpp"

/**
 *  Mesh 源格式到消费者自定义布局的公开构建接缝（跨模块 ABI）。
 *
 *  解决的问题：消费者为 `id.mesh`（TypeCode = 6）注册自己的 `LayoutKey`（例如交错 `Vertex[]`）时，
 *  不必重写 OBJ/STL 解析器。本头的导出函数复用内置 OBJ / STL 解析器，把源字节解析为默认布局的
 *  canonical `MeshView`，再通过同步回调把只读视图交给消费者构建自有布局并交给通用
 *  `AssetBuilder` 接管：
 *
 *    - `visit_mesh_source_canonical`：解析后同步调用访视回调，只读取 canonical `MeshView`；
 *    - `build_mesh_layout_from_source`：解析后同步调用 build 回调，回调内构造自有交错/量化数据，
 *      并且只通过 `AssetBuilder::set_payload`（库内对齐复制）或 `AssetBuilder::adopt_payload`
 *      （消费者自有存储 + 释放回调）提交一次结果；库不复制、不暴露任何私有容器或中间结构。
 *
 *  输入格式规则（显式选择，不从扩展名或内容猜测）：
 *    - `MeshSourceParseOptions::format_key` 必须显式给出下列源格式键之一，空串或未知键返回
 *      `UnknownFormat`，不回退到别的解析器：
 *        `obj.v1`           OBJ（含 `mtllib` 外链校验）；只接受单一有面对象，多对象返回 `InvalidData`；
 *        `obj-merge.v1`     OBJ 合并全部有面对象，对象边界处开启新子网格；
 *        `stl.v1`           STL 自动识别 ASCII / 二进制；两种语法同时成立返回 `AmbiguousFormat`；
 *        `stl-ascii.v1`     显式 ASCII STL；
 *        `stl-binary.v1`    显式二进制 STL（不按首字节 `solid` 判断）。
 *    - 其它格式键（包括 `idas.v1` 与消费者自有完整文件格式）不属于本接缝；已持久化的自有布局文件
 *      由消费者自己的 `deserialize` 恢复，不经过本头。
 *    - 解析选项语义与内置 Mesh 源 codec 的默认值一致：`unit_scale` 必须为正有限值（否则
 *      `InvalidData`）；OBJ 默认不生成缺失法线（全部角点缺法线时法线流为空，混合缺失返回
 *      `UnsupportedOperation`；`generate_missing_normals = true` 时按平滑组补齐）；STL 默认不焊接、
 *      法线取文件值、退化面按 `InvalidData` 拒绝。
 *
 *  外链与基路径规则（OBJ `mtllib`）：
 *    - `source_path` 是文件来源的规范相对路径（非空时必须满足 `AssetSource.hpp` 的规范相对路径规则：
 *      `/` 分隔、无前导/尾部分隔符、无 `.`/`..` 组件、不含 `:` 与控制字符等；非法返回 `InvalidData`），
 *      其父目录是相对引用的基路径；`source_path` 为空（内存/字节输入没有基路径）时**不读取任何外链**：
 *      即使调用方给出了 `external` 回调也不会被调用，OBJ 中出现 `mtllib` / 缺少 `usemtl` 定义返回
 *      `MissingDependency`；
 *    - 文件来源且给出 `external.read_file` 时，外链只经该回调读取，传入的 `relative_path` 已按
 *      源文件基目录解析并规范化为根相对路径（`/` 分隔、`..` 不越出根、拒绝绝对路径）；未给出回调或
 *      回调返回 `MissingDependency`/失败时同样返回 `MissingDependency`，不静默跳过、不发布部分载荷；
 *    - 外链读取到的字节只用于校验材质定义；本接缝不产出 `Material` 资源（材质另行加载）。
 *
 *  回调与生命周期约束（跨模块 ABI）：
 *    - 回调是 C 风格函数指针 + 不透明 `void* user`，不传 STL 容器、异常或 RTTI 对象；回调不得抛出异常；
 *    - 传给回调的 `const MeshView&` 借用本次解析内部的临时存储，底层数据由库在调用期间持有并保持稳定，
 *      但回调返回后立即失效；回调不得保存 `MeshView` 内的指针、span 或 string_view，需要长期持有时
 *      在回调内复制或重新排布为消费者自己的载荷字节；
 *    - 回调内**不得**递归调用 `AssetManager::load*` / `load_memory*` / `load_as` / `load_memory_as` /
 *      `acquire*` / `save*` 等所有者线程入口（当前同步加载/写出回调处于 Manager 的同一次调用内，
 *      递归进入会破坏其单所有者串行契约）；本接缝只做解析与回调，不触碰 Manager 状态，也不需要
 *      回调内再加载资源；
 *    - build 回调只在返回 `AssetError::None` 前提交一次载荷（`set_payload` 或 `adopt_payload`）；
 *      回调返回非 `None` 时调用方（Manager 或直接调用方）不发布结果，已交给 `AssetBuilder` 的载荷按
 *      `AssetBuilder` 契约释放，消费者不得假设失败后 `AssetBuilder` 为空；
 *    - 直接调用本头导出函数时，`builder` 必须是 `AssetBuilder` 接收自库回调的同一对象；公开面不提供
 *      伪造 `AssetBuilder` 的方式。
 *
 *  用于静态策略（`<PackedMesh, MyPolicy>`）或运行时注册路径（`register_layout` + `register_codec`）时：
 *    - 策略/注册布局的 `type_key` 为 `id.mesh`、`AssetTraits<PackedMesh>::kType` 为 `AssetType::Mesh`
 *      （TypeCode = 6），自有 `LayoutKey`（例如 `packed.vertex.v1`）与 `kLayoutIndex` 对应；默认 `Mesh`
 *      与自有布局并存，交叉 `acquire` 返回 `LayoutMismatch`；
 *    - 静态策略路径**同时**提供 `parse` 与 `deserialize` 时 Manager 优先调用 `deserialize`（见
 *      `AssetPolicy.hpp` 与实现）；同时需要“源格式解析”和“自有持久文件读回”的策略应在 `deserialize`
 *      内按输入字节分派（例如自有魔数命中走自有文件解码，否则调用本头解析源字节），或分成两个策略；
 *    - 自有持久文件（例如 `.pmesh`）的 `serialize`/`deserialize` 完全由消费者定义；源文件移走后仍可
 *      经自有 `deserialize` 恢复，不再次依赖 OBJ/STL 源文件。
 */

namespace ID::Asset
{
    // 可经本接缝解析的 Mesh 源格式键（显式格式，不是 TypeCode，也不是持久载荷格式）
    inline constexpr std::string_view kMeshSourceFormatObjV1       = "obj.v1";
    inline constexpr std::string_view kMeshSourceFormatObjMergeV1  = "obj-merge.v1";
    inline constexpr std::string_view kMeshSourceFormatStlV1       = "stl.v1";
    inline constexpr std::string_view kMeshSourceFormatStlAsciiV1  = "stl-ascii.v1";
    inline constexpr std::string_view kMeshSourceFormatStlBinaryV1 = "stl-binary.v1";

    /**
     *  外部引用读取回调的返回值（跨模块 POD）。
     *
     *  - 成功时 `error == None`，`data`/`size` 指向回调所有者持有的只读字节；借用只需保持到本接缝
     *    解析完成前（库会在回调返回后立即复制），`size == 0` 时 `data` 可为 nullptr；
     *  - 失败时 `error` 非 `None`（例如缺失返回 `MissingDependency`），库按缺失外链处理。
     *  - 允许尾部填充：它是跨模块按值传递的 POD，不参与逐字节布局契约。
     */
    struct MeshSourceExternalBytes
    {
        const std::byte*    data    = nullptr;
        std::size_t         size    = 0;
        AssetError          error   = AssetError::None;
    };

    static_assert(std::is_trivially_copyable_v<MeshSourceExternalBytes>,
                  "MeshSourceExternalBytes 必须可平凡复制");
    static_assert(std::is_standard_layout_v<MeshSourceExternalBytes>,
                  "MeshSourceExternalBytes 必须标准布局");

    /**
     *  外部引用读取回调（跨模块 ABI）。
     *  @param user 调用方提供的 `MeshSourceExternalReader::user`
     *  @param relative_path 已按源文件基目录解析并规范化的根相对路径（`/` 分隔、`..` 不越出根）
     *  @return 成功返回字节视图与 `None`；缺失或拒绝返回非 `None` 错误码
     *  @note 不得抛异常；不得递归调用 Manager 入口；库会在回调返回后复制所需字节
     */
    using MeshSourceExternalReadFn = MeshSourceExternalBytes (*)(void* user, std::string_view relative_path) noexcept;

    /**
     *  外部引用读取器（跨模块 POD）。
     *  `read_file` 为空表示没有读取能力；`source_path` 为空时本接缝不调用它。
     */
    struct MeshSourceExternalReader
    {
        MeshSourceExternalReadFn    read_file   = nullptr;
        void*                       user        = nullptr;
    };

    static_assert(std::is_trivially_copyable_v<MeshSourceExternalReader>,
                  "MeshSourceExternalReader 必须可平凡复制");
    static_assert(std::is_standard_layout_v<MeshSourceExternalReader>,
                  "MeshSourceExternalReader 必须标准布局");

    /**
     *  源解析选项（跨模块 POD；字符串与回调只在本次调用期间由调用方保证有效）。
     */
    struct MeshSourceParseOptions
    {
        std::string_view            format_key{};                           // 必填：本头列出的五个源格式键之一
        std::string_view            source_path{};                          // 文件来源相对路径；空 = 无基路径（内存/字节输入）
        MeshSourceExternalReader    external{};                             // 外链读取器；source_path 为空时忽略
        float                       unit_scale                  = 1.0f;     // 显式尺度；必须正有限
        bool                        generate_missing_normals    = false;    // OBJ 缺失/混合法线按平滑组补齐
        // 描述符允许尾部填充：它不参与逐字节搬运或 ABI 布局契约，因此不断言 sizeof
    };

    static_assert(std::is_trivially_copyable_v<MeshSourceParseOptions>,
                  "MeshSourceParseOptions 必须可平凡复制");
    static_assert(std::is_standard_layout_v<MeshSourceParseOptions>,
                  "MeshSourceParseOptions 必须标准布局");

    /**
     *  @brief 由加载回调的 `ImportContext` 生成源解析选项
     *  @param context 本次加载/反序列化的只读上下文
     *  @param format_key 显式源格式键（见本头常量）
     *  @return 填好 `format_key` 的选项；`context.is_memory` 为真时强制清空 `source_path`，保证内存输入
     *          没有外链基路径（即使上下文残留路径也不读取外链）
     *  @note 文件来源复制 `context.source_path` 作为基路径；外链读取器需调用方另行填写
     */
    inline MeshSourceParseOptions make_mesh_source_options(const ImportContext& context,
        std::string_view format_key) noexcept
    {
        MeshSourceParseOptions options{};
        options.format_key = format_key;
        options.source_path = context.is_memory ? std::string_view{} : context.source_path;
        return options;
    }

    /**
     *  Mesh 布局 build 回调（跨模块 ABI）。
     *  @param user 调用方提供的上下文
     *  @param canonical 只读 canonical `MeshView`；底层数据由库在回调期间持有，回调返回后失效
     *  @param builder 目标加载请求的 `AssetBuilder`；回调内恰好提交一次载荷
     *  @return 成功返回 `None` 且已提交载荷；失败返回错误码（库不发布部分结果）
     *  @note 不得保存 `canonical` 的 span/string_view，不得抛异常，不得递归调用 Manager 入口
     */
    using MeshLayoutBuildFn = AssetError (*)(void* user, const MeshView& canonical, AssetBuilder& builder) noexcept;

    /**
     *  canonical 访问回调（跨模块 ABI）。
     *  @param user 调用方提供的上下文
     *  @param canonical 只读 canonical `MeshView`；底层数据由库在回调期间持有，回调返回后失效
     *  @return 回调自定的成功/失败结论；非 `None` 原样返回给调用方
     *  @note 不得保存 `canonical` 的 span/string_view，不得抛异常，不得递归调用 Manager 入口
     */
    using MeshCanonicalVisitFn = AssetError (*)(void* user, const MeshView& canonical) noexcept;

    /**
     *  @brief 把 Mesh 源字节解析为默认布局的 canonical `MeshView` 并同步访视
     *  @param source 源字节；`size` 非 0 时 `data` 不得为空
     *  @param options 显式源格式、基路径、外链读取器与解析选项
     *  @param visit 访视回调；必须非空
     *  @param user 传给访视回调的不透明上下文
     *  @return 解析与回调成功返回 `None`；失败：`UnknownFormat`（`format_key` 为空或不在本头五个键中）、
     *          `InvalidData`（源字节/UTF-8/语法/索引/非有限值/选项或 `source_path` 非法、多对象未合并、
     *          回调为空）、
     *          `UnsupportedOperation`（属性组合超出默认布局或三角化能力）、
     *          `AmbiguousFormat`（`stl.v1` 下 ASCII 与二进制语法同时成立）、
     *          `MissingDependency`（缺外链文件/材质定义或没有基路径/读取器）、`OutOfBudget`（解析配额）
     *  @note 只读解析，不访问 Manager、不发布资源、不写日志；`canonical` 只在回调执行期间有效；
     *        回调内不得递归调用 Manager 入口
     */
    ID_ASSET_API AssetError visit_mesh_source_canonical(ByteView source, const MeshSourceParseOptions& options,
        MeshCanonicalVisitFn visit, void* user) noexcept;

    /**
     *  @brief 把 Mesh 源字节解析为 canonical `MeshView`，并调用消费者 build 回调构建自有布局载荷
     *  @param source 源字节；`size` 非 0 时 `data` 不得为空
     *  @param options 显式源格式、基路径、外链读取器与解析选项
     *  @param build 消费者布局构建回调；必须非空；回调内通过 `AssetBuilder` 提交一次载荷
     *  @param user 传给 build 回调的不透明上下文
     *  @param builder 目标加载请求的暂存构造器（由库在 codec 回调中传入）
     *  @return 解析与 build 回调成功返回 `None`；错误码同 `visit_mesh_source_canonical`（含回调返回的
     *          错误码）；失败路径不发布载荷，已交给 `AssetBuilder` 的部分按 `AssetBuilder` 契约释放
     *  @note 本函数不调用 Manager 的加载/查询入口，也不读取 `source` 以外的任何文件（外链只经
     *        `options.external`）；回调不得在内部递归调用 Manager 入口
     */
    ID_ASSET_API AssetError build_mesh_layout_from_source(ByteView source, const MeshSourceParseOptions& options,
        MeshLayoutBuildFn build, void* user, AssetBuilder& builder) noexcept;
} // namespace ID::Asset
