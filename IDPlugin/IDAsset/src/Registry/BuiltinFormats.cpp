#include "Registry/BuiltinFormats.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetPayload.hpp"
#include "IDAsset/Types/Material.hpp"
#include "IDAsset/Types/Mesh.hpp"
#include "IDAsset/Types/Model.hpp"
#include "IDAssetLifeCycle.hpp"
#include "Import/Mesh/ImportCommon.hpp"
#include "Import/Mesh/MaterialPayload.hpp"
#include "Import/Mesh/MtlImport.hpp"
#include "Import/Mesh/ModelPayload.hpp"
#include "Import/Mesh/ObjImport.hpp"
#include "Import/Mesh/StlImport.hpp"
#include "Registry/Registry.hpp"
#include "Registry/GltfBuiltins.hpp"
#include "Registry/MediaBuiltins.hpp"
#include "Runtime/ManagerState.hpp"
#include "Storage/FileSource.hpp"
#include "Storage/Idas.hpp"
#include "Types/Mesh/CanonicalBlock.hpp"
#include "Types/Mesh/MeshCanonical.hpp"

/**
 *  IDAsset 内部：内置类型格式（Mesh / Model / Material）的注册与编解码回调实现。
 *
 *  - 源格式回调把外部字节交给私有导入器，再把中间数据构造成 CPU 规范块（真实对象寿命）交给
 *    `AssetBuilder::adopt_payload`；
 *  - IDAS 容器回调（mesh.v1 / model.v1 / material.v1）先完整解码并校验容器与载荷，再重建 CPU 规范块，
 *    绝不把文件字节直接暴露为修订载荷；写出时把 CPU 规范块验证/转换为磁盘 Schema v1 字节并封装成
 *    IDAS 默认文件；
 *  - 外链（OBJ `mtllib`、glTF buffer 与材质图像的相对路径）只经 `ImportContext::source_path` 的源上下文
 *    + 已挂载根的有界读取完成；内存来源没有基路径，不读任何文件，外链按解析器策略返回
 *    `MissingDependency`；
 *  - 所有失败路径释放已分配的临时块，不留下部分对象。
 */

namespace ID::Asset::Detail
{
    namespace
    {
        // `new[]` 文件缓冲的 RAII 守卫：拷贝过程中抛出 std::bad_alloc 时也不泄漏原始缓冲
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

        // 把相对挂载根的路径交给已挂载根做有界读取（只读，不写旁车，不访问进程 CWD）
        std::optional<std::vector<std::byte>> read_builtin_external_file(void* context, std::string_view relative_path)
        {
            const ManagerState* const state = static_cast<const ManagerState*>(context);
            if (state == nullptr || state->mount_count == 0 || relative_path.empty())
            {
                return std::nullopt;
            }
            const std::size_t max_bytes = state->max_source_bytes;
            for (std::uint32_t index = 0; index < state->mount_count; ++index)
            {
                const Storage::FileReadResult attempt = Storage::read_bounded_file(state->mounts[index].path,
                                                                                   relative_path, max_bytes);
                if (attempt.status == Storage::FileReadStatus::Missing)
                {
                    continue;
                }
                if (attempt.status != Storage::FileReadStatus::Ok)
                {
                    return std::nullopt;
                }
                const ExternalReadBufferGuard guard{ attempt.bytes };
                std::vector<std::byte> bytes;
                if (attempt.size > 0)
                {
                    bytes.assign(attempt.bytes, attempt.bytes + attempt.size);
                }
                return bytes;
            }
            return std::nullopt;
        }

        // 源上下文决定外链可读性：内存来源或没有源路径时不给读取回调（外链由解析器显式报 MissingDependency）
        MeshExternalReader make_external_reader(void* user, const ImportContext& context) noexcept
        {
            if (context.is_memory || context.source_path.empty() || user == nullptr)
            {
                return MeshExternalReader{};
            }
            MeshExternalReader reader{};
            reader.read_file = &read_builtin_external_file;
            reader.context = user;
            return reader;
        }

        // 把 CPU 规范块所有权交给 AssetBuilder；失败时调用方负责释放块
        AssetError adopt_block(AssetBuilder& builder, const CanonicalBlock& block) noexcept
        {
            if (block.owner == nullptr || block.data == nullptr || block.size == 0)
            {
                set_error_text("内置格式导入：规范块为空");
                return AssetError::InvalidData;
            }
            return builder.adopt_payload(block.owner, block.data, block.size, kCanonicalBlockAlignment,
                                         &destroy_canonical_block);
        }

