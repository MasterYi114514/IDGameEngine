#include "IDAsset/Codec/AssetMeshBuild.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "IDAssetLifeCycle.hpp"
#include "Import/Mesh/ImportCommon.hpp"
#include "Import/Mesh/ObjImport.hpp"
#include "Import/Mesh/StlImport.hpp"
#include "Registry/BuiltinFormats.hpp"
#include "Storage/PathPolicy.hpp"
#include "Types/Mesh/MeshData.hpp"

static_assert(ID::Asset::kMeshSourceFormatObjV1 == ID::Asset::Detail::kFormatObjV1,
              "公开 Mesh 源格式键必须与内置 OBJ codec 的格式键一致");
static_assert(ID::Asset::kMeshSourceFormatObjMergeV1 == ID::Asset::Detail::kFormatObjMergeV1,
              "公开 Mesh 源格式键必须与内置 OBJ 合并 codec 的格式键一致");
static_assert(ID::Asset::kMeshSourceFormatStlV1 == ID::Asset::Detail::kFormatStlV1,
              "公开 Mesh 源格式键必须与内置 STL codec 的格式键一致");
static_assert(ID::Asset::kMeshSourceFormatStlAsciiV1 == ID::Asset::Detail::kFormatStlAsciiV1,
              "公开 Mesh 源格式键必须与内置 ASCII STL codec 的格式键一致");
static_assert(ID::Asset::kMeshSourceFormatStlBinaryV1 == ID::Asset::Detail::kFormatStlBinaryV1,
              "公开 Mesh 源格式键必须与内置二进制 STL codec 的格式键一致");

/**
 *  IDAsset 内部：Mesh 源格式到消费者自定义布局的公开构建接缝实现。
 *
 *  - 显式源格式映射：`obj.v1` / `obj-merge.v1` 走内置 OBJ 导入，`stl.v1` / `stl-ascii.v1` /
 *    `stl-binary.v1` 走内置 STL 导入；其它格式键返回 `UnknownFormat`，不回退；
 *  - 外链基路径：`source_path` 为空（内存/字节输入）时一律不装外链读取器，`mtllib` 等外链按
 *    `MissingDependency` 失败；只有非空文件来源且提供了 `external.read_file` 才适配内部读取器；
 *  - canonical `MeshView` 借用本地 `Detail::MeshData` 的容器存储，该存储在回调返回前保持稳定；
 *    回调结束后即释放，不向消费者暴露任何私有容器。
 */

namespace ID::Asset
{
    namespace
    {
        enum class MeshSourceFormatKind : std::uint8_t
        {
            None        = 0,
            Obj         = 1,
            ObjMerge    = 2,
            Stl         = 3,
            StlAscii    = 4,
            StlBinary   = 5,
        };

        // 外部读取适配器上下文：只在本次解析调用期间存在
        struct ExternalReadAdapter
        {
            MeshSourceExternalReader    reader{};
        };

        struct BuildVisitAdapter
        {
            MeshLayoutBuildFn   build   = nullptr;
            void*               user    = nullptr;
            AssetBuilder*       builder = nullptr;
        };

        MeshSourceFormatKind resolve_source_format(std::string_view format_key) noexcept
        {
            if (format_key == kMeshSourceFormatObjV1)
            {
                return MeshSourceFormatKind::Obj;
            }
            if (format_key == kMeshSourceFormatObjMergeV1)
            {
                return MeshSourceFormatKind::ObjMerge;
            }
            if (format_key == kMeshSourceFormatStlV1)
            {
                return MeshSourceFormatKind::Stl;
            }
            if (format_key == kMeshSourceFormatStlAsciiV1)
            {
                return MeshSourceFormatKind::StlAscii;
            }
            if (format_key == kMeshSourceFormatStlBinaryV1)
            {
                return MeshSourceFormatKind::StlBinary;
            }
            return MeshSourceFormatKind::None;
        }

        // 内部导入器读取回调适配：把公开 POD 结果复制成导入器需要的字节缓冲；任何缺失/错误都映射为 nullopt
        std::optional<std::vector<std::byte>> read_external_adapter(void* context, std::string_view relative_path)
        {
            const auto* const adapter = static_cast<const ExternalReadAdapter*>(context);
            if (adapter == nullptr || adapter->reader.read_file == nullptr)
            {
                return std::nullopt;
            }
            const MeshSourceExternalBytes result = adapter->reader.read_file(adapter->reader.user, relative_path);
            if (result.error != AssetError::None || (result.size > 0 && result.data == nullptr))
            {
                return std::nullopt;
            }
            if (result.size == 0)
            {
                return std::vector<std::byte>{};
            }
            std::vector<std::byte> bytes(result.data, result.data + result.size);
            return bytes;
        }

