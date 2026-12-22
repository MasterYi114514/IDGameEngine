#include "Registry/GltfBuiltins.hpp"

#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <string_view>
#include <vector>

#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Types/Material.hpp"
#include "IDAsset/Types/Mesh.hpp"
#include "IDAsset/Types/Model.hpp"
#include "IDAssetLifeCycle.hpp"
#include "Import/Gltf/GltfImport.hpp"
#include "Import/Mesh/ImportCommon.hpp"
#include "Import/Mesh/MaterialPayload.hpp"
#include "Import/Mesh/ModelPayload.hpp"
#include "Registry/Registry.hpp"
#include "Runtime/ManagerState.hpp"
#include "Storage/FileSource.hpp"
#include "Types/Mesh/CanonicalBlock.hpp"
#include "Types/Mesh/MeshCanonical.hpp"

/**
 *  IDAsset 内部：glTF / GLB 内置格式 codec 回调与注册表项。
 *
 *  - 外链（buffer / 图像路径）只经 `ImportContext::source_path` 的源上下文 + Manager 挂载根的有界读取
 *    完成；内存来源不读任何文件，需要外链时由导入器返回 `MissingDependency`；
 *  - 外链读取带本次导入 thread_local 字节预算（`max_source_bytes` 扣除输入字节后的余量），逐文件扣减，
 *    超预算时把导入错误映射为 `OutOfBudget`；`new[]` 文件缓冲用 RAII 守卫释放，
 *    `std::vector` 拷贝抛出的 `std::bad_alloc` 由 `run_gltf_boundary` 转换为 `OutOfBudget` 且不泄漏；
 *  - 回调把导入器产出的中间数据构造成对应类型的 CPU 规范块并交给 `AssetBuilder::adopt_payload`，
 *    失败路径释放已分配的块，不留下部分对象；
 *  - 回调签名是 `noexcept` 的 ABI 边界：`std::bad_alloc` 转换为 `OutOfBudget`，其它异常转换为
 *    `InvalidData`，不让异常越过边界触发 `std::terminate`。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        // `new[]` 文件缓冲的 RAII 守卫：vector 拷贝抛出 std::bad_alloc 时也不泄漏原始缓冲
        struct ExternalReadBufferGuard
        {
            std::byte* bytes = nullptr;

            explicit ExternalReadBufferGuard(std::byte* buffer) noexcept
                : bytes(buffer)
            {
            }

            ~ExternalReadBufferGuard()
            {
                delete[] bytes;
            }

            ExternalReadBufferGuard(const ExternalReadBufferGuard&) = delete;
            ExternalReadBufferGuard& operator=(const ExternalReadBufferGuard&) = delete;
        };

        // 本次导入的外链预算（TU 私有线程本地状态：并发解析互不共享；每次顶层导入用 RAII 作用域复位）
        struct GltfExternalBudget
        {
            std::size_t     remaining   = 0;
            bool            active      = false;
            bool            exhausted   = false;
        };

        thread_local GltfExternalBudget g_gltf_external_budget{};

        struct GltfExternalBudgetScope
        {
            bool            previous_active     = false;
            std::size_t     previous_remaining  = 0;
            bool            previous_exhausted  = false;

            explicit GltfExternalBudgetScope(std::size_t budget) noexcept
            {
                previous_active = g_gltf_external_budget.active;
                previous_remaining = g_gltf_external_budget.remaining;
                previous_exhausted = g_gltf_external_budget.exhausted;
                g_gltf_external_budget.active = true;
                g_gltf_external_budget.remaining = budget;
                g_gltf_external_budget.exhausted = false;
            }

            ~GltfExternalBudgetScope()
            {
                g_gltf_external_budget.active = previous_active;
                g_gltf_external_budget.remaining = previous_remaining;
                g_gltf_external_budget.exhausted = previous_exhausted;
            }

            GltfExternalBudgetScope(const GltfExternalBudgetScope&) = delete;
            GltfExternalBudgetScope& operator=(const GltfExternalBudgetScope&) = delete;

            [[nodiscard]] bool is_exhausted() const noexcept
            {
                return g_gltf_external_budget.exhausted;
            }
        };

        std::size_t compute_gltf_external_budget(const void* user, const ImportContext& context) noexcept
        {
            const ManagerState* const state = static_cast<const ManagerState*>(user);
            if (state == nullptr)
            {
                return 0;
            }
            if (context.input.size >= state->max_source_bytes)
            {
                return 0;
            }
            return state->max_source_bytes - context.input.size;
        }

        // 把相对挂载根的路径交给已挂载根做有界读取（只读，不写旁车，不访问进程 CWD）
        std::optional<std::vector<std::byte>> read_gltf_external_file(void* context, std::string_view relative_path)
        {
            const ManagerState* const state = static_cast<const ManagerState*>(context);
            if (state == nullptr || state->mount_count == 0 || relative_path.empty())
            {
                return std::nullopt;
            }
            std::size_t limit = state->max_source_bytes;
            if (g_gltf_external_budget.active)
            {
                if (g_gltf_external_budget.exhausted)
                {
                    return std::nullopt;
                }
                if (g_gltf_external_budget.remaining < limit)
                {
                    limit = g_gltf_external_budget.remaining;
                }
            }
            for (std::uint32_t index = 0; index < state->mount_count; ++index)
            {
                const Storage::FileReadResult attempt = Storage::read_bounded_file(state->mounts[index].path,
                                                                                   relative_path, limit);
                if (attempt.status == Storage::FileReadStatus::Missing)
                {
                    continue;
                }
                if (attempt.status != Storage::FileReadStatus::Ok)
                {
                    if (attempt.status == Storage::FileReadStatus::OutOfBudget && g_gltf_external_budget.active)
                    {
                        g_gltf_external_budget.exhausted = true;
                    }
                    return std::nullopt;
                }
                const ExternalReadBufferGuard guard{ attempt.bytes };
                if (g_gltf_external_budget.active)
                {
                    if (attempt.size > g_gltf_external_budget.remaining)
                    {
                        g_gltf_external_budget.exhausted = true;
                        return std::nullopt;
                    }
                    g_gltf_external_budget.remaining -= attempt.size;
                }
                std::vector<std::byte> bytes;
                if (attempt.size > 0)
                {
                    bytes.assign(attempt.bytes, attempt.bytes + attempt.size);
                }
                return bytes;
            }
            return std::nullopt;
        }

        // 源上下文决定外链可读性：内存来源或没有源路径时不给读取回调（外链由导入器显式报 MissingDependency）
        MeshExternalReader make_gltf_external_reader(void* user, const ImportContext& context) noexcept
        {
            if (context.is_memory || context.source_path.empty() || user == nullptr)
            {
                return MeshExternalReader{};
            }
            MeshExternalReader reader{};
            reader.read_file = &read_gltf_external_file;
            reader.context = user;
            return reader;
        }

        // 把 CPU 规范块所有权交给 AssetBuilder；失败时调用方负责释放块
        AssetError adopt_block(AssetBuilder& builder, const CanonicalBlock& block) noexcept
        {
            if (block.owner == nullptr || block.data == nullptr || block.size == 0)
            {
                set_error_text("glTF 导入：规范块为空");
                return AssetError::InvalidData;
            }
            return builder.adopt_payload(block.owner, block.data, block.size, kCanonicalBlockAlignment,
                                         &destroy_canonical_block);
        }

        // noexcept 回调边界：把容器分配失败与其它异常转换为错误码，不让异常外泄
        template <typename Body>
        AssetError run_gltf_boundary(Body&& body) noexcept
        {
            try
            {
                return body();
            }
            catch (const std::bad_alloc&)
            {
                set_error_text("glTF 导入：内存分配失败");
                return AssetError::OutOfBudget;
            }
            catch (...)
            {
                set_error_text("glTF 导入：内部异常已在 ABI 边界隔离");
                return AssetError::InvalidData;
            }
        }

        GltfImportSource make_gltf_source(void* user, const ImportContext& context) noexcept
        {
            GltfImportSource source{};
            source.source_relative_path = context.is_memory ? std::string_view{} : context.source_path;
            source.external = make_gltf_external_reader(user, context);
            return source;
        }

        // ---- Mesh 回调 ----

        AssetError mesh_gltf_parse_common(void* user, const ImportContext& context, AssetBuilder& builder,
                                          bool merge_all) noexcept
        {
            return run_gltf_boundary([&]() -> AssetError
            {
                const GltfExternalBudgetScope budget_scope(compute_gltf_external_budget(user, context));
                GltfMeshImportOptions options{};
                options.merge_all_meshes = merge_all;
                options.select_variant = context.variant;
                Result<GltfMeshImportResult> imported = import_gltf_mesh(context.input, make_gltf_source(user, context),
                                                                        options);
                if (!imported)
                {
                    return budget_scope.is_exhausted() ? AssetError::OutOfBudget : imported.error();
                }
                Result<CanonicalBlock> block = build_mesh_block(imported.value().mesh);
                if (!block)
                {
                    return block.error();
                }
                const AssetError adopt_error = adopt_block(builder, block.value());
                if (adopt_error != AssetError::None)
                {
                    destroy_canonical_block(block.value().owner);
                }
                return adopt_error;
            });
        }

        AssetError mesh_gltf_v2_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            return mesh_gltf_parse_common(user, context, builder, false);
        }

        AssetError mesh_gltf_merge_v2_parse(void* user, const ImportContext& context,
                                            AssetBuilder& builder) noexcept
        {
            return mesh_gltf_parse_common(user, context, builder, true);
        }

        // ---- Model 回调 ----

        AssetError model_gltf_v2_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            return run_gltf_boundary([&]() -> AssetError
            {
                const GltfExternalBudgetScope budget_scope(compute_gltf_external_budget(user, context));
                GltfModelImportOptions options{};
                Result<GltfModelImportResult> imported = import_gltf_model(context.input,
                                                                           make_gltf_source(user, context), options);
                if (!imported)
                {
                    return budget_scope.is_exhausted() ? AssetError::OutOfBudget : imported.error();
                }
                Result<CanonicalBlock> block = build_model_block(imported.value().model);
                if (!block)
                {
                    return block.error();
                }
                const AssetError adopt_error = adopt_block(builder, block.value());
                if (adopt_error != AssetError::None)
                {
                    destroy_canonical_block(block.value().owner);
                }
                return adopt_error;
            });
        }

        // ---- Material 回调 ----

        AssetError material_gltf_v2_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            return run_gltf_boundary([&]() -> AssetError
            {
                const GltfExternalBudgetScope budget_scope(compute_gltf_external_budget(user, context));
                GltfMaterialImportOptions options{};
                options.select_variant = context.variant;
                Result<GltfMaterialImportResult> imported = import_gltf_material(context.input,
                                                                                 make_gltf_source(user, context),
                                                                                 options);
                if (!imported)
                {
                    return budget_scope.is_exhausted() ? AssetError::OutOfBudget : imported.error();
                }
                Result<CanonicalBlock> block = build_material_block(imported.value().material);
                if (!block)
                {
                    return block.error();
                }
                const AssetError adopt_error = adopt_block(builder, block.value());
                if (adopt_error != AssetError::None)
                {
                    destroy_canonical_block(block.value().owner);
                }
                return adopt_error;
            });
        }

        // ---- 探测回调 ----

        ProbeResult probe_gltf_json_cb(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return probe_gltf_json(prefix);
        }

        ProbeResult probe_glb_cb(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return probe_glb(prefix);
        }

        // ---- 注册辅助 ----

        struct GltfCodecSpec
        {
            std::string_view    type_key{};
            std::string_view    format_key{};
            std::string_view    codec_id{};
            std::string_view    extension{};
            ProbeFn             probe       = nullptr;
            ParseFn             parse       = nullptr;
        };

        inline constexpr GltfCodecSpec kGltfCodecSpecs[] =
        {
            { kTypeKeyMesh, kFormatGltfV2, kCodecGltfMeshV2, "gltf", &probe_gltf_json_cb, &mesh_gltf_v2_parse },
            { kTypeKeyMesh, kFormatGlbV2, kCodecGlbMeshV2, "glb", &probe_glb_cb, &mesh_gltf_v2_parse },
            { kTypeKeyMesh, kFormatGltfMergeV2, kCodecGltfMeshMergeV2, {}, nullptr, &mesh_gltf_merge_v2_parse },
            { kTypeKeyMesh, kFormatGlbMergeV2, kCodecGlbMeshMergeV2, {}, nullptr, &mesh_gltf_merge_v2_parse },
            { kTypeKeyModel, kFormatGltfV2, kCodecGltfModelV2, "gltf", &probe_gltf_json_cb, &model_gltf_v2_parse },
            { kTypeKeyModel, kFormatGlbV2, kCodecGlbModelV2, "glb", &probe_glb_cb, &model_gltf_v2_parse },
            { kTypeKeyMaterial, kFormatGltfV2, kCodecGltfMaterialV2, "gltf", &probe_gltf_json_cb, &material_gltf_v2_parse },
            { kTypeKeyMaterial, kFormatGlbV2, kCodecGlbMaterialV2, "glb", &probe_glb_cb, &material_gltf_v2_parse },
        };
    } // namespace

    AssetError register_builtin_gltf_formats(Registry& registry) noexcept
    {
        for (const GltfCodecSpec& spec : kGltfCodecSpecs)
        {
            CodecDesc desc{};
            desc.type_key = spec.type_key;
            desc.layout_key = kLayoutKeyDefault;
            desc.format_key = spec.format_key;
            desc.codec_id = spec.codec_id;
            desc.extension = spec.extension;
            desc.codec_version = 1;
            desc.schema_version = kBuiltinSchemaVersion;
            desc.alignment = kCanonicalBlockAlignment;
            desc.is_full_file = true;
            desc.user = nullptr;
            desc.probe = spec.probe;
            desc.parse = spec.parse;
            desc.deserialize = nullptr;
            desc.serialize = nullptr;
            desc.validate = nullptr;
            const AssetError error = registry_register_builtin_codec(registry, desc);
            if (error != AssetError::None)
            {
                return error;
            }
        }
        return AssetError::None;
    }

    bool is_builtin_gltf_codec_id(std::string_view codec_id) noexcept
    {
        for (const GltfCodecSpec& spec : kGltfCodecSpecs)
        {
            if (codec_id == spec.codec_id)
            {
                return true;
            }
        }
        return false;
    }
} // namespace ID::Asset::Detail