        AssetError decode_builtin_idas(const ImportContext& context, std::string_view type_key,
                                       std::string_view layout_key, std::string_view format_key,
                                       IdasDecoded& out) noexcept
        {
            const AssetError decode_error = decode_idas_default_file(context.input, out);
            if (decode_error != AssetError::None)
            {
                return decode_error;
            }
            if (meta_text(out.meta.type_key) != type_key)
            {
                set_error_text("IDAS 容器：META 的 type 与请求类型不一致");
                return AssetError::TypeMismatch;
            }
            if (meta_text(out.meta.layout_key) != layout_key)
            {
                set_error_text("IDAS 容器：META 的 layout 与请求布局不一致");
                return AssetError::LayoutMismatch;
            }
            if (meta_text(out.meta.format_key) != format_key)
            {
                set_error_text("IDAS 容器：META 的 format 与请求载荷格式不一致");
                return AssetError::UnknownFormat;
            }
            if (out.schema_version != kBuiltinSchemaVersion)
            {
                set_error_text("IDAS 容器：schema_version 不受支持");
                return AssetError::UnsupportedVersion;
            }
            return AssetError::None;
        }

        AssetError write_builtin_idas(const SerializeContext& context, std::string_view type_key,
                                      std::string_view format_key, std::string_view layout_key, ByteView payload,
                                      AssetWriter& writer) noexcept
        {
            MetaRecord meta{};
            const AssetError meta_error = make_meta_record(type_key, format_key, layout_key, context.variant,
                                                           context.revision, nullptr, 0, meta);
            if (meta_error != AssetError::None)
            {
                set_error_text("内置格式写出：META 字段（键、变体或修订号）非法");
                return meta_error;
            }
            std::byte* bytes = nullptr;
            std::size_t size = 0;
            const AssetError build_error = build_idas_default_file(meta, kBuiltinSchemaVersion, context.asset_id,
                                                                   payload, bytes, size);
            if (build_error != AssetError::None)
            {
                set_error_text("内置格式写出：IDAS 默认容器封装失败");
                return build_error;
            }
            const AssetError write_error = writer.write(bytes, size);
            delete[] bytes;
            return write_error;
        }

        // ---- Mesh：IDAS 容器（mesh.v1） ----
        AssetError mesh_idas_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            IdasDecoded decoded{};
            const AssetError decode_error = decode_builtin_idas(context, kTypeKeyMesh, kLayoutKeyDefault,
                                                                kFormatMeshV1, decoded);
            if (decode_error != AssetError::None)
            {
                return decode_error;
            }
            const std::span<const std::byte> payload(decoded.payload.data, decoded.payload.size);
            Result<MeshData> decoded_mesh = decode_mesh_payload(payload);
            if (!decoded_mesh)
            {
                return decoded_mesh.error();
            }
            Result<CanonicalBlock> block = build_mesh_block(decoded_mesh.value());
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
        }

        AssetError mesh_idas_write(void* user, const SerializeContext& context, PayloadView payload,
                                   AssetWriter& writer) noexcept
        {
            (void)user;
            const std::span<const std::byte> bytes(static_cast<const std::byte*>(payload.data), payload.size);
            Result<MeshData> validated = decode_mesh_payload(bytes);
            if (!validated)
            {
                return validated.error();
            }
            // 从已校验的数据模型重新编码磁盘 Schema v1 载荷，不把 CPU 规范块字节原样复制进容器
            Result<std::vector<std::byte>> encoded = encode_mesh_payload(validated.value());
            if (!encoded)
            {
                return encoded.error();
            }
            return write_builtin_idas(context, kTypeKeyMesh, kFormatMeshV1, kLayoutKeyDefault,
                                      ByteView{ encoded.value().data(), encoded.value().size() }, writer);
        }

        // ---- Mesh：OBJ（obj.v1 / obj-merge.v1） ----
        AssetError parse_obj_mesh_payload(void* user, const ImportContext& context, AssetBuilder& builder,
                                          ObjObjectPolicy object_policy) noexcept
        {
            const MeshExternalReader external = make_external_reader(user, context);
            ObjImportOptions options{};
            options.object_policy = object_policy;
            const std::span<const std::byte> input(context.input.data, context.input.size);
            const std::string_view source_path = context.is_memory ? std::string_view{} : context.source_path;
            Result<ObjMeshImportResult> imported = import_obj_mesh(input, source_path, external, options);
            if (!imported)
            {
                return imported.error();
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
        }

        AssetError mesh_obj_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            return parse_obj_mesh_payload(user, context, builder, ObjObjectPolicy::RequireSingle);
        }