        AssetError build_visit_adapter(void* context, const MeshView& canonical) noexcept
        {
            const auto* const adapter = static_cast<const BuildVisitAdapter*>(context);
            if (adapter == nullptr || adapter->build == nullptr || adapter->builder == nullptr)
            {
                Detail::set_error_text("ID::Asset::build_mesh_layout_from_source: build 上下文无效");
                return AssetError::InvalidData;
            }
            return adapter->build(adapter->user, canonical, *adapter->builder);
        }

        ID_NOINLINE Result<Detail::MeshData> parse_mesh_source(ByteView source,
            const MeshSourceParseOptions& options)
        {
            if (source.size > 0 && source.data == nullptr)
            {
                Detail::set_error_text("ID::Asset::Mesh 源解析：非空长度但数据指针为空");
                return AssetError::InvalidData;
            }
            const MeshSourceFormatKind kind = resolve_source_format(options.format_key);
            if (kind == MeshSourceFormatKind::None)
            {
                Detail::set_error_text("ID::Asset::Mesh 源解析：format_key 为空或不是支持的显式源格式键");
                return AssetError::UnknownFormat;
            }
            if (!std::isfinite(options.unit_scale) || options.unit_scale <= 0.0f)
            {
                Detail::set_error_text("ID::Asset::Mesh 源解析：unit_scale 必须是正有限浮点值");
                return AssetError::InvalidData;
            }
            if (!options.source_path.empty() && !Storage::is_valid_relative_path(options.source_path))
            {
                Detail::set_error_text("ID::Asset::Mesh 源解析：source_path 不是合法相对路径");
                return AssetError::InvalidData;
            }

            // 无基路径（内存/字节输入）不安装外链读取器：即使调用方给出回调也不读外链
            ExternalReadAdapter read_adapter{};
            Detail::MeshExternalReader external{};
            if (!options.source_path.empty() && options.external.read_file != nullptr)
            {
                read_adapter.reader = options.external;
                external.read_file = &read_external_adapter;
                external.context = &read_adapter;
            }

            const std::span<const std::byte> input(source.data, source.size);
            if (kind == MeshSourceFormatKind::Obj || kind == MeshSourceFormatKind::ObjMerge)
            {
                Detail::ObjImportOptions obj_options{};
                obj_options.unit_scale = options.unit_scale;
                obj_options.object_policy = (kind == MeshSourceFormatKind::ObjMerge)
                    ? Detail::ObjObjectPolicy::MergeAll
                    : Detail::ObjObjectPolicy::RequireSingle;
                obj_options.generate_missing_normals = options.generate_missing_normals;
                Result<Detail::ObjMeshImportResult> imported = Detail::import_obj_mesh(input, options.source_path,
                    external, obj_options);
                if (!imported)
                {
                    return imported.error();
                }
                return std::move(imported.value().mesh);
            }

            Detail::StlImportOptions stl_options{};
            stl_options.unit_scale = options.unit_scale;
            if (kind == MeshSourceFormatKind::StlAscii)
            {
                stl_options.format = Detail::StlFormat::Ascii;
            }
            else if (kind == MeshSourceFormatKind::StlBinary)
            {
                stl_options.format = Detail::StlFormat::Binary;
            }
            else
            {
                stl_options.format = Detail::StlFormat::Auto;
            }
            Result<Detail::StlImportResult> imported = Detail::import_stl(input, stl_options);
            if (!imported)
            {
                return imported.error();
            }
            return std::move(imported.value().mesh);
        }
    } // namespace

    AssetError visit_mesh_source_canonical(ByteView source, const MeshSourceParseOptions& options,
        MeshCanonicalVisitFn visit, void* user) noexcept
    {
        if (visit == nullptr)
        {
            Detail::set_error_text("ID::Asset::visit_mesh_source_canonical: 访视回调为空");
            return AssetError::InvalidData;
        }
        Result<Detail::MeshData> parsed = parse_mesh_source(source, options);
        if (!parsed)
        {
            return parsed.error();
        }
        // 视图借用本地 MeshData 的容器存储；该存储在本函数返回（即回调结束）前一直有效
        const MeshView canonical = parsed.value().view();
        return visit(user, canonical);
    }

    AssetError build_mesh_layout_from_source(ByteView source, const MeshSourceParseOptions& options,
        MeshLayoutBuildFn build, void* user, AssetBuilder& builder) noexcept
    {
        if (build == nullptr)
        {
            Detail::set_error_text("ID::Asset::build_mesh_layout_from_source: build 回调为空");
            return AssetError::InvalidData;
        }
        BuildVisitAdapter adapter{};
        adapter.build = build;
        adapter.user = user;
        adapter.builder = &builder;
        return visit_mesh_source_canonical(source, options, &build_visit_adapter, &adapter);
    }
} // namespace ID::Asset