        AssetError mesh_obj_merge_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            return parse_obj_mesh_payload(user, context, builder, ObjObjectPolicy::MergeAll);
        }

        // ---- Mesh：STL（stl.v1 / stl-ascii.v1 / stl-binary.v1） ----
        AssetError parse_stl_mesh_payload(const ImportContext& context, AssetBuilder& builder,
                                          StlFormat format) noexcept
        {
            StlImportOptions options{};
            options.format = format;
            const std::span<const std::byte> input(context.input.data, context.input.size);
            Result<StlImportResult> imported = import_stl(input, options);
            if (!imported)
            {
                return imported.error();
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
        }

        AssetError mesh_stl_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            return parse_stl_mesh_payload(context, builder, StlFormat::Auto);
        }

        AssetError mesh_stl_ascii_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            return parse_stl_mesh_payload(context, builder, StlFormat::Ascii);
        }

        AssetError mesh_stl_binary_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            return parse_stl_mesh_payload(context, builder, StlFormat::Binary);
        }

        // ---- Model：IDAS 容器（model.v1） ----
        AssetError model_idas_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            IdasDecoded decoded{};
            const AssetError decode_error = decode_builtin_idas(context, kTypeKeyModel, kLayoutKeyDefault,
                                                                kFormatModelV1, decoded);
            if (decode_error != AssetError::None)
            {
                return decode_error;
            }
            const std::span<const std::byte> payload(decoded.payload.data, decoded.payload.size);
            Result<ModelData> decoded_model = decode_model_payload(payload);
            if (!decoded_model)
            {
                return decoded_model.error();
            }
            Result<CanonicalBlock> block = build_model_block(decoded_model.value());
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
        }

        AssetError model_idas_write(void* user, const SerializeContext& context, PayloadView payload,
                                    AssetWriter& writer) noexcept
        {
            (void)user;
            Result<ModelData> unpacked = unpack_model_block(payload.data, payload.size);
            if (!unpacked)
            {
                return unpacked.error();
            }
            Result<std::vector<std::byte>> encoded = encode_model_payload(unpacked.value());
            if (!encoded)
            {
                return encoded.error();
            }
            return write_builtin_idas(context, kTypeKeyModel, kFormatModelV1, kLayoutKeyDefault,
                                      ByteView{ encoded.value().data(), encoded.value().size() }, writer);
        }

        // ---- Model：OBJ（model.obj.v1 / 格式键 obj.v1） ----
        AssetError model_obj_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            const MeshExternalReader external = make_external_reader(user, context);
            ObjModelImportOptions options{};
            const std::span<const std::byte> input(context.input.data, context.input.size);
            const std::string_view source_path = context.is_memory ? std::string_view{} : context.source_path;
            Result<ObjModelImportResult> imported = import_obj_model(input, source_path, external, options);
            if (!imported)
            {
                return imported.error();
            }
            // 模型保留全部有面对象为节点；每节点网格几何由独立的 Mesh 资源承载，不进入 Model 载荷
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
        }

        // ---- Material：IDAS 容器（material.v1） ----
        AssetError material_idas_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            IdasDecoded decoded{};
            const AssetError decode_error = decode_builtin_idas(context, kTypeKeyMaterial, kLayoutKeyDefault,
                                                                kFormatMaterialV1, decoded);
            if (decode_error != AssetError::None)
            {
                return decode_error;
            }
            const std::span<const std::byte> payload(decoded.payload.data, decoded.payload.size);
            Result<MaterialData> decoded_material = decode_material_payload(payload);
            if (!decoded_material)
            {
                return decoded_material.error();
            }
            Result<CanonicalBlock> block = build_material_block(decoded_material.value());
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
        }

        AssetError material_idas_write(void* user, const SerializeContext& context, PayloadView payload,
                                       AssetWriter& writer) noexcept
        {
            (void)user;
            Result<MaterialData> unpacked = unpack_material_block(payload.data, payload.size);
            if (!unpacked)
            {
                return unpacked.error();
            }
            Result<std::vector<std::byte>> encoded = encode_material_payload(unpacked.value());
            if (!encoded)
            {
                return encoded.error();
            }
            return write_builtin_idas(context, kTypeKeyMaterial, kFormatMaterialV1, kLayoutKeyDefault,
                                      ByteView{ encoded.value().data(), encoded.value().size() }, writer);
        }

        // ---- Material：MTL（mtl.v1） ----
        AssetError material_mtl_read(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            MtlImportOptions options{};
            const std::span<const std::byte> input(context.input.data, context.input.size);
            const std::string_view source_path = context.is_memory ? std::string_view{} : context.source_path;
            Result<MtlImportResult> imported = import_mtl(input, source_path, options);
            if (!imported)
            {
                return imported.error();
            }

            std::vector<MaterialData>& materials = imported.value().materials;
            std::size_t selected_index = materials.size();
            if (context.variant.empty())
            {
                if (materials.size() != 1)
                {
                    set_error_text(materials.empty()
                        ? "MTL 导入：文件中没有材质定义"
                        : "MTL 导入：文件含多个材质，需用 SelectOptions::variant 指定材质名");
                    return AssetError::InvalidData;
                }
                selected_index = 0;
            }
            else
            {
                for (std::size_t index = 0; index < materials.size(); ++index)
                {
                    if (std::string_view(materials[index].name) == context.variant)
                    {
                        if (selected_index != materials.size())
                        {
                            set_error_text("MTL 导入：variant 匹配多个材质名");
                            return AssetError::InvalidData;
                        }
                        selected_index = index;
                    }
                }
                if (selected_index == materials.size())
                {
                    set_error_text("MTL 导入：未找到 variant 指定的材质名");
                    return AssetError::InvalidData;
                }
            }

            MaterialData selected = std::move(materials[selected_index]);
            Result<CanonicalBlock> block = build_material_block(selected);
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
        }

        // ---- 内置 auto 格式的有界前缀探测（STL / OBJ） ----
        //
        // 约定：
        //  - 只读调用方传入的有界前缀（最多 512 字节，可短于文件）与输入总字节数，无堆、无状态、
        //    可在工作线程调用；不解析完整文件，数值、索引与整体合法性由实际解析器完整判断；
        //  - 只有内置 auto 格式 codec（Mesh 的 `stl.v1`、Mesh/Model 的 `obj.v1`）注册 probe；
        //    `stl-ascii.v1` / `stl-binary.v1` / `obj-merge.v1` 不注册，只按显式格式键选择，
        //    不与 auto 选路争抢候选，也不影响显式格式的精确优先；
        //  - 二进制 STL 无后缀匹配要求声明三角数非零、含二进制字节、且受检精确满足
        //    `84 + 50 × N == 总字节数`；只让位于真实容器强标识 GLB（`glTF`）与 IDAS，不用
        //    PNG/JPEG/RIFF 一类无关签名作黑名单；首部写 `solid` 或 `{` 的二进制 STL 同样按结构识别；
        //  - ASCII STL / OBJ 只认完整行内的关键字证据，前缀截断的残行不作证据；前缀不足返回 None，
        //    由扩展名唯一内置默认候选的回退交给完整解析器；文本格式遇二进制字节返回 Reject；
        //  - 选路判定由 `probe_builtin_format_prefix` 统一给出强度，`ProbeFn` 适配回调保留
        //    仅前缀口径（总长度取 prefix.size），不改变公开 ABI。

        constexpr std::size_t kStlHeaderBytes       = 84u;
        constexpr std::size_t kStlRecordBytes       = 50u;
        constexpr std::size_t kStlCountOffset       = 80u;

        ID_FORCEINLINE std::uint32_t probe_read_u32_le(const std::byte* source) noexcept
        {
            return static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(source[0]))
                | (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(source[1])) << 8)
                | (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(source[2])) << 16)
                | (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(source[3])) << 24);
        }

        // 前缀是否含二进制标记字节（NUL、除 \t \n \r 外的控制字节、DEL）；纯文本交给文本格式识别
        bool probe_has_binary_byte(ByteView prefix) noexcept
        {
            for (std::size_t index = 0; index < prefix.size; ++index)
            {
                const unsigned int value = std::to_integer<std::uint8_t>(prefix.data[index]);
                if ((value < 0x20u && value != 0x09u && value != 0x0Au && value != 0x0Du) || value == 0x7Fu)
                {
                    return true;
                }
            }
            return false;
        }

        bool probe_has_utf8_bom(ByteView prefix) noexcept
        {
            return prefix.data != nullptr && prefix.size >= 3u
                && std::to_integer<std::uint8_t>(prefix.data[0]) == 0xEFu
                && std::to_integer<std::uint8_t>(prefix.data[1]) == 0xBBu
                && std::to_integer<std::uint8_t>(prefix.data[2]) == 0xBFu;
        }

        // 文本行视图：prefix 内以 '\n' 结束的行；prefix 覆盖整个输入时末行无换行也算完整行
        struct ProbeLine
        {
            const char* data    = nullptr;
            std::size_t length  = 0;
        };

        struct ProbeTextCursor
        {
            const char* data            = nullptr;
            std::size_t size            = 0;
            std::size_t offset          = 0;
            bool        is_whole_input  = false;
        };

        bool probe_next_line(ProbeTextCursor& cursor, ProbeLine& line) noexcept
        {
            while (cursor.offset < cursor.size)
            {
                std::size_t line_end = cursor.offset;
                while (line_end < cursor.size && cursor.data[line_end] != '\n')
                {
                    ++line_end;
                }
                if (line_end >= cursor.size && !cursor.is_whole_input)
                {
                    cursor.offset = cursor.size;
                    return false;           // 前缀截断的残行不构成证据
                }
                std::size_t begin = cursor.offset;
                cursor.offset = (line_end < cursor.size) ? (line_end + 1u) : cursor.size;
                while (begin < line_end && (cursor.data[begin] == ' ' || cursor.data[begin] == '\t'
                    || cursor.data[begin] == '\r'))
                {
                    ++begin;
                }
                while (line_end > begin && (cursor.data[line_end - 1u] == ' ' || cursor.data[line_end - 1u] == '\t'
                    || cursor.data[line_end - 1u] == '\r'))
                {
                    --line_end;
                }
                if (begin < line_end)
                {
                    line.data = cursor.data + begin;
                    line.length = line_end - begin;
                    return true;
                }
            }
            return false;
        }

        // 从一行的 offset 起取下一个空格/Tab 分隔记号，并推进 offset
        bool probe_next_token(ProbeLine line, std::size_t& offset, ProbeLine& token) noexcept
        {
            std::size_t position = offset;
            while (position < line.length && (line.data[position] == ' ' || line.data[position] == '\t'))
            {
                ++position;
            }
            if (position >= line.length)
            {
                offset = position;
                return false;
            }
            const std::size_t begin = position;
            while (position < line.length && line.data[position] != ' ' && line.data[position] != '\t')
            {
                ++position;
            }
            token.data = line.data + begin;
            token.length = position - begin;
            offset = position;
            return true;
        }

        ID_FORCEINLINE bool probe_token_is(ProbeLine token, std::string_view expected) noexcept
        {
            if (token.length != expected.size())
            {
                return false;
            }
            for (std::size_t index = 0; index < token.length; ++index)
            {
                if (token.data[index] != expected[index])
                {
                    return false;
                }
            }
            return true;
        }

        // 真实容器强标识：GLB 的 `glTF` 魔数与 IDAS 容器魔数；只用于让二进制 STL 让位，不作弱签名黑名单
        bool probe_has_container_magic(ByteView prefix) noexcept
        {
            constexpr std::uint8_t kGlbMagic[4] = { 0x67u, 0x6Cu, 0x54u, 0x46u };
            if (has_idas_magic(prefix))
            {
                return true;
            }
            if (prefix.data == nullptr || prefix.size < sizeof(kGlbMagic))
            {
                return false;
            }
            for (std::size_t index = 0; index < sizeof(kGlbMagic); ++index)
            {
                if (std::to_integer<std::uint8_t>(prefix.data[index]) != kGlbMagic[index])
                {
                    return false;
                }
            }
            return true;
        }

        // 二进制 STL：84 字节头 + 非空三角记录；受检精确核对 84 + 50 × N == 总字节数（前缀可短于文件，
        // 只读前缀内的头与计数）。零三角、长度不符、纯文本、GLB/IDAS 强标识或前缀不足都返回 None，
        // 由完整解析器与扩展名回退决定；首部写 `solid` 或 `{` 的合法二进制 STL 按同一结构证据命中。
        BuiltinProbeVerdict probe_stl_binary_prefix(ByteView prefix, std::size_t total_bytes) noexcept
        {
            if (prefix.data == nullptr || prefix.size < kStlHeaderBytes || total_bytes < kStlHeaderBytes)
            {
                return BuiltinProbeVerdict::None;
            }
            if (!probe_has_binary_byte(prefix) || probe_has_container_magic(prefix))
            {
                return BuiltinProbeVerdict::None;
            }
            const std::uint32_t triangle_count = probe_read_u32_le(prefix.data + kStlCountOffset);
            if (triangle_count == 0u)
            {
                return BuiltinProbeVerdict::None;
            }
            const std::uint64_t expected = static_cast<std::uint64_t>(kStlHeaderBytes)
                + static_cast<std::uint64_t>(kStlRecordBytes) * static_cast<std::uint64_t>(triangle_count);
            if (expected != static_cast<std::uint64_t>(total_bytes))
            {
                return BuiltinProbeVerdict::None;
            }
            return BuiltinProbeVerdict::Match;
        }

        // ASCII STL 骨架（solid → facet normal → outer loop → vertex… → endloop → endfacet → endsolid）；
        // 关键字证据必须落在完整行内，数值合法性与闭合由解析器判断
        BuiltinProbeVerdict probe_stl_ascii_prefix(ByteView prefix, std::size_t total_bytes) noexcept
        {
            if (prefix.data == nullptr || prefix.size == 0 || probe_has_binary_byte(prefix))
            {
                return BuiltinProbeVerdict::None;
            }
            ProbeTextCursor cursor{};
            cursor.data = reinterpret_cast<const char*>(prefix.data);
            cursor.size = prefix.size;
            cursor.is_whole_input = prefix.size >= total_bytes;
            if (probe_has_utf8_bom(prefix))
            {
                cursor.offset = 3u;
            }

            enum class State : std::uint8_t
            {
                BlockStart = 0,
                AfterSolid,
                AfterFacet,
                Vertices,
                AfterEndLoop,
            };

            State state = State::BlockStart;
            bool saw_solid = false;
            bool saw_facet = false;
            bool saw_vertex = false;
            ProbeLine line{};
            while (probe_next_line(cursor, line))
            {
                std::size_t offset = 0;
                ProbeLine keyword{};
                if (!probe_next_token(line, offset, keyword))
                {
                    continue;
                }
                switch (state)
                {
                case State::BlockStart:
                    if (!probe_token_is(keyword, "solid"))
                    {
                        return BuiltinProbeVerdict::None;
                    }
                    saw_solid = true;
                    state = State::AfterSolid;
                    break;
                case State::AfterSolid:
                    if (probe_token_is(keyword, "endsolid"))
                    {
                        state = State::BlockStart;
                        break;
                    }
                    {
                        ProbeLine normal{};
                        if (!probe_token_is(keyword, "facet") || !probe_next_token(line, offset, normal)
                            || !probe_token_is(normal, "normal"))
                        {
                            return BuiltinProbeVerdict::None;
                        }
                    }
                    saw_facet = true;
                    state = State::AfterFacet;
                    break;
                case State::AfterFacet:
                    {
                        ProbeLine loop{};
                        if (!probe_token_is(keyword, "outer") || !probe_next_token(line, offset, loop)
                            || !probe_token_is(loop, "loop"))
                        {
                            return BuiltinProbeVerdict::None;
                        }
                    }
                    state = State::Vertices;
                    break;
                case State::Vertices:
                    if (probe_token_is(keyword, "vertex"))
                    {
                        saw_vertex = true;
                        break;
                    }
                    if (!probe_token_is(keyword, "endloop"))
                    {
                        return BuiltinProbeVerdict::None;
                    }
                    state = State::AfterEndLoop;
                    break;
                case State::AfterEndLoop:
                    if (!probe_token_is(keyword, "endfacet"))
                    {
                        return BuiltinProbeVerdict::None;
                    }
                    state = State::AfterSolid;
                    break;
                }
            }
            return (saw_solid && saw_facet && saw_vertex) ? BuiltinProbeVerdict::Match : BuiltinProbeVerdict::None;
        }

        // STL auto 格式探测：ASCII 骨架与二进制结构互斥分支，命中其一即 Match（反证都按 None 交给解析器）
        BuiltinProbeVerdict probe_stl_prefix(ByteView prefix, std::size_t total_bytes) noexcept
        {
            if (probe_stl_ascii_prefix(prefix, total_bytes) == BuiltinProbeVerdict::Match)
            {
                return BuiltinProbeVerdict::Match;
            }
            return probe_stl_binary_prefix(prefix, total_bytes);
        }

        bool probe_is_obj_statement_keyword(ProbeLine token) noexcept
        {
            constexpr std::string_view kObjKeywords[] = {
                "v", "vt", "vn", "f", "o", "g", "s", "usemtl", "mtllib",
            };
            for (const std::string_view keyword : kObjKeywords)
            {
                if (probe_token_is(token, keyword))
                {
                    return true;
                }
            }
            return false;
        }

        // 文本 OBJ：无二进制字节、跳过空行与 `#` 注释后首个关键语句属于 OBJ 核心语句，且前缀内至少
        // 出现一条完整行内的 `v` 顶点语句；数值、索引与面语法由解析器完整判断，首句未知按 None 保守
        // 处理（不误认，也不阻止扩展名唯一内置默认候选交给完整解析器），二进制字节返回 Reject。
        BuiltinProbeVerdict probe_obj_prefix(ByteView prefix, std::size_t total_bytes) noexcept
        {
            if (prefix.data == nullptr || prefix.size == 0)
            {
                return BuiltinProbeVerdict::None;
            }
            if (probe_has_binary_byte(prefix))
            {
                return BuiltinProbeVerdict::Reject;
            }
            ProbeTextCursor cursor{};
            cursor.data = reinterpret_cast<const char*>(prefix.data);
            cursor.size = prefix.size;
            cursor.is_whole_input = prefix.size >= total_bytes;
            if (probe_has_utf8_bom(prefix))
            {
                cursor.offset = 3u;
            }

            bool saw_statement = false;
            bool saw_vertex = false;
            ProbeLine line{};
            while (probe_next_line(cursor, line))
            {
                if (line.data[0] == '#')
                {
                    continue;
                }
                std::size_t offset = 0;
                ProbeLine keyword{};
                if (!probe_next_token(line, offset, keyword))
                {
                    continue;
                }
                if (!saw_statement)
                {
                    if (!probe_is_obj_statement_keyword(keyword))
                    {
                        return BuiltinProbeVerdict::None;
                    }
                    saw_statement = true;
                }
                if (probe_token_is(keyword, "v"))
                {
                    saw_vertex = true;
                }
            }
            return (saw_statement && saw_vertex) ? BuiltinProbeVerdict::Match : BuiltinProbeVerdict::None;
        }

        // ProbeFn 适配（公开回调签名不含总长度）：以 prefix.size 作为已知总长度做前缀判定；
        // ManagerLoad 选路改走 `probe_builtin_format_prefix` 传入真实总长度，不改变公开 ABI
        ProbeResult probe_stl_cb(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return probe_stl_prefix(prefix, prefix.size) == BuiltinProbeVerdict::Match
                ? ProbeResult::Match : ProbeResult::NoMatch;
        }

        ProbeResult probe_obj_cb(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return probe_obj_prefix(prefix, prefix.size) == BuiltinProbeVerdict::Match
                ? ProbeResult::Match : ProbeResult::NoMatch;
        }

        // ---- 注册辅助 ----
        AssetError register_codec_record(Registry& registry, std::string_view type_key, std::string_view format_key,
                                         std::string_view codec_id, std::string_view extension, ProbeFn probe,
                                         ParseFn parse, DeserializeFn deserialize, SerializeFn serialize) noexcept
        {
            CodecDesc desc{};
            desc.type_key = type_key;
            desc.layout_key = kLayoutKeyDefault;
            desc.format_key = format_key;
            desc.codec_id = codec_id;
            desc.extension = extension;
            desc.codec_version = 1;
            desc.schema_version = kBuiltinSchemaVersion;
            desc.alignment = kCanonicalBlockAlignment;
            desc.is_full_file = true;
            desc.user = nullptr;
            desc.probe = probe;
            desc.parse = parse;
            desc.deserialize = deserialize;
            desc.serialize = serialize;
            return registry_register_builtin_codec(registry, desc);
        }
    } // namespace

    BuiltinProbeVerdict probe_builtin_format_prefix(std::string_view codec_id, ProbeFn probe,
        ByteView prefix, std::size_t total_bytes) noexcept
    {
        if (codec_id == kCodecStlV1)
        {
            return probe_stl_prefix(prefix, total_bytes);
        }
        if (codec_id == kCodecObjV1 || codec_id == kCodecModelObjV1)
        {
            return probe_obj_prefix(prefix, total_bytes);
        }
        if (probe == nullptr)
        {
            return BuiltinProbeVerdict::None;
        }
        if (probe(nullptr, prefix) != ProbeResult::Match)
        {
            return BuiltinProbeVerdict::None;
        }
        // glTF JSON 的 `{` 只是弱前缀标识；GLB 魔数与其余内置 probe 命中按强证据处理
        if (codec_id == kCodecGltfMeshV2 || codec_id == kCodecGltfModelV2 || codec_id == kCodecGltfMaterialV2)
        {
            return BuiltinProbeVerdict::WeakMatch;
        }
        return BuiltinProbeVerdict::Match;
    }

    AssetError register_builtin_mesh_formats(Registry& registry) noexcept
    {
        AssetError error = register_codec_record(registry, kTypeKeyMesh, kFormatMeshV1, kCodecMeshV1, {},
            nullptr, nullptr, &mesh_idas_read, &mesh_idas_write);
        if (error != AssetError::None)
        {
            return error;
        }
        error = register_codec_record(registry, kTypeKeyMesh, kFormatObjV1, kCodecObjV1, "obj",
            &probe_obj_cb, &mesh_obj_read, nullptr, nullptr);
        if (error != AssetError::None)
        {
            return error;
        }
        error = register_codec_record(registry, kTypeKeyMesh, kFormatObjMergeV1, kCodecObjMergeV1, {},
            nullptr, &mesh_obj_merge_read, nullptr, nullptr);
        if (error != AssetError::None)
        {
            return error;
        }
        error = register_codec_record(registry, kTypeKeyMesh, kFormatStlV1, kCodecStlV1, "stl",
            &probe_stl_cb, &mesh_stl_read, nullptr, nullptr);
        if (error != AssetError::None)
        {
            return error;
        }
        error = register_codec_record(registry, kTypeKeyMesh, kFormatStlAsciiV1, kCodecStlAsciiV1, {},
            nullptr, &mesh_stl_ascii_read, nullptr, nullptr);
        if (error != AssetError::None)
        {
            return error;
        }
        return register_codec_record(registry, kTypeKeyMesh, kFormatStlBinaryV1, kCodecStlBinaryV1, {},
            nullptr, &mesh_stl_binary_read, nullptr, nullptr);
    }

    AssetError register_builtin_model_formats(Registry& registry) noexcept
    {
        AssetError error = register_codec_record(registry, kTypeKeyModel, kFormatModelV1, kCodecModelV1, {},
            nullptr, nullptr, &model_idas_read, &model_idas_write);
        if (error != AssetError::None)
        {
            return error;
        }
        return register_codec_record(registry, kTypeKeyModel, kFormatObjV1, kCodecModelObjV1, "obj",
            &probe_obj_cb, &model_obj_read, nullptr, nullptr);
    }

    AssetError register_builtin_material_formats(Registry& registry) noexcept
    {
        AssetError error = register_codec_record(registry, kTypeKeyMaterial, kFormatMaterialV1, kCodecMaterialV1, {},
            nullptr, nullptr, &material_idas_read, &material_idas_write);
        if (error != AssetError::None)
        {
            return error;
        }
        return register_codec_record(registry, kTypeKeyMaterial, kFormatMtlV1, kCodecMtlV1, "mtl",
            nullptr, &material_mtl_read, nullptr, nullptr);
    }

    namespace
    {
        // 冷路径诊断：把内置格式族名与首个错误码写进本线程错误文本（不格式化、不取日志器）
        void set_builtin_registrar_error(const char* family, AssetError error) noexcept
        {
            constexpr std::size_t kTextCapacity = 256;
            char text[kTextCapacity] = {};
            std::size_t length = 0;
            const auto append = [&](const char* part) noexcept
            {
                if (part == nullptr)
                {
                    return;
                }
                while (*part != '\0' && length + 1 < kTextCapacity)
                {
                    text[length] = *part;
                    ++length;
                    ++part;
                }
                text[length] = '\0';
            };
            append("ID::Asset::registry_initialize: 内置格式注册失败（");
            append(family);
            append("）：");
            append(asset_error_name(error));
            set_error_text(text);
        }
    } // namespace

    AssetError register_builtin_formats(Registry& registry) noexcept
    {
        // 固定内置格式注册表：每个已交付格式族一项；新增格式在此追加，不引入静态注册或全局状态
        struct BuiltinRegistrarEntry
        {
            const char*             family      = "";
            BuiltinFormatRegistrar  registrar   = nullptr;
        };
        const BuiltinRegistrarEntry registrars[] = {
            { "Mesh", &register_builtin_mesh_formats },
            { "Model", &register_builtin_model_formats },
            { "Material", &register_builtin_material_formats },
            { "glTF", &register_builtin_gltf_formats },
            { "Media", &register_media_builtins },
        };
        for (const BuiltinRegistrarEntry& entry : registrars)
        {
            const AssetError error = entry.registrar(registry);
            if (error != AssetError::None)
            {
                set_builtin_registrar_error(entry.family, error);
                return error;
            }
        }
        return AssetError::None;
    }

    std::string_view builtin_idas_format_key(std::string_view type_key) noexcept
    {
        if (type_key == kTypeKeyMesh)
        {
            return kFormatMeshV1;
        }
        if (type_key == kTypeKeyModel)
        {
            return kFormatModelV1;
        }
        if (type_key == kTypeKeyMaterial)
        {
            return kFormatMaterialV1;
        }
        return {};
    }

    bool is_builtin_idas_codec(std::string_view codec_id) noexcept
    {
        return codec_id == kCodecMeshV1 || codec_id == kCodecModelV1 || codec_id == kCodecMaterialV1;
    }

    bool is_builtin_format_codec_id(std::string_view codec_id) noexcept
    {
        if (is_builtin_gltf_codec_id(codec_id))
        {
            return true;
        }
        const std::string_view known[] = {
            kCodecMeshV1, kCodecModelV1, kCodecMaterialV1, kCodecObjV1, kCodecObjMergeV1, kCodecStlV1,
            kCodecStlAsciiV1, kCodecStlBinaryV1, kCodecModelObjV1, kCodecMtlV1,
        };
        for (const std::string_view candidate : known)
        {
            if (codec_id == candidate)
            {
                return true;
            }
        }
        return false;
    }

    void bind_builtin_format_context(Registry& registry, ManagerState* state) noexcept
    {
        if (registry.codecs == nullptr)
        {
            return;
        }
        for (std::uint32_t index = 0; index < registry.codec_count; ++index)
        {
            CodecRecord& record = registry.codecs[index];
            if (record.used && is_builtin_format_codec_id(record.codec_id))
            {
                record.user = state;
            }
        }
    }
} // namespace ID::Asset::Detail
