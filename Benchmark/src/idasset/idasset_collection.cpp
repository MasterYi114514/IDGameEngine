#include "idasset/idasset_collection.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "IDAsset.hpp"
#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Codec/AssetMeshBuild.hpp"
#include "IDAsset/Codec/AssetPolicy.hpp"
#include "IDAsset/Codec/AssetRegistry.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Core/AssetType.hpp"
#include "IDAsset/Runtime/AssetByteLease.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/LoadOptions.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"
#include "IDAsset/Storage/AssetCatalog.hpp"
#include "IDAsset/Storage/AssetCollection.hpp"
#include "IDAsset/Storage/AssetFormat.hpp"
#include "IDAsset/Storage/AssetPackage.hpp"
#include "IDAsset/Storage/AssetSource.hpp"
#include "IDAsset/Storage/AssetStreaming.hpp"
#include "IDAsset/Types/Blob.hpp"
#include "IDAsset/Types/Mesh.hpp"
#include "IDAsset/Types/Text.hpp"
#include "benchmark_support.hpp"
#include "idasset/idasset_test_support.hpp"

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#endif

/**
 *  IDAsset 集合与分块流送正确性用例（公开头 `AssetCollection.hpp` / `AssetStreaming.hpp`，
 *  连同 `AssetManager`、`AssetCatalog`、`AssetPackage`、`AssetSource` 与静态策略公开面）。
 *
 *  纪律：只经公开接口断言，不使用私有头、不读私有状态；夹具与导出产物全部在构建注入的临时目录运行时生成；
 *  每个用例自包含（自带干净会话）、失败由 `Check` / `Uncovered` / `Skip` 收集，不终止进程；
 *  控制台与报告只经测试公共设施输出（子进程入口按既有 catalog 子进程口径写捕获文件）。
 */

namespace ID::Bench
{
    struct PackedVertex
    {
        float position[3] = { 0.0f, 0.0f, 0.0f };
        float texcoord[2] = { 0.0f, 0.0f };
    };

    static_assert(std::is_trivially_copyable_v<PackedVertex>, "PackedVertex 必须可平凡复制");
    static_assert(sizeof(PackedVertex) == sizeof(float) * 5, "PackedVertex 只含三个位置分量与两个纹理分量且无填充");

    struct PackedMeshTag
    {
    };

    struct PackedMeshView
    {
        std::span<const PackedVertex> vertices{};
    };

    static_assert(std::is_trivially_copyable_v<PackedMeshView>, "PackedMeshView 必须可平凡复制");

    namespace CollectionDetail
    {
        inline constexpr std::uint16_t      kPackedLayoutIndex    = 1;                  // 内置 Mesh 默认布局 0 之后的注册布局索引
        inline constexpr std::string_view   kPackedLayoutKey      = "packed.vertex.v1";
    } // namespace CollectionDetail
} // namespace ID::Bench

namespace ID::Asset
{
    template <>
    struct AssetTraits<ID::Bench::PackedMeshTag>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = AssetType::Mesh;
        static inline constexpr std::uint16_t  kLayoutIndex = ID::Bench::CollectionDetail::kPackedLayoutIndex;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = ID::Bench::PackedMeshView;

        static View make_view(const void* data, std::size_t size) noexcept
        {
            if (data == nullptr || size == 0 || (size % sizeof(ID::Bench::PackedVertex)) != 0)
            {
                return View{};
            }
            return View{ std::span<const ID::Bench::PackedVertex>(
                static_cast<const ID::Bench::PackedVertex*>(data), size / sizeof(ID::Bench::PackedVertex)) };
        }
    };

    static_assert(IsAssetType<ID::Bench::PackedMeshTag>, "AssetTraits<PackedMeshTag> 接线不完整");
} // namespace ID::Asset

namespace
{
    namespace IdAssetTest = ID::Bench::IdAssetTest;

    using ID::Asset::AssetByteLease;
    using ID::Asset::AssetCatalog;
    using ID::Asset::AssetChunkLease;
    using ID::Asset::AssetError;
    using ID::Asset::AssetHandle;
    using ID::Asset::AssetId;
    using ID::Asset::AssetIdHex;
    using ID::Asset::AssetLease;
    using ID::Asset::AssetManager;
    using ID::Asset::AssetPackage;
    using ID::Asset::AssetPackageEntry;
    using ID::Asset::AssetPackageWriteEntry;
    using ID::Asset::AssetSource;
    using ID::Asset::AssetStreaming;
    using ID::Asset::AssetType;
    using ID::Asset::Blob;
    using ID::Asset::Mesh;
    using ID::Asset::MeshView;
    using ID::Asset::CatalogDependency;
    using ID::Asset::CatalogEntry;
    using ID::Asset::CatalogRecord;
    using ID::Asset::CatalogRecordDependency;
    using ID::Asset::CollectionClosureMember;
    using ID::Asset::CollectionClosureOptions;
    using ID::Asset::CollectionExportedEntry;
    using ID::Asset::CollectionExportItem;
    using ID::Asset::CollectionExportSummary;
    using ID::Asset::CollectionReference;
    using ID::Asset::CollectionReferenceKind;
    using ID::Asset::CollectionStorage;
    using ID::Asset::AssetCollectionClosure;
    using ID::Asset::AssetCollectionMount;
    using ID::Asset::SaveOptions;
    using ID::Asset::SelectOptions;
    using ID::Asset::StreamingBaseInfo;
    using ID::Asset::StreamingChunkDesc;
    using ID::Asset::StreamingOptions;
    using ID::Asset::StreamingStats;
    using ID::Asset::StreamingUpdateResult;
    using ID::Asset::Text;
    using ID::Asset::asset_error_name;
    using ID::Asset::format_asset_id_hex;
    using ID::Bench::Check;
    using ID::Bench::ReportLine;
    using ID::Bench::Skip;
    using ID::Bench::TempPath;
    using ID::Bench::Uncovered;

    using ID::Bench::PackedVertex;

    constexpr const char* kRedirectUnavailable =
        "环境不适用：StdoutRedirect 无法建立（非 Windows 平台未实现），生命周期入口的 IDLog 终端日志无法与报告输出分离";

    constexpr const char* kRootContent          = "collection-root-payload";
    constexpr const char* kDepContent           = "collection-dep-text";
    constexpr const char* kOrphanContent        = "collection-orphan-payload";
    constexpr const char* kSecondRootContent    = "collection-root-c";
    constexpr const char* kConflictContent      = "collection-root-a-v2";
    constexpr const char* kRollbackContent      = "collection-root-d";
    constexpr const char* kChildRootContent     = "collection-child-root";
    constexpr const char* kChildDepContent      = "collection-child-dep";
    constexpr const char* kDerivedRootContent   = "collection-derived-root";
    constexpr const char* kDerivedDepContent    = "collection-derived-dep";

    constexpr const char* kChildExportDir       = "idasset/collection/child/export";
    constexpr const char* kChildCapturePath     = "idasset/collection/child/capture.log";

    constexpr AssetId make_asset_id(std::uint8_t tag) noexcept
    {
        AssetId id{};
        id.bytes[0] = tag;
        id.bytes[ID::Asset::kAssetIdBytes - 1] = static_cast<std::uint8_t>(tag ^ 0x5Au);
        return id;
    }

    constexpr AssetId kIdRootA          = make_asset_id(0x31);
    constexpr AssetId kIdHardB          = make_asset_id(0x32);
    constexpr AssetId kIdSoftC          = make_asset_id(0x33);
    constexpr AssetId kIdRootC          = make_asset_id(0x34);
    constexpr AssetId kIdRootD          = make_asset_id(0x35);
    constexpr AssetId kIdOrphan         = make_asset_id(0x36);
    constexpr AssetId kIdCycleX         = make_asset_id(0x41);
    constexpr AssetId kIdCycleY         = make_asset_id(0x42);
    constexpr AssetId kIdMissing        = make_asset_id(0x43);
    constexpr AssetId kIdMismatch       = make_asset_id(0x44);
    constexpr AssetId kIdTomb           = make_asset_id(0x45);
    constexpr AssetId kIdInvalid        = make_asset_id(0x46);
    constexpr AssetId kIdHeaderMismatch = make_asset_id(0x47);
    constexpr AssetId kIdTombBadType    = make_asset_id(0x48);
    constexpr AssetId kIdTombBadPath    = make_asset_id(0x49);
    constexpr AssetId kIdChildRoot      = make_asset_id(0x51);
    constexpr AssetId kIdChildDep       = make_asset_id(0x52);
    constexpr AssetId kIdChildSoft      = make_asset_id(0x53);
    constexpr AssetId kStreamAssetId    = make_asset_id(0x71);

    // ---- 会话与文件辅助 ----

    bool begin_or_skip(const char* skip_name) noexcept
    {
        bool redirected = false;
        if (IdAssetTest::begin_session(redirected))
        {
            return true;
        }
        if (!redirected)
        {
            Skip(skip_name, kRedirectUnavailable);
        }
        else
        {
            Check(false, std::string(skip_name) + ".init",
                  IdAssetTest::with_last_error("前置：干净会话 init() 应返回 true，未建立可运行会话"));
        }
        return false;
    }

    bool end_session_checked(const char* check_name) noexcept
    {
        bool redirected = false;
        const bool ok = IdAssetTest::end_session(redirected);
        if (!redirected)
        {
            Skip(check_name, kRedirectUnavailable);
        }
        else
        {
            Check(ok, check_name, "收尾：静默 shutdown() 应完成关闭（无残留外部租约）");
        }
        return ok;
    }

    bool reset_directory(const std::string& path) noexcept
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
        error.clear();
        std::filesystem::create_directories(path, error);
        error.clear();
        return std::filesystem::is_directory(path, error);
    }

    bool ensure_directory(const std::string& path) noexcept
    {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        error.clear();
        return std::filesystem::is_directory(path, error);
    }

    bool file_exists(const std::string& path) noexcept
    {
        std::error_code error;
        return std::filesystem::is_regular_file(path, error);
    }

    bool write_binary_file(const std::string& path, const void* data, std::size_t size) noexcept
    {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream.is_open())
        {
            return false;
        }
        if (size != 0)
        {
            stream.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        }
        stream.close();
        return !stream.fail();
    }

    bool write_text_file(const std::string& path, std::string_view text) noexcept
    {
        return write_binary_file(path, text.data(), text.size());
    }

    std::string read_binary_file(const std::string& path) noexcept
    {
        std::ifstream stream(path, std::ios::binary);
        if (!stream.is_open())
        {
            return std::string();
        }
        return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }

    bool bytes_equal(std::span<const std::byte> bytes, std::string_view expected) noexcept
    {
        return bytes.size() == expected.size()
            && (bytes.empty() || std::memcmp(bytes.data(), expected.data(), bytes.size()) == 0);
    }

    bool bytes_equal(std::span<const std::byte> lhs, std::span<const std::byte> rhs) noexcept
    {
        return lhs.size() == rhs.size() && (lhs.empty() || std::memcmp(lhs.data(), rhs.data(), lhs.size()) == 0);
    }

    template <typename T>
    void check_error_of(const ID::Asset::Result<T>& result, AssetError expected, const char* name,
                        const char* detail) noexcept
    {
        const bool ok = !result && result.error() == expected;
        Check(ok, name, std::string(detail) + "；期望 " + asset_error_name(expected) + "，实际 "
            + asset_error_name(result.error()));
    }

    void copy_text(char* destination, std::size_t capacity, const char* text) noexcept
    {
        if (destination == nullptr || capacity == 0 || text == nullptr)
        {
            return;
        }
        std::size_t length = 0;
        while (text[length] != '\0' && (length + 1) < capacity)
        {
            destination[length] = text[length];
            ++length;
        }
        destination[length] = '\0';
    }

    std::string entry_path_for(const AssetId& asset_id)
    {
        const AssetIdHex hex = format_asset_id_hex(asset_id);
        std::string path(hex.text);
        path += ".idasset";
        return path;
    }

    struct LoadedHandle
    {
        AssetHandle handle{};
        bool        ok      = false;
    };

    LoadedHandle load_blob_handle(std::string_view content) noexcept
    {
        LoadedHandle out{};
        const std::span<const std::byte> bytes = std::as_bytes(std::span<const char>(content.data(), content.size()));
        auto loaded = AssetManager::instance().load_memory<Blob>(bytes);
        if (!loaded)
        {
            return out;
        }
        AssetLease<Blob> lease = std::move(loaded).value();
        out.handle = lease.handle();
        lease.reset();
        out.ok = true;
        return out;
    }

    LoadedHandle load_text_handle(std::string_view content) noexcept
    {
        LoadedHandle out{};
        const std::span<const std::byte> bytes = std::as_bytes(std::span<const char>(content.data(), content.size()));
        auto loaded = AssetManager::instance().load_memory<Text>(bytes);
        if (!loaded)
        {
            return out;
        }
        AssetLease<Text> lease = std::move(loaded).value();
        out.handle = lease.handle();
        lease.reset();
        out.ok = true;
        return out;
    }

    CollectionExportItem make_item(const char* temp_key, AssetHandle handle, const char* type_key,
        const char* layout_key, const char* format_key, std::uint32_t revision, const AssetId* stable_id,
        bool has_embedded) noexcept
    {
        CollectionExportItem item{};
        item.temp_key = temp_key;
        item.handle = handle;
        item.type_key = type_key;
        item.layout_key = layout_key;
        item.format_key = format_key;
        item.revision = revision;
        if (stable_id != nullptr)
        {
            item.stable_id = *stable_id;
        }
        item.has_embedded_references = has_embedded;
        return item;
    }

    CollectionReference make_reference(const char* owner_temp_key, const char* target_temp_key,
        const AssetId& target_id, const char* target_type_key, bool is_hard,
        CollectionReferenceKind kind) noexcept
    {
        CollectionReference reference{};
        reference.owner_temp_key = owner_temp_key;
        if (target_temp_key != nullptr)
        {
            reference.target_temp_key = target_temp_key;
        }
        reference.target_id = target_id;
        reference.target_type_key = target_type_key;
        reference.is_hard = is_hard;
        reference.kind = kind;
        return reference;
    }

    ID::Asset::Result<CollectionExportSummary> call_export(std::string_view directory,
        const CollectionExportItem* items, std::size_t item_count,
        const CollectionReference* references, std::size_t reference_count,
        const std::string_view* roots, std::size_t root_count,
        CollectionExportedEntry* out_entries, std::size_t out_count) noexcept
    {
        return ID::Asset::export_collection(directory,
            std::span<const CollectionExportItem>(items, item_count),
            std::span<const CollectionReference>(references, reference_count),
            std::span<const std::string_view>(roots, root_count),
            std::span<CollectionExportedEntry>(out_entries, out_count));
    }

    CatalogRecord make_catalog_record(const AssetId& id, const char* type_key, const char* format_key,
        const char* layout_key, const char* relative_path, std::uint32_t revision, bool is_tombstone)
    {
        CatalogRecord record{};
        record.asset_id = id;
        record.revision = revision;
        record.is_tombstone = is_tombstone;
        if (type_key != nullptr)
        {
            copy_text(record.type_key, sizeof(record.type_key), type_key);
        }
        if (format_key != nullptr)
        {
            copy_text(record.format_key, sizeof(record.format_key), format_key);
        }
        if (layout_key != nullptr)
        {
            copy_text(record.layout_key, sizeof(record.layout_key), layout_key);
        }
        if (relative_path != nullptr)
        {
            copy_text(record.relative_path, sizeof(record.relative_path), relative_path);
        }
        return record;
    }

    void add_catalog_dependency(CatalogRecord& record, const AssetId& target_id, const char* type_key,
        bool is_hard) noexcept
    {
        if (record.dependency_count >= ID::Asset::kMaxDependencies)
        {
            return;
        }
        CatalogRecordDependency& dependency = record.dependencies[record.dependency_count];
        dependency.asset_id = target_id;
        dependency.is_hard = is_hard;
        copy_text(dependency.type_key, sizeof(dependency.type_key), type_key);
        ++record.dependency_count;
    }

    // ---- PackedMesh 静态策略与策略状态（只在本 TU 使用） ----

    struct PackedPolicyState
    {
        bool    source_parse_ok         = false;
        bool    saw_source_context      = false;
        bool    serialize_saw_revision  = false;
        bool    deserialize_ok          = false;
        bool    saw_file_context        = false;
    };

    PackedPolicyState g_packed_state{};

    void append_u32_le(std::vector<std::byte>& out, std::uint32_t value)
    {
        for (std::uint32_t shift = 0; shift < 32; shift += 8)
        {
            out.push_back(static_cast<std::byte>((value >> shift) & 0xFFu));
        }
    }

    std::uint32_t read_u32_le(const std::byte* data) noexcept
    {
        std::uint32_t value = 0;
        for (std::uint32_t index = 0; index < 4; ++index)
        {
            value |= static_cast<std::uint32_t>(std::to_integer<unsigned>(data[index])) << (index * 8u);
        }
        return value;
    }

    void write_u32_le(std::byte* destination, std::uint32_t value) noexcept
    {
        for (std::uint32_t index = 0; index < 4; ++index)
        {
            destination[index] = static_cast<std::byte>((value >> (index * 8u)) & 0xFFu);
        }
    }

    bool starts_with(std::span<const std::byte> bytes, const char* magic, std::size_t magic_length) noexcept
    {
        if (bytes.size() < magic_length)
        {
            return false;
        }
        for (std::size_t index = 0; index < magic_length; ++index)
        {
            if (bytes[index] != static_cast<std::byte>(magic[index]))
            {
                return false;
            }
        }
        return true;
    }

    std::vector<std::byte> make_packed_source_bytes(const PackedVertex* vertices, std::size_t count)
    {
        std::vector<std::byte> bytes;
        bytes.reserve(8 + count * sizeof(PackedVertex));
        bytes.push_back(static_cast<std::byte>('P'));
        bytes.push_back(static_cast<std::byte>('M'));
        bytes.push_back(static_cast<std::byte>('T'));
        bytes.push_back(static_cast<std::byte>('S'));
        append_u32_le(bytes, static_cast<std::uint32_t>(count));
        const auto* raw = reinterpret_cast<const std::byte*>(vertices);
        bytes.insert(bytes.end(), raw, raw + count * sizeof(PackedVertex));
        return bytes;
    }

    bool packed_vertices_equal(std::span<const PackedVertex> lhs, std::span<const PackedVertex> rhs) noexcept
    {
        if (lhs.size() != rhs.size())
        {
            return false;
        }
        if (lhs.empty())
        {
            return true;
        }
        return std::memcmp(lhs.data(), rhs.data(), lhs.size() * sizeof(PackedVertex)) == 0;
    }

    struct PackedMeshSourcePolicy
    {
        static inline constexpr std::string_view    kTypeKey          = "id.mesh";
        static inline constexpr std::string_view    kLayoutKey        = "packed.vertex.v1";
        static inline constexpr std::string_view    kFormatKey        = "pmesh.text.v1";
        static inline constexpr std::string_view    kCodecId          = "bench.pmesh.source.v1";
        static inline constexpr std::string_view    kExtension        = "pmeshsrc";
        static inline constexpr std::uint32_t       kCodecVersion     = 1;
        static inline constexpr std::uint32_t       kSchemaVersion    = 1;
        static inline constexpr std::size_t         kPayloadAlignment = 16;
        static inline constexpr bool                kIsFullFile       = true;

        static ID::Asset::ProbeResult probe(ID::Asset::ByteView prefix) noexcept
        {
            const std::span<const std::byte> bytes(prefix.data, prefix.size);
            return starts_with(bytes, "PMTS", 4) ? ID::Asset::ProbeResult::Match : ID::Asset::ProbeResult::NoMatch;
        }

        static AssetError parse(const ID::Asset::ImportContext& context,
                                ID::Asset::AssetBuilder& builder) noexcept
        {
            if (context.type_key != kTypeKey || context.layout_key != kLayoutKey
                || context.format_key != kFormatKey || context.codec_id != kCodecId
                || context.codec_version != kCodecVersion || context.schema_version != kSchemaVersion)
            {
                return AssetError::InvalidData;
            }
            if (!context.is_memory && context.source_path == "source.pmeshsrc")
            {
                g_packed_state.saw_source_context = true;
            }
            const std::span<const std::byte> input(context.input.data, context.input.size);
            if (!starts_with(input, "PMTS", 4) || input.size() < 8)
            {
                return AssetError::InvalidData;
            }
            const std::uint32_t count = read_u32_le(input.data() + 4);
            if (count == 0 || count > 1000000u)
            {
                return AssetError::InvalidData;
            }
            const std::size_t payload_bytes = static_cast<std::size_t>(count) * sizeof(PackedVertex);
            if (input.size() != 8 + payload_bytes)
            {
                return AssetError::InvalidData;
            }
            const AssetError error = builder.set_payload(input.data() + 8, payload_bytes, 0);
            if (error != AssetError::None)
            {
                return error;
            }
            g_packed_state.source_parse_ok = true;
            return AssetError::None;
        }

        static AssetError validate(ID::Asset::PayloadView payload) noexcept
        {
            if (payload.size == 0 || (payload.size % sizeof(PackedVertex)) != 0)
            {
                return AssetError::InvalidData;
            }
            return AssetError::None;
        }
    };

    struct PackedMeshFilePolicy
    {
        static inline constexpr std::string_view    kTypeKey          = "id.mesh";
        static inline constexpr std::string_view    kLayoutKey        = "packed.vertex.v1";
        static inline constexpr std::string_view    kFormatKey        = "pmesh.v1";
        static inline constexpr std::string_view    kCodecId          = "bench.pmesh.file.v1";
        static inline constexpr std::string_view    kExtension        = "pmesh";
        static inline constexpr std::uint32_t       kCodecVersion     = 1;
        static inline constexpr std::uint32_t       kSchemaVersion    = 1;
        static inline constexpr std::size_t         kPayloadAlignment = 16;
        static inline constexpr bool                kIsFullFile       = true;

        static ID::Asset::ProbeResult probe(ID::Asset::ByteView prefix) noexcept
        {
            const std::span<const std::byte> bytes(prefix.data, prefix.size);
            return starts_with(bytes, "PMESH1", 6) ? ID::Asset::ProbeResult::Match : ID::Asset::ProbeResult::NoMatch;
        }

        static AssetError validate(ID::Asset::PayloadView payload) noexcept
        {
            if (payload.size == 0 || (payload.size % sizeof(PackedVertex)) != 0)
            {
                return AssetError::InvalidData;
            }
            return AssetError::None;
        }

        static AssetError serialize(const ID::Asset::SerializeContext& context, ID::Asset::PayloadView payload,
                                    ID::Asset::AssetWriter& writer) noexcept
        {
            if (context.type_key != kTypeKey || context.layout_key != kLayoutKey
                || context.format_key != kFormatKey || context.codec_id != kCodecId)
            {
                return AssetError::InvalidData;
            }
            g_packed_state.serialize_saw_revision = (context.revision == 7u);
            if (payload.size == 0 || (payload.size % sizeof(PackedVertex)) != 0
                || payload.size > 0xFFFFFFFFu)
            {
                return AssetError::InvalidData;
            }
            std::byte header[16] = {};
            for (std::size_t index = 0; index < 6; ++index)
            {
                header[index] = static_cast<std::byte>("PMESH1"[index]);
            }
            write_u32_le(header + 8, context.revision);
            write_u32_le(header + 12, static_cast<std::uint32_t>(payload.size));
            AssetError error = writer.write(header, sizeof(header));
            if (error != AssetError::None)
            {
                return error;
            }
            error = writer.write(payload.data, payload.size);
            if (error != AssetError::None)
            {
                return error;
            }
            return validate(payload);
        }

        static AssetError deserialize(const ID::Asset::ImportContext& context,
                                      ID::Asset::AssetBuilder& builder) noexcept
        {
            if (context.type_key != kTypeKey || context.layout_key != kLayoutKey
                || context.format_key != kFormatKey || context.codec_id != kCodecId
                || context.codec_version != kCodecVersion || context.schema_version != kSchemaVersion)
            {
                return AssetError::InvalidData;
            }
            if (!context.is_memory && context.source_path == "packed.pmesh")
            {
                g_packed_state.saw_file_context = true;
            }
            const std::span<const std::byte> input(context.input.data, context.input.size);
            if (!starts_with(input, "PMESH1", 6) || input.size() < 16)
            {
                return AssetError::InvalidData;
            }
            const std::uint32_t payload_size = read_u32_le(input.data() + 12);
            if (payload_size == 0 || (payload_size % sizeof(PackedVertex)) != 0
                || input.size() != 16u + static_cast<std::size_t>(payload_size))
            {
                return AssetError::InvalidData;
            }
            const AssetError error = builder.set_payload(input.data() + 16, payload_size, 0);
            if (error != AssetError::None)
            {
                return error;
            }
            g_packed_state.deserialize_ok = true;
            return AssetError::None;
        }
    };

    // ---- PackedMesh build 接缝（复用内置 OBJ 解析构建交错布局） ----

    struct PackedBuildState
    {
        bool    build_called            = false;
        bool    saw_source_file         = false;
        bool    saw_pmesh_file          = false;
        bool    serialize_saw_revision  = false;
    };

    PackedBuildState g_packed_build_state{};

    AssetError packed_build_from_canonical(void* user, const ID::Asset::MeshView& canonical,
                                           ID::Asset::AssetBuilder& builder) noexcept
    {
        auto* state = static_cast<PackedBuildState*>(user);
        if (state != nullptr)
        {
            state->build_called = true;
        }
        const std::size_t count = ID::Asset::mesh_vertex_count(canonical);
        if (count == 0 || canonical.positions.size() < count * 3)
        {
            return AssetError::InvalidData;
        }
        std::vector<PackedVertex> vertices(count);
        for (std::size_t index = 0; index < count; ++index)
        {
            vertices[index].position[0] = canonical.positions[index * 3 + 0];
            vertices[index].position[1] = canonical.positions[index * 3 + 1];
            vertices[index].position[2] = canonical.positions[index * 3 + 2];
            if (canonical.texcoords.size() >= (index + 1) * 2)
            {
                vertices[index].texcoord[0] = canonical.texcoords[index * 2 + 0];
                vertices[index].texcoord[1] = canonical.texcoords[index * 2 + 1];
            }
        }
        return builder.set_payload(vertices.data(), vertices.size() * sizeof(PackedVertex), 0);
    }

    struct PackedMeshBuildPolicy
    {
        static inline constexpr std::string_view    kTypeKey          = "id.mesh";
        static inline constexpr std::string_view    kLayoutKey        = "packed.vertex.v1";
        static inline constexpr std::string_view    kFormatKey        = "pmesh.v1";
        static inline constexpr std::string_view    kCodecId          = "bench.pmesh.build.v1";
        static inline constexpr std::string_view    kExtension        = "pmesh";
        static inline constexpr std::uint32_t       kCodecVersion     = 1;
        static inline constexpr std::uint32_t       kSchemaVersion    = 1;
        static inline constexpr std::size_t         kPayloadAlignment = 16;
        static inline constexpr bool                kIsFullFile       = true;

        static ID::Asset::ProbeResult probe(ID::Asset::ByteView prefix) noexcept
        {
            const std::span<const std::byte> bytes(prefix.data, prefix.size);
            return starts_with(bytes, "PMESH1", 6) ? ID::Asset::ProbeResult::Match
                                                   : ID::Asset::ProbeResult::NoMatch;
        }

        static AssetError validate(ID::Asset::PayloadView payload) noexcept
        {
            if (payload.size == 0 || (payload.size % sizeof(PackedVertex)) != 0)
            {
                return AssetError::InvalidData;
            }
            return AssetError::None;
        }

        static AssetError serialize(const ID::Asset::SerializeContext& context, ID::Asset::PayloadView payload,
                                    ID::Asset::AssetWriter& writer) noexcept
        {
            if (context.type_key != kTypeKey || context.layout_key != kLayoutKey
                || context.format_key != kFormatKey || context.codec_id != kCodecId)
            {
                return AssetError::InvalidData;
            }
            g_packed_build_state.serialize_saw_revision = (context.revision == 7u);
            if (payload.size == 0 || (payload.size % sizeof(PackedVertex)) != 0
                || payload.size > 0xFFFFFFFFu)
            {
                return AssetError::InvalidData;
            }
            std::byte header[16] = {};
            for (std::size_t index = 0; index < 6; ++index)
            {
                header[index] = static_cast<std::byte>("PMESH1"[index]);
            }
            write_u32_le(header + 8, context.revision);
            write_u32_le(header + 12, static_cast<std::uint32_t>(payload.size));
            AssetError error = writer.write(header, sizeof(header));
            if (error != AssetError::None)
            {
                return error;
            }
            error = writer.write(payload.data, payload.size);
            if (error != AssetError::None)
            {
                return error;
            }
            return validate(payload);
        }

        static AssetError deserialize(const ID::Asset::ImportContext& context,
                                      ID::Asset::AssetBuilder& builder) noexcept
        {
            if (context.type_key != kTypeKey || context.layout_key != kLayoutKey
                || context.format_key != kFormatKey || context.codec_id != kCodecId
                || context.codec_version != kCodecVersion || context.schema_version != kSchemaVersion)
            {
                return AssetError::InvalidData;
            }
            const std::span<const std::byte> input(context.input.data, context.input.size);
            if (starts_with(input, "PMESH1", 6))
            {
                if (!context.is_memory && context.source_path == "seam.pmesh")
                {
                    g_packed_build_state.saw_pmesh_file = true;
                }
                if (input.size() < 16)
                {
                    return AssetError::InvalidData;
                }
                const std::uint32_t payload_size = read_u32_le(input.data() + 12);
                if (payload_size == 0 || (payload_size % sizeof(PackedVertex)) != 0
                    || input.size() != 16u + static_cast<std::size_t>(payload_size))
                {
                    return AssetError::InvalidData;
                }
                return builder.set_payload(input.data() + 16, payload_size, 0);
            }
            if (!context.is_memory && context.source_path == "seam.obj")
            {
                g_packed_build_state.saw_source_file = true;
            }
            const bool stl_source = context.source_path.size() >= 4
                && context.source_path.substr(context.source_path.size() - 4) == ".stl";
            const std::string_view format_key = stl_source
                ? ID::Asset::kMeshSourceFormatStlV1 : ID::Asset::kMeshSourceFormatObjV1;
            const ID::Asset::MeshSourceParseOptions options =
                ID::Asset::make_mesh_source_options(context, format_key);
            return ID::Asset::build_mesh_layout_from_source(
                ID::Asset::ByteView{ context.input.data, context.input.size }, options,
                &packed_build_from_canonical, &g_packed_build_state, builder);
        }
    };

    // ---- 用例 1：导出散文件集合 / ID 去重 / 按 ID 复开硬软闭包 / 反例 ----

    void CaseCollectionExportAndReopen() noexcept
    {
        const std::string export_dir = TempPath("idasset/collection/basic/export");
        const std::string derived_dir = TempPath("idasset/collection/basic/derived");
        const std::string derived_again_dir = TempPath("idasset/collection/basic/derived_again");
        const std::string neg_dir = TempPath("idasset/collection/basic/negative");
        const std::string out_small_dir = neg_dir + "/out_small";
        const std::string cycle_dir = TempPath("idasset/collection/basic/cycle");
        const std::string missing_dir = TempPath("idasset/collection/basic/missing");
        const std::string tomb_dir = TempPath("idasset/collection/basic/tomb");
        const std::string mismatch_dir = TempPath("idasset/collection/basic/mismatch");
        const std::string mismatch_header_dir = TempPath("idasset/collection/basic/mismatch_header");
        const std::string tomb_bad_type_dir = TempPath("idasset/collection/basic/tomb_bad_type");
        const std::string tomb_bad_path_dir = TempPath("idasset/collection/basic/tomb_bad_path");
        const std::string invalid_dir = TempPath("idasset/collection/basic/invalid");
        const bool fixtures_ready = reset_directory(export_dir) && reset_directory(derived_dir)
            && reset_directory(derived_again_dir) && reset_directory(neg_dir) && reset_directory(out_small_dir)
            && reset_directory(cycle_dir) && reset_directory(missing_dir) && reset_directory(tomb_dir)
            && reset_directory(mismatch_dir) && reset_directory(mismatch_header_dir)
            && reset_directory(tomb_bad_type_dir) && reset_directory(tomb_bad_path_dir)
            && reset_directory(invalid_dir);
        Check(fixtures_ready, "idasset.collection.basic.fixtures_ready", "前置：准备全部导出与反例夹具目录");
        if (!fixtures_ready)
        {
            return;
        }
        if (!begin_or_skip("idasset.collection.basic.session"))
        {
            return;
        }

        const LoadedHandle root = load_blob_handle(kRootContent);
        const LoadedHandle dep_first = load_text_handle(kDepContent);
        const LoadedHandle dep_second = load_text_handle(kDepContent);
        const LoadedHandle orphan = load_blob_handle(kOrphanContent);
        const LoadedHandle conflict_root = load_blob_handle(kConflictContent);
        const LoadedHandle derived_root = load_blob_handle(kDerivedRootContent);
        const LoadedHandle derived_dep_a = load_text_handle(kDerivedDepContent);
        const LoadedHandle derived_dep_b = load_text_handle(kDerivedDepContent);
        const bool handles_ok = root.ok && dep_first.ok && dep_second.ok && orphan.ok && conflict_root.ok
            && derived_root.ok && derived_dep_a.ok && derived_dep_b.ok;
        Check(handles_ok, "idasset.collection.basic.handles_loaded",
              handles_ok ? std::string("前置：加载全部 Blob/Text 测试资源句柄")
                         : IdAssetTest::with_last_error("前置：加载全部 Blob/Text 测试资源句柄失败"));
        if (!handles_ok)
        {
            end_session_checked("idasset.collection.basic.session_end");
            return;
        }

        const std::string root_rel = entry_path_for(kIdRootA);
        const std::string dep_rel = entry_path_for(kIdHardB);

        // 正例：导出根 + 硬依赖（重复输入条目按同稳定 ID 合并、软外部依赖只写目录、硬覆盖同目标软引用）
        {
            CollectionExportItem items[4] = {};
            items[0] = make_item("root", root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            items[1] = make_item("depA", dep_first.handle, "id.text", "default", "idas.v1", 2, &kIdHardB, false);
            items[2] = make_item("depB", dep_second.handle, "id.text", "default", "idas.v1", 2, &kIdHardB, false);
            items[3] = make_item("orphan", orphan.handle, "id.blob", "", "", 1, &kIdOrphan, false);
            CollectionReference references[4] = {};
            references[0] = make_reference("root", "depA", ID::Asset::kEmptyAssetId, "id.text", true,
                CollectionReferenceKind::Meta);
            references[1] = make_reference("root", "depB", ID::Asset::kEmptyAssetId, "id.text", true,
                CollectionReferenceKind::Meta);
            references[2] = make_reference("root", nullptr, kIdSoftC, "id.text", false,
                CollectionReferenceKind::Meta);
            references[3] = make_reference("root", "depA", ID::Asset::kEmptyAssetId, "id.text", false,
                CollectionReferenceKind::Meta);
            const std::string_view roots[1] = { "root" };
            std::array<CollectionExportedEntry, 4> out{};
            auto exported = call_export(export_dir, items, 4, references, 4, roots, 1, out.data(), out.size());
            Check(static_cast<bool>(exported), "idasset.collection.basic.export_ok",
                  "导出根 Blob + 硬依赖 Text（含重复条目、软外部依赖与硬覆盖软）成功");
            if (exported)
            {
                const CollectionExportSummary summary = exported.value();
                Check(summary.written_entry_count == 2 && summary.reused_entry_count == 0
                          && summary.deduplicated_item_count == 1 && summary.published_entry_count == 2
                          && summary.written_bytes > 0,
                      "idasset.collection.basic.export_summary",
                      "摘要：新写 2 条、去重合并 1 条、发布 2 条、写出字节大于 0");
                const std::string root_file = read_binary_file(export_dir + "/" + root_rel);
                const std::string dep_file = read_binary_file(export_dir + "/" + dep_rel);
                Check(!root_file.empty() && !dep_file.empty()
                          && summary.written_bytes == root_file.size() + dep_file.size(),
                      "idasset.collection.basic.export_bytes_match_files",
                      "摘要 written_bytes 等于两个新写条目文件字节合计");
            }
            Check(std::string_view(out[0].temp_key) == "root" && out[0].is_root
                      && out[0].asset_id == kIdRootA && std::string_view(out[0].type_key) == "id.blob"
                      && std::string_view(out[0].layout_key) == "default"
                      && std::string_view(out[0].format_key) == "idas.v1"
                      && std::string_view(out[0].relative_path) == root_rel && out[0].revision == 1,
                  "idasset.collection.basic.out_root_entry",
                  "输出条目 0 为根：临时键 root、稳定 ID 与相对路径一致、默认布局与 idas.v1");
            Check(std::string_view(out[1].temp_key) == "depA" && !out[1].is_root
                      && out[1].asset_id == kIdHardB && std::string_view(out[1].type_key) == "id.text"
                      && std::string_view(out[1].layout_key) == "default"
                      && std::string_view(out[1].format_key) == "idas.v1"
                      && std::string_view(out[1].relative_path) == dep_rel && out[1].revision == 2,
                  "idasset.collection.basic.out_dep_entry",
                  "输出条目 1 为硬依赖（首个输入临时键 depA）：重复条目合并后 revision=2");
            Check(std::string_view(out[2].temp_key).empty() && ID::Asset::is_empty_asset_id(out[2].asset_id)
                      && std::string_view(out[2].relative_path).empty(),
                  "idasset.collection.basic.out_tail_untouched",
                  "输出缓冲仅写入唯一条目数（2）项，第 3 项保持默认值");
            Check(file_exists(export_dir + "/catalog.json") && file_exists(export_dir + "/" + root_rel)
                      && file_exists(export_dir + "/" + dep_rel)
                      && !file_exists(export_dir + "/" + entry_path_for(kIdOrphan)),
                  "idasset.collection.basic.export_files",
                  "条目文件按 32 位十六进制 ID.idasset 写出；不可达 orphan 未导出");
        }

        // 挂载 + 目录实值 + 按 ID 复开硬软闭包
        {
            auto opened = AssetCollectionMount::open_directory(export_dir);
            Check(static_cast<bool>(opened), "idasset.collection.basic.mount_open",
                  "open_directory 打开导出目录并解析 catalog.json 成功");
            if (opened)
            {
                AssetCollectionMount mount = std::move(opened).value();
                Check(mount.is_open() && mount.storage_kind() == CollectionStorage::Directory
                          && mount.catalog() != nullptr,
                      "idasset.collection.basic.mount_state",
                      "挂载点已打开、存储大类为 Directory、目录快照指针非空");
                const AssetCatalog* const catalog = mount.catalog();
                if (catalog != nullptr)
                {
                    Check(catalog->is_open() && catalog->entry_count() == 2,
                          "idasset.collection.basic.catalog_entries",
                          "目录含 2 个条目（根与硬依赖）");
                    const CatalogEntry* const root_entry = catalog->find(kIdRootA);
                    if (root_entry != nullptr)
                    {
                        Check(!root_entry->is_tombstone && root_entry->asset_id == kIdRootA
                                  && root_entry->type_key == "id.blob" && root_entry->format_key == "idas.v1"
                                  && root_entry->layout_key == "default" && root_entry->variant.empty()
                                  && root_entry->relative_path == root_rel && root_entry->revision == 1,
                              "idasset.collection.basic.catalog_root_entry",
                              "根条目字段与导出输入一致");
                        const std::span<const CatalogDependency> deps = root_entry->dependencies;
                        Check(deps.size() == 2 && deps[0].asset_id == kIdHardB && deps[0].is_hard
                                  && deps[0].type_key == "id.text" && deps[1].asset_id == kIdSoftC
                                  && !deps[1].is_hard && deps[1].type_key == "id.text",
                              "idasset.collection.basic.catalog_root_dependencies",
                              "目录依赖硬在前软在后：硬 kIdHardB 覆盖同目标软引用、软 kIdSoftC 仅写目录");
                    }
                    else
                    {
                        Check(false, "idasset.collection.basic.catalog_root_entry_present",
                              "目录应能按根稳定 ID 查到条目");
                    }
                }

                // 按根 ID 重新打开闭包（复开：新挂载点、同一导出目录，不依赖导出会话缓存）
                const AssetId roots[1] = { kIdRootA };
                {
                    auto closure_result = ID::Asset::load_collection_closure(mount,
                        std::span<const AssetId>(roots, 1), CollectionClosureOptions{});
                    Check(static_cast<bool>(closure_result), "idasset.collection.closure.reopen_ok",
                          "按根 ID 从导出目录加载硬依赖闭包成功");
                    if (closure_result)
                    {
                        AssetCollectionClosure closure = std::move(closure_result).value();
                        Check(closure.is_open() && closure.member_count() == 2 && closure.members().size() == 2,
                              "idasset.collection.closure.member_count",
                              "闭包含 2 个成员（根 + 硬依赖）");
                        const std::span<const CollectionClosureMember> members = closure.members();
                        if (members.size() == 2)
                        {
                            Check(members[0].asset_id == kIdRootA && members[0].is_root
                                      && members[1].asset_id == kIdHardB && !members[1].is_root,
                                  "idasset.collection.closure.member_order",
                                  "成员顺序根在前，硬依赖按 ID 升序深度优先");
                            Check(members[0].type_key == "id.blob" && members[0].format_key == "idas.v1"
                                      && members[0].layout_key == "default" && members[0].variant.empty()
                                      && members[0].relative_path == root_rel && members[0].revision == 1
                                      && members[0].is_fully_resident && members[0].handle.is_valid(),
                                  "idasset.collection.closure.root_member_fields",
                                  "根成员字段与目录条目一致且整体驻留");
                            Check(members[1].type_key == "id.text" && members[1].format_key == "idas.v1"
                                      && members[1].layout_key == "default" && members[1].variant.empty()
                                      && members[1].relative_path == dep_rel && members[1].revision == 2
                                      && members[1].is_fully_resident && members[1].handle.is_valid(),
                                  "idasset.collection.closure.dep_member_fields",
                                  "硬依赖成员字段与目录条目一致且整体驻留");
                            auto root_lease = closure.acquire(kIdRootA);
                            const bool root_bytes_ok = static_cast<bool>(root_lease)
                                && bytes_equal(root_lease.value().view(), kRootContent);
                            Check(root_bytes_ok, "idasset.collection.closure.acquire_root_bytes",
                                  "acquire(root) 得到固定修订的字节租约，内容等于原 Blob 载荷");
                            if (root_lease && members.size() == 2)
                            {
                                Check(root_lease.value().handle() == members[0].handle,
                                      "idasset.collection.closure.acquire_handle_matches_member",
                                      "acquire 返回租约句柄与闭包成员句柄一致");
                            }
                            auto dep_lease = closure.acquire(kIdHardB);
                            Check(static_cast<bool>(dep_lease)
                                      && bytes_equal(dep_lease.value().view(), kDepContent),
                                  "idasset.collection.closure.acquire_dep_bytes",
                                  "acquire(硬依赖) 内容等于原 Text 载荷");
                            check_error_of(closure.acquire(kIdSoftC), AssetError::InvalidHandle,
                                "idasset.collection.closure.acquire_soft_invalid",
                                "软外部依赖不在闭包内：acquire 返回 InvalidHandle");
                        }
                        Check(closure.find(kIdRootA) != nullptr && closure.find(kIdHardB) != nullptr
                                  && closure.find(kIdSoftC) == nullptr && closure.find(kIdMissing) == nullptr,
                              "idasset.collection.closure.find",
                              "find 命中两个成员；软依赖与不存在 ID 返回 nullptr");
                        AssetId soft_out[2] = {};
                        auto soft_result = closure.soft_dependencies(std::span<AssetId>(soft_out, 2));
                        Check(static_cast<bool>(soft_result) && soft_result.value() == 1
                                  && soft_out[0] == kIdSoftC,
                              "idasset.collection.closure.soft_dependencies",
                              "软依赖去重列出且只保留 ID：恰好 1 项 kIdSoftC");
                        check_error_of(closure.soft_dependencies(std::span<AssetId>(soft_out, 0)),
                            AssetError::OutOfBudget, "idasset.collection.closure.soft_buffer_too_small",
                            "软依赖输出缓冲容量不足 → OutOfBudget");
                        closure.close();
                        Check(!closure.is_open() && closure.member_count() == 0
                                  && closure.members().empty() && closure.find(kIdRootA) == nullptr,
                              "idasset.collection.closure.closed_state",
                              "close() 后闭包关闭、成员清空、查找返回 nullptr");
                        check_error_of(closure.acquire(kIdRootA), AssetError::InvalidHandle,
                            "idasset.collection.closure.closed_acquire_invalid",
                            "已关闭闭包 acquire → InvalidHandle");
                        check_error_of(closure.soft_dependencies(std::span<AssetId>(soft_out, 2)),
                            AssetError::InvalidHandle, "idasset.collection.closure.closed_soft_invalid",
                            "已关闭闭包 soft_dependencies → InvalidHandle");
                        closure.close();
                    }
                }

                // 十六进制根文本重载与根参数反例
                {
                    const AssetIdHex root_hex = format_asset_id_hex(kIdRootA);
                    const std::string_view hex_text(root_hex.text);
                    auto closure_hex = ID::Asset::load_collection_closure(mount,
                        std::span<const std::string_view>(&hex_text, 1), CollectionClosureOptions{});
                    Check(static_cast<bool>(closure_hex) && closure_hex.value().member_count() == 2,
                          "idasset.collection.closure.hex_root_ok",
                          "32 位十六进制根文本重载加载同一闭包（2 成员）");
                    const std::string_view bad_hex = "not-hex";
                    check_error_of(ID::Asset::load_collection_closure(mount,
                                      std::span<const std::string_view>(&bad_hex, 1), CollectionClosureOptions{}),
                        AssetError::InvalidData, "idasset.collection.closure.hex_invalid",
                        "非法十六进制根文本 → InvalidData");
                    const std::string_view short_hex = "0123";
                    check_error_of(ID::Asset::load_collection_closure(mount,
                                      std::span<const std::string_view>(&short_hex, 1), CollectionClosureOptions{}),
                        AssetError::InvalidData, "idasset.collection.closure.hex_short",
                        "长度不为 32 的根文本 → InvalidData");
                    check_error_of(ID::Asset::load_collection_closure(mount,
                                      std::span<const AssetId>(), CollectionClosureOptions{}),
                        AssetError::InvalidData, "idasset.collection.closure.empty_roots",
                        "空根数组 → InvalidData");
                    const AssetId missing_roots[1] = { kIdMissing };
                    check_error_of(ID::Asset::load_collection_closure(mount,
                                      std::span<const AssetId>(missing_roots, 1), CollectionClosureOptions{}),
                        AssetError::MissingDependency, "idasset.collection.closure.root_missing",
                        "根 ID 不在目录中 → MissingDependency");
                    std::array<AssetId, ID::Asset::kCollectionMaxRoots + 1> too_many_roots{};
                    too_many_roots.fill(kIdRootA);
                    check_error_of(ID::Asset::load_collection_closure(mount,
                                      std::span<const AssetId>(too_many_roots.data(), too_many_roots.size()),
                                      CollectionClosureOptions{}),
                        AssetError::CapacityExceeded, "idasset.collection.closure.too_many_roots",
                        "根数量超过 kCollectionMaxRoots → CapacityExceeded");
                    CollectionClosureOptions small_entry_budget{};
                    small_entry_budget.max_entry_bytes = 4;
                    check_error_of(ID::Asset::load_collection_closure(mount,
                                      std::span<const AssetId>(roots, 1), small_entry_budget),
                        AssetError::OutOfBudget, "idasset.collection.closure.entry_budget_exceeded",
                        "单条目字节上限 4 小于条目文件 → OutOfBudget");
                    CollectionClosureOptions small_total_budget{};
                    small_total_budget.max_total_entry_bytes = 1;
                    check_error_of(ID::Asset::load_collection_closure(mount,
                                      std::span<const AssetId>(roots, 1), small_total_budget),
                        AssetError::OutOfBudget, "idasset.collection.closure.total_budget_exceeded",
                        "合计条目字节上限 1 → OutOfBudget");
                }

                mount.close();
                Check(!mount.is_open() && mount.catalog() == nullptr, "idasset.collection.basic.mount_closed",
                      "close() 后挂载点关闭、catalog() 返回 nullptr");
            }
            AssetCollectionMount unopened_mount;
            const AssetId roots[1] = { kIdRootA };
            check_error_of(ID::Asset::load_collection_closure(unopened_mount,
                              std::span<const AssetId>(roots, 1), CollectionClosureOptions{}),
                AssetError::InvalidData, "idasset.collection.closure.unopened_mount",
                "未打开的默认挂载点 → InvalidData");
            AssetCollectionClosure default_closure;
            Check(!default_closure.is_open() && default_closure.member_count() == 0
                      && default_closure.members().empty() && default_closure.find(kIdRootA) == nullptr,
                  "idasset.collection.closure.default_state", "默认闭包未打开、无成员、find 返回 nullptr");
        }

        // 派生稳定 ID：同内容确定性派生、相同内容条目合并（无显式 stable_id）
        {
            CollectionExportItem items[3] = {};
            items[0] = make_item("root", derived_root.handle, "id.blob", "", "", 1, nullptr, false);
            items[1] = make_item("depA", derived_dep_a.handle, "id.text", "default", "idas.v1", 1, nullptr, false);
            items[2] = make_item("depB", derived_dep_b.handle, "id.text", "default", "idas.v1", 1, nullptr, false);
            CollectionReference references[2] = {};
            references[0] = make_reference("root", "depA", ID::Asset::kEmptyAssetId, "id.text", true,
                CollectionReferenceKind::Meta);
            references[1] = make_reference("root", "depB", ID::Asset::kEmptyAssetId, "id.text", true,
                CollectionReferenceKind::Meta);
            const std::string_view roots[1] = { "root" };
            std::array<CollectionExportedEntry, 4> out_first{};
            auto first = call_export(derived_dir, items, 3, references, 2, roots, 1, out_first.data(),
                out_first.size());
            Check(static_cast<bool>(first), "idasset.collection.derived.export_ok",
                  "未指定 stable_id 时按内容派生 128 位 ID 导出成功");
            if (first)
            {
                const CollectionExportSummary summary = first.value();
                Check(summary.deduplicated_item_count == 1 && summary.written_entry_count == 2
                          && summary.published_entry_count == 2,
                      "idasset.collection.derived.dedup_summary",
                      "同内容无显式 ID 条目按派生 ID 合并：去重 1、写出 2");
            }
            const AssetId derived_root_id = out_first[0].asset_id;
            const AssetId derived_dep_id = out_first[1].asset_id;
            Check(!ID::Asset::is_empty_asset_id(derived_root_id) && !ID::Asset::is_empty_asset_id(derived_dep_id)
                      && derived_root_id != derived_dep_id && derived_root_id != kIdRootA
                      && std::string_view(out_first[1].relative_path) == entry_path_for(derived_dep_id),
                  "idasset.collection.derived.ids",
                  "派生 ID 非空、与显式 ID 和彼此不同，条目路径由派生 ID 的 32 位十六进制决定");

            std::array<CollectionExportedEntry, 4> out_again{};
            auto again = call_export(derived_again_dir, items, 3, references, 2, roots, 1, out_again.data(),
                out_again.size());
            Check(static_cast<bool>(again) && out_again[0].asset_id == derived_root_id
                      && out_again[1].asset_id == derived_dep_id,
                  "idasset.collection.derived.deterministic",
                  "同输入再次导出到新目录得到完全相同的派生稳定 ID（确定性）");
            auto derived_mount = AssetCollectionMount::open_directory(derived_dir);
            if (derived_mount)
            {
                const AssetCatalog* const catalog = derived_mount.value().catalog();
                Check(catalog != nullptr && catalog->entry_count() == 2
                          && catalog->find(derived_root_id) != nullptr
                          && catalog->find(derived_dep_id) != nullptr,
                      "idasset.collection.derived.catalog_ids",
                      "派生 ID 可在目录中按 ID 查找");
                derived_mount.value().close();
            }
            else
            {
                Check(false, "idasset.collection.derived.mount_open", "派生 ID 导出目录应可挂载");
            }
        }

        // 导出反例
        {
            CollectionExportedEntry scratch[8] = {};
            const std::string_view root_key = "root";

            // 条目声明载荷内嵌引用
            CollectionExportItem embedded_item[1] = {};
            embedded_item[0] = make_item("root", root.handle, "id.blob", "", "", 1, &kIdRootA, true);
            check_error_of(call_export(neg_dir, embedded_item, 1, nullptr, 0, &root_key, 1, scratch, 8),
                AssetError::UnsupportedOperation, "idasset.collection.negative.embedded_item",
                "条目 has_embedded_references=true 且可达 → UnsupportedOperation");

            // 引用声明 Embedded 种类
            CollectionExportItem embedded_ref_items[2] = {};
            embedded_ref_items[0] = make_item("root", root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            embedded_ref_items[1] = make_item("dep", dep_first.handle, "id.text", "default", "idas.v1", 1,
                &kIdHardB, false);
            CollectionReference embedded_ref[1] = {};
            embedded_ref[0] = make_reference("root", "dep", ID::Asset::kEmptyAssetId, "id.text", false,
                CollectionReferenceKind::Embedded);
            check_error_of(call_export(neg_dir, embedded_ref_items, 2, embedded_ref, 1, &root_key, 1,
                              scratch, 8),
                AssetError::UnsupportedOperation, "idasset.collection.negative.embedded_reference",
                "引用 kind=Embedded → UnsupportedOperation");

            // 重复临时键
            CollectionExportItem duplicate_keys[2] = {};
            duplicate_keys[0] = make_item("dup", root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            duplicate_keys[1] = make_item("dup", orphan.handle, "id.blob", "", "", 1, &kIdOrphan, false);
            const std::string_view dup_root = "dup";
            check_error_of(call_export(neg_dir, duplicate_keys, 2, nullptr, 0, &dup_root, 1, scratch, 8),
                AssetError::InvalidData, "idasset.collection.negative.duplicate_temp_key",
                "同批条目临时键重复 → InvalidData");

            // 元数据类型与句柄实际类型不一致
            CollectionExportItem type_mismatch[1] = {};
            type_mismatch[0] = make_item("root", root.handle, "id.text", "default", "idas.v1", 1, &kIdRootA,
                false);
            check_error_of(call_export(neg_dir, type_mismatch, 1, nullptr, 0, &root_key, 1, scratch, 8),
                AssetError::TypeMismatch, "idasset.collection.negative.type_mismatch",
                "声明类型 id.text 但句柄为 Blob → TypeMismatch");

            // 元数据布局与句柄实际布局不一致
            CollectionExportItem layout_mismatch[1] = {};
            layout_mismatch[0] = make_item("root", root.handle, "id.blob", "other", "idas.v1", 1, &kIdRootA,
                false);
            check_error_of(call_export(neg_dir, layout_mismatch, 1, nullptr, 0, &root_key, 1, scratch, 8),
                AssetError::LayoutMismatch, "idasset.collection.negative.layout_mismatch",
                "声明布局 other 但句柄布局为 default → LayoutMismatch");

            // 同批显式稳定 ID 冲突（不同内容）
            CollectionExportItem id_conflict_items[2] = {};
            id_conflict_items[0] = make_item("a", root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            id_conflict_items[1] = make_item("b", conflict_root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            const std::string_view two_roots[2] = { "a", "b" };
            check_error_of(call_export(neg_dir, id_conflict_items, 2, nullptr, 0, two_roots, 2, scratch, 8),
                AssetError::InvalidData, "idasset.collection.negative.stable_id_conflict",
                "同批不同内容条目共用显式稳定 ID → InvalidData");

            // 根临时键缺失
            CollectionExportItem valid_root[1] = {};
            valid_root[0] = make_item("root", root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            const std::string_view ghost_root = "ghost";
            check_error_of(call_export(neg_dir, valid_root, 1, nullptr, 0, &ghost_root, 1, scratch, 8),
                AssetError::InvalidData, "idasset.collection.negative.root_key_missing",
                "根临时键不在条目集合内 → InvalidData");

            // 引用目标临时键缺失
            CollectionReference ghost_ref[1] = {};
            ghost_ref[0] = make_reference("root", "ghost", ID::Asset::kEmptyAssetId, "id.text", true,
                CollectionReferenceKind::Meta);
            check_error_of(call_export(neg_dir, valid_root, 1, ghost_ref, 1, &root_key, 1, scratch, 8),
                AssetError::MissingDependency, "idasset.collection.negative.reference_target_missing",
                "引用目标临时键缺失 → MissingDependency");

            // 硬外部依赖
            CollectionReference external_hard[1] = {};
            external_hard[0] = make_reference("root", nullptr, kIdSoftC, "id.text", true,
                CollectionReferenceKind::Meta);
            check_error_of(call_export(neg_dir, valid_root, 1, external_hard, 1, &root_key, 1, scratch, 8),
                AssetError::MissingDependency, "idasset.collection.negative.external_hard_dependency",
                "硬依赖指向导出集合之外的目标 → MissingDependency");

            // 硬依赖成环
            CollectionExportItem cycle_items[2] = {};
            cycle_items[0] = make_item("x", root.handle, "id.blob", "", "", 1, nullptr, false);
            cycle_items[1] = make_item("y", orphan.handle, "id.blob", "", "", 1, nullptr, false);
            CollectionReference cycle_refs[2] = {};
            cycle_refs[0] = make_reference("x", "y", ID::Asset::kEmptyAssetId, "id.blob", true,
                CollectionReferenceKind::Meta);
            cycle_refs[1] = make_reference("y", "x", ID::Asset::kEmptyAssetId, "id.blob", true,
                CollectionReferenceKind::Meta);
            const std::string_view x_root = "x";
            check_error_of(call_export(neg_dir, cycle_items, 2, cycle_refs, 2, &x_root, 1, scratch, 8),
                AssetError::DependencyCycle, "idasset.collection.negative.export_cycle",
                "导出硬依赖成环 → DependencyCycle");

            // 输出缓冲容量不足（检查在写出之前，目录不产生可见文件）
            CollectionExportItem two_items[2] = {};
            two_items[0] = make_item("root", root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            two_items[1] = make_item("dep", dep_first.handle, "id.text", "default", "idas.v1", 1, &kIdHardB,
                false);
            CollectionReference hard_ref[1] = {};
            hard_ref[0] = make_reference("root", "dep", ID::Asset::kEmptyAssetId, "id.text", true,
                CollectionReferenceKind::Meta);
            CollectionExportedEntry one_slot[1] = {};
            check_error_of(call_export(out_small_dir, two_items, 2, hard_ref, 1, &root_key, 1, one_slot, 1),
                AssetError::OutOfBudget, "idasset.collection.negative.out_buffer_too_small",
                "唯一条目数 2 大于输出缓冲 1 → OutOfBudget，写文件前返回");
            Check(!file_exists(out_small_dir + "/catalog.json")
                      && !file_exists(out_small_dir + "/" + root_rel)
                      && !file_exists(out_small_dir + "/" + dep_rel),
                  "idasset.collection.negative.out_buffer_no_side_effects",
                  "输出缓冲不足时不留可见条目文件或 catalog.json");

            // 目录与参数非法
            check_error_of(call_export("relative/dir", valid_root, 1, nullptr, 0, &root_key, 1, scratch, 8),
                AssetError::InvalidData, "idasset.collection.negative.relative_directory",
                "相对目录路径 → InvalidData");
            check_error_of(call_export(TempPath("idasset/collection/basic/missing_directory"), valid_root, 1,
                              nullptr, 0, &root_key, 1, scratch, 8),
                AssetError::InvalidData, "idasset.collection.negative.missing_directory",
                "目标目录不存在按目录非法处理 → InvalidData（实现口径：路径非法或不是已存在目录）");
            check_error_of(call_export(neg_dir, nullptr, 0, nullptr, 0, &root_key, 1, scratch, 8),
                AssetError::InvalidData, "idasset.collection.negative.empty_items",
                "条目数组为空 → InvalidData");
            check_error_of(call_export(neg_dir, valid_root, 1, nullptr, 0, nullptr, 0, scratch, 8),
                AssetError::InvalidData, "idasset.collection.negative.empty_roots",
                "根数组为空 → InvalidData");
        }

        // 目录/闭包反例：硬依赖环、条目文件缺失、tombstone、声明类型与文件内容不符、非法容器字节
        {
            // 硬依赖环（目录把 A、B 的硬依赖互相指向）
            CatalogRecord cycle_records[2] = {};
            cycle_records[0] = make_catalog_record(kIdCycleX, "id.blob", "idas.v1", "default",
                entry_path_for(kIdCycleX).c_str(), 1, false);
            add_catalog_dependency(cycle_records[0], kIdCycleY, "id.blob", true);
            cycle_records[1] = make_catalog_record(kIdCycleY, "id.blob", "idas.v1", "default",
                entry_path_for(kIdCycleY).c_str(), 1, false);
            add_catalog_dependency(cycle_records[1], kIdCycleX, "id.blob", true);
            const auto cycle_written = ID::Asset::write_catalog_file(cycle_dir,
                std::span<const CatalogRecord>(cycle_records, 2));
            Check(static_cast<bool>(cycle_written), "idasset.collection.negative.cycle_fixture",
                  "前置：写出成环 catalog.json");
            auto cycle_mount = AssetCollectionMount::open_directory(cycle_dir);
            if (cycle_mount)
            {
                const AssetId cycle_roots[1] = { kIdCycleX };
                check_error_of(ID::Asset::load_collection_closure(cycle_mount.value(),
                                  std::span<const AssetId>(cycle_roots, 1), CollectionClosureOptions{}),
                    AssetError::DependencyCycle, "idasset.collection.closure.read_cycle",
                    "目录硬依赖成环 → DependencyCycle");
                Check(std::string_view(ID::Asset::last_error()).find("->") != std::string_view::npos,
                      "idasset.collection.closure.read_cycle_text",
                      "环诊断文本给出环路径（含 -> 分隔）");
                cycle_mount.value().close();
            }
            else
            {
                Check(false, "idasset.collection.negative.cycle_mount", "成环目录夹具应可挂载");
            }

            // 条目文件缺失
            const std::string missing_rel = entry_path_for(kIdMissing);
            const CatalogRecord missing_record = make_catalog_record(kIdMissing, "id.blob", "idas.v1", "default",
                missing_rel.c_str(), 1, false);
            const bool missing_fixture = static_cast<bool>(
                ID::Asset::write_catalog_file(missing_dir, std::span<const CatalogRecord>(&missing_record, 1)));
            Check(missing_fixture, "idasset.collection.negative.missing_fixture",
                  "前置：写出指向缺失条目文件的 catalog.json");
            auto missing_mount = AssetCollectionMount::open_directory(missing_dir);
            if (missing_mount)
            {
                const AssetId missing_roots[1] = { kIdMissing };
                check_error_of(ID::Asset::load_collection_closure(missing_mount.value(),
                                  std::span<const AssetId>(missing_roots, 1), CollectionClosureOptions{}),
                    AssetError::MissingDependency, "idasset.collection.closure.entry_file_missing",
                    "条目文件缺失 → MissingDependency");
                missing_mount.value().close();
            }
            else
            {
                Check(false, "idasset.collection.negative.missing_mount", "缺失文件目录夹具应可挂载");
            }

            // tombstone 根：合法条目必须带合法 type_key，path/format/layout/variant 为空
            const CatalogRecord tomb_record = make_catalog_record(kIdTomb, "id.blob", "", "", "", 1, true);
            const bool tomb_fixture = static_cast<bool>(
                ID::Asset::write_catalog_file(tomb_dir, std::span<const CatalogRecord>(&tomb_record, 1)));
            Check(tomb_fixture, "idasset.collection.negative.tombstone_fixture",
                  "前置：写出合法 tombstone 目录（合法 type_key=id.blob，path/format/layout 为空）");
            auto tomb_mount = AssetCollectionMount::open_directory(tomb_dir);
            if (tomb_mount)
            {
                const AssetId tomb_roots[1] = { kIdTomb };
                check_error_of(ID::Asset::load_collection_closure(tomb_mount.value(),
                                  std::span<const AssetId>(tomb_roots, 1), CollectionClosureOptions{}),
                    AssetError::MissingDependency, "idasset.collection.closure.tombstone_root",
                    "根为 tombstone → MissingDependency");
                Check(tomb_mount.value().catalog() != nullptr
                          && tomb_mount.value().catalog()->find(kIdTomb) != nullptr
                          && tomb_mount.value().catalog()->find(kIdTomb)->is_tombstone
                          && tomb_mount.value().catalog()->find(kIdTomb)->type_key == "id.blob"
                          && tomb_mount.value().catalog()->find(kIdTomb)->relative_path.empty(),
                      "idasset.collection.closure.tombstone_visible",
                      "tombstone 条目在目录快照中显式可见（is_tombstone、合法 type_key、空 path）");
                tomb_mount.value().close();
            }
            else
            {
                Check(false, "idasset.collection.negative.tombstone_mount", "tombstone 目录夹具应可挂载");
            }
            // 非法 tombstone 负例：空 type_key 或非空 path 仍须拒绝
            const CatalogRecord bad_tomb_type = make_catalog_record(kIdTombBadType, "", "", "", "", 1, true);
            check_error_of(ID::Asset::write_catalog_file(tomb_bad_type_dir,
                               std::span<const CatalogRecord>(&bad_tomb_type, 1)),
                AssetError::InvalidData, "idasset.collection.negative.tombstone_missing_type_rejected",
                "deleted=true 但 type_key 为空 → InvalidData");
            const CatalogRecord bad_tomb_path = make_catalog_record(kIdTombBadPath, "id.blob", "", "",
                "ghost.idasset", 1, true);
            check_error_of(ID::Asset::write_catalog_file(tomb_bad_path_dir,
                               std::span<const CatalogRecord>(&bad_tomb_path, 1)),
                AssetError::InvalidData, "idasset.collection.negative.tombstone_nonempty_path_rejected",
                "deleted=true 但 path 非空 → InvalidData");

            // 头 ID 不同但文件本身完整合法：Blob 的 IDAS 文件（头内 ID=kIdRootA）声明为不同目录 ID → InvalidData
            const std::string blob_idas = read_binary_file(export_dir + "/" + root_rel);
            const bool header_file = !blob_idas.empty()
                && write_binary_file(mismatch_header_dir + "/blob_root.idasset", blob_idas.data(), blob_idas.size());
            const CatalogRecord header_mismatch_record = make_catalog_record(kIdHeaderMismatch, "id.blob",
                "idas.v1", "default", "blob_root.idasset", 1, false);
            const bool header_written = header_file
                && static_cast<bool>(ID::Asset::write_catalog_file(mismatch_header_dir,
                       std::span<const CatalogRecord>(&header_mismatch_record, 1)));
            Check(header_written, "idasset.collection.negative.header_mismatch_fixture",
                  "前置：写出完整合法的 Blob IDAS 文件并声明为不同目录 ID（头 ID=kIdRootA ≠ 目录 ID）");
            if (header_written)
            {
                auto header_mount = AssetCollectionMount::open_directory(mismatch_header_dir);
                if (header_mount)
                {
                    const AssetId header_roots[1] = { kIdHeaderMismatch };
                    check_error_of(ID::Asset::load_collection_closure(header_mount.value(),
                                      std::span<const AssetId>(header_roots, 1), CollectionClosureOptions{}),
                        AssetError::InvalidData, "idasset.collection.closure.header_id_mismatch",
                        "文件完整但 IDAS 头内资产 ID 与目录条目 ID 不同 → InvalidData");
                    header_mount.value().close();
                }
                else
                {
                    Check(false, "idasset.collection.negative.header_mismatch_mount",
                          "头 ID 不同夹具目录应可挂载");
                }
            }

            // 自洽 IDAS 文件：在测试侧把完整合法 Blob IDAS 文件的头 ID 改为 kIdMismatch（与目录 ID 相同），
            // META 类型仍为 id.blob，但目录声明 id.text → TypeMismatch
            std::string self_bytes = blob_idas;
            const bool self_basis = self_bytes.size() >= 32u;
            if (self_basis)
            {
                for (std::size_t index = 0; index < ID::Asset::kAssetIdBytes; ++index)
                {
                    self_bytes[16u + index] = static_cast<char>(kIdMismatch.bytes[index]);
                }
            }
            const bool self_file = self_basis
                && write_binary_file(mismatch_dir + "/self_type.idasset", self_bytes.data(), self_bytes.size());
            const CatalogRecord mismatch_record = make_catalog_record(kIdMismatch, "id.text", "idas.v1", "default",
                "self_type.idasset", 1, false);
            const bool mismatch_written = self_file
                && static_cast<bool>(ID::Asset::write_catalog_file(mismatch_dir,
                       std::span<const CatalogRecord>(&mismatch_record, 1)));
            Check(mismatch_written, "idasset.collection.negative.mismatch_fixture",
                  "前置：独立改写完整 IDAS 头 ID=目录 ID=kIdMismatch（META 类型仍 id.blob，目录声明 id.text）");
            if (mismatch_written)
            {
                auto mismatch_mount = AssetCollectionMount::open_directory(mismatch_dir);
                if (mismatch_mount)
                {
                    const AssetId mismatch_roots[1] = { kIdMismatch };
                    check_error_of(ID::Asset::load_collection_closure(mismatch_mount.value(),
                                      std::span<const AssetId>(mismatch_roots, 1), CollectionClosureOptions{}),
                        AssetError::TypeMismatch, "idasset.collection.closure.type_mismatch",
                        "目录声明类型 id.text 与 IDAS META 类型 id.blob 不符（头 ID 与目录 ID 一致）→ TypeMismatch");
                    mismatch_mount.value().close();
                }
                else
                {
                    Check(false, "idasset.collection.negative.mismatch_mount", "错配目录夹具应可挂载");
                }
            }

            // 非法容器字节
            const bool invalid_file = write_binary_file(invalid_dir + "/bad.idasset", "not-an-idasset-container", 24);
            const CatalogRecord invalid_record = make_catalog_record(kIdInvalid, "id.blob", "idas.v1", "default",
                "bad.idasset", 1, false);
            const bool invalid_written = invalid_file
                && static_cast<bool>(ID::Asset::write_catalog_file(invalid_dir,
                       std::span<const CatalogRecord>(&invalid_record, 1)));
            Check(invalid_written, "idasset.collection.negative.invalid_container_fixture",
                  "前置：写出非 IDAS 字节的条目文件与目录");
            if (invalid_written)
            {
                auto invalid_mount = AssetCollectionMount::open_directory(invalid_dir);
                if (invalid_mount)
                {
                    const AssetId invalid_roots[1] = { kIdInvalid };
                    check_error_of(ID::Asset::load_collection_closure(invalid_mount.value(),
                                      std::span<const AssetId>(invalid_roots, 1), CollectionClosureOptions{}),
                        AssetError::InvalidData, "idasset.collection.closure.invalid_container",
                        "条目字节不是合法 IDAS 容器 → InvalidData");
                    invalid_mount.value().close();
                }
                else
                {
                    Check(false, "idasset.collection.negative.invalid_mount", "非法容器目录夹具应可挂载");
                }
            }
        }

        end_session_checked("idasset.collection.basic.session_end");

        // Manager 未初始化时导出返回 NotInitialized（不触碰目录）
        {
            CollectionExportItem uninit_item[1] = {};
            uninit_item[0] = make_item("root", root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            const std::string_view root_key = "root";
            CollectionExportedEntry scratch[2] = {};
            check_error_of(call_export(export_dir, uninit_item, 1, nullptr, 0, &root_key, 1, scratch, 2),
                AssetError::NotInitialized, "idasset.collection.negative.not_initialized",
                "Manager 未初始化时 export_collection → NotInitialized");
        }
    }

    std::string read_package_entry(const AssetPackage& package, std::string_view path) noexcept
    {
        auto source_result = package.open_source(path);
        if (!source_result)
        {
            return std::string();
        }
        AssetSource source = std::move(source_result).value();
        const std::size_t size = static_cast<std::size_t>(source.size());
        std::string bytes(size, '\0');
        if (size != 0)
        {
            const auto read = source.read_at(0,
                std::span<std::byte>(reinterpret_cast<std::byte*>(bytes.data()), size));
            if (!read)
            {
                return std::string();
            }
        }
        return bytes;
    }

    // ---- 用例 2：旧挂载快照 / 包等价 / trim 后仍可读 ----

    void CaseCollectionSnapshotPackageAndTrim() noexcept
    {
        const std::string snap_dir = TempPath("idasset/collection/snap/export");
        const std::string pkg_dir = TempPath("idasset/collection/snap/pkg");
        const std::string empty_dir = TempPath("idasset/collection/snap/empty");
        const std::string pkg_path = pkg_dir + "/collection.idpak";
        const std::string pkg_no_catalog_path = pkg_dir + "/nocatalog.idpak";
        const std::string pkg_not_package_path = pkg_dir + "/not-a-package.idpak";
        const bool fixtures_ready = reset_directory(snap_dir) && reset_directory(pkg_dir)
            && reset_directory(empty_dir);
        Check(fixtures_ready, "idasset.collection.snap.fixtures_ready", "前置：准备快照/包/空目录夹具");
        if (!fixtures_ready)
        {
            return;
        }
        if (!begin_or_skip("idasset.collection.snap.session"))
        {
            return;
        }

        AssetManager& assets = AssetManager::instance();
        const LoadedHandle root = load_blob_handle(kRootContent);
        const LoadedHandle dep = load_text_handle(kDepContent);
        const LoadedHandle root_c = load_blob_handle(kSecondRootContent);
        const LoadedHandle root_a_conflict = load_blob_handle(kConflictContent);
        const LoadedHandle root_d = load_blob_handle(kRollbackContent);
        const bool handles_ok = root.ok && dep.ok && root_c.ok && root_a_conflict.ok && root_d.ok;
        Check(handles_ok, "idasset.collection.snap.handles_loaded",
              handles_ok ? std::string("前置：加载 5 个测试资源句柄")
                         : IdAssetTest::with_last_error("前置：加载 5 个测试资源句柄失败"));
        if (!handles_ok)
        {
            end_session_checked("idasset.collection.snap.session_end");
            return;
        }

        const std::string root_rel = entry_path_for(kIdRootA);
        const std::string dep_rel = entry_path_for(kIdHardB);
        const std::string root_c_rel = entry_path_for(kIdRootC);
        const std::string root_d_rel = entry_path_for(kIdRootD);

        // 第 1 次导出
        {
            CollectionExportItem items[2] = {};
            items[0] = make_item("root", root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            items[1] = make_item("dep", dep.handle, "id.text", "default", "idas.v1", 2, &kIdHardB, false);
            CollectionReference references[1] = {};
            references[0] = make_reference("root", "dep", ID::Asset::kEmptyAssetId, "id.text", true,
                CollectionReferenceKind::Meta);
            const std::string_view roots[1] = { "root" };
            std::array<CollectionExportedEntry, 4> out{};
            auto exported = call_export(snap_dir, items, 2, references, 1, roots, 1, out.data(), out.size());
            Check(static_cast<bool>(exported), "idasset.collection.snap.export1_ok",
                  "第 1 次导出根 + 硬依赖成功");
            if (exported)
            {
                const CollectionExportSummary summary = exported.value();
                Check(summary.written_entry_count == 2 && summary.reused_entry_count == 0
                          && summary.deduplicated_item_count == 0 && summary.published_entry_count == 2,
                      "idasset.collection.snap.export1_summary",
                      "首次导出摘要：新写 2、复用 0、去重 0、发布 2");
            }
        }

        AssetCollectionMount mount_old;
        {
            auto opened = AssetCollectionMount::open_directory(snap_dir);
            Check(static_cast<bool>(opened), "idasset.collection.snap.old_snapshot_open",
                  "第 1 次导出后打开旧快照挂载点");
            if (opened)
            {
                mount_old = std::move(opened).value();
                const AssetCatalog* const catalog = mount_old.catalog();
                Check(mount_old.is_open() && catalog != nullptr && catalog->entry_count() == 2
                          && catalog->find(kIdRootA) != nullptr && catalog->find(kIdRootC) == nullptr,
                      "idasset.collection.snap.old_snapshot_initial",
                      "旧快照含 2 个条目（根 A 与硬依赖 B），不含稍后追加的 C");
            }
        }

        // 第 2 次导出：复用 A/B 同内容文件，追加根 C
        {
            CollectionExportItem items[3] = {};
            items[0] = make_item("root", root.handle, "id.blob", "", "", 1, &kIdRootA, false);
            items[1] = make_item("dep", dep.handle, "id.text", "default", "idas.v1", 2, &kIdHardB, false);
            items[2] = make_item("rootC", root_c.handle, "id.blob", "", "", 1, &kIdRootC, false);
            CollectionReference references[1] = {};
            references[0] = make_reference("root", "dep", ID::Asset::kEmptyAssetId, "id.text", true,
                CollectionReferenceKind::Meta);
            const std::string_view roots[2] = { "root", "rootC" };
            std::array<CollectionExportedEntry, 6> out{};
            auto exported = call_export(snap_dir, items, 3, references, 1, roots, 2, out.data(), out.size());
            Check(static_cast<bool>(exported), "idasset.collection.snap.export2_ok",
                  "第 2 次导出（复用既有条目 + 追加新根）成功");
            if (exported)
            {
                const CollectionExportSummary summary = exported.value();
                Check(summary.written_entry_count == 1 && summary.reused_entry_count == 2
                          && summary.deduplicated_item_count == 0 && summary.published_entry_count == 3
                          && summary.written_bytes > 0,
                      "idasset.collection.snap.export2_summary",
                      "追加导出摘要：新写 1（C）、复用既有同内容条目 A/B 2、发布 3");
            }
            Check(file_exists(snap_dir + "/" + root_c_rel), "idasset.collection.snap.export2_file",
                  "新根 C 的条目文件已写出");
        }

        AssetCollectionMount mount_new;
        {
            auto opened = AssetCollectionMount::open_directory(snap_dir);
            Check(static_cast<bool>(opened), "idasset.collection.snap.new_snapshot_open",
                  "第 2 次导出后重新打开挂载点");
            if (opened)
            {
                mount_new = std::move(opened).value();
                const AssetCatalog* const catalog = mount_new.catalog();
                Check(catalog != nullptr && catalog->entry_count() == 3 && catalog->find(kIdRootA) != nullptr
                          && catalog->find(kIdHardB) != nullptr && catalog->find(kIdRootC) != nullptr,
                      "idasset.collection.snap.new_snapshot_entries",
                      "新快照含既有 A/B 与新增 C 共 3 个条目");
            }
        }
        const AssetCatalog* const old_catalog = mount_old.catalog();
        Check(old_catalog != nullptr && old_catalog->entry_count() == 2
                  && old_catalog->find(kIdRootC) == nullptr && old_catalog->find(kIdRootA) != nullptr,
              "idasset.collection.snap.old_snapshot_immutable",
              "追加导出后旧挂载快照仍只含 2 个旧条目（快照不可变）");

        // 第 3 次导出：同稳定 ID 不同内容触发冲突并回滚本次新写出的条目文件
        {
            const std::string catalog_before = read_binary_file(snap_dir + "/catalog.json");
            const std::string root_a_before = read_binary_file(snap_dir + "/" + root_rel);
            const std::string root_c_before = read_binary_file(snap_dir + "/" + root_c_rel);
            CollectionExportItem items[3] = {};
            items[0] = make_item("rootD", root_d.handle, "id.blob", "", "", 1, &kIdRootD, false);
            items[1] = make_item("rootA2", root_a_conflict.handle, "id.blob", "", "", 1, &kIdRootA, false);
            items[2] = make_item("dep", dep.handle, "id.text", "default", "idas.v1", 2, &kIdHardB, false);
            CollectionReference references[1] = {};
            references[0] = make_reference("rootA2", "dep", ID::Asset::kEmptyAssetId, "id.text", true,
                CollectionReferenceKind::Meta);
            const std::string_view roots[2] = { "rootD", "rootA2" };
            std::array<CollectionExportedEntry, 6> out{};
            check_error_of(call_export(snap_dir, items, 3, references, 1, roots, 2, out.data(), out.size()),
                AssetError::InvalidData, "idasset.collection.snap.conflict_rejected",
                "同稳定 ID 不同内容条目冲突 → InvalidData（不覆盖旧快照内容）");
            Check(read_binary_file(snap_dir + "/catalog.json") == catalog_before
                      && read_binary_file(snap_dir + "/" + root_rel) == root_a_before
                      && read_binary_file(snap_dir + "/" + root_c_rel) == root_c_before,
                  "idasset.collection.snap.conflict_keeps_files",
                  "冲突失败后既有 catalog.json 与既有条目文件字节保持不变");
            Check(!file_exists(snap_dir + "/" + root_d_rel),
                  "idasset.collection.snap.conflict_rollback_removes_new_file",
                  "失败前已新写出的 rootD 条目文件被回滚删除，不留可见半成品");
            const AssetCatalog* const catalog_after = mount_new.catalog();
            Check(catalog_after != nullptr && catalog_after->entry_count() == 3,
                  "idasset.collection.snap.conflict_snapshot_intact",
                  "失败导出不影响已打开的目录快照（仍 3 条目）");
        }

        const AssetId roots_a[1] = { kIdRootA };
        const AssetId roots_c[1] = { kIdRootC };

        // .idpak 包等价
        {
            const bool packaged = static_cast<bool>(ID::Asset::write_collection_package(snap_dir, pkg_path));
            Check(packaged && file_exists(pkg_path), "idasset.collection.pkg.write_ok",
                  "write_collection_package 把导出目录打成 .idpak 包成功");
            const std::string dir_catalog = read_binary_file(snap_dir + "/catalog.json");
            Check(!dir_catalog.empty(), "idasset.collection.pkg.catalog_precondition",
                  "前置：读取目录 catalog.json 字节");

            auto package_result = AssetPackage::open_file(pkg_path, 4u * 1024u * 1024u);
            Check(static_cast<bool>(package_result), "idasset.collection.pkg.open_ok",
                  "AssetPackage::open_file 打开包成功");
            if (package_result && !dir_catalog.empty())
            {
                AssetPackage package = std::move(package_result).value();
                const AssetPackageEntry* const catalog_entry = package.find(ID::Asset::kCatalogFileName);
                Check(catalog_entry != nullptr && catalog_entry->stored_bytes == dir_catalog.size()
                          && ID::Asset::is_empty_asset_id(catalog_entry->asset_id),
                      "idasset.collection.pkg.catalog_entry",
                      "包内 catalog.json 条目存在、字节长度与目录文件一致且资产 ID 全零");
                Check(read_package_entry(package, ID::Asset::kCatalogFileName) == dir_catalog,
                      "idasset.collection.pkg.catalog_bytes_equal",
                      "包内 catalog.json 字节与目录 catalog.json 完全一致");
                struct EntryExpectation
                {
                    const std::string*  path    = nullptr;
                    AssetId             id{};
                };
                const EntryExpectation expectations[3] = {
                    EntryExpectation{ &root_rel, kIdRootA },
                    EntryExpectation{ &dep_rel, kIdHardB },
                    EntryExpectation{ &root_c_rel, kIdRootC },
                };
                bool all_entries_ok = true;
                for (const EntryExpectation& expectation : expectations)
                {
                    const AssetPackageEntry* const entry = package.find(*expectation.path);
                    const std::string directory_bytes = read_binary_file(snap_dir + "/" + *expectation.path);
                    if (entry == nullptr || entry->asset_id != expectation.id
                        || entry->stored_bytes != directory_bytes.size()
                        || read_package_entry(package, *expectation.path) != directory_bytes)
                    {
                        all_entries_ok = false;
                    }
                }
                Check(all_entries_ok, "idasset.collection.pkg.entry_bytes_equal",
                      "包内 3 个条目路径、资产 ID 与字节与目录条目文件逐字节一致");
                package.close();
            }
        }

        AssetCollectionMount pkg_mount;
        {
            auto opened = AssetCollectionMount::open_package(pkg_path);
            Check(static_cast<bool>(opened), "idasset.collection.pkg.mount_open",
                  "open_package 打开 .idpak 包挂载点成功");
            if (opened)
            {
                pkg_mount = std::move(opened).value();
                Check(pkg_mount.is_open() && pkg_mount.storage_kind() == CollectionStorage::Package
                          && pkg_mount.catalog() != nullptr && pkg_mount.catalog()->entry_count() == 3,
                      "idasset.collection.pkg.mount_entries",
                      "包挂载点存储大类为 Package，目录快照含 3 个条目");
                const AssetCatalog* const dir_catalog = mount_new.catalog();
                const AssetCatalog* const pkg_catalog = pkg_mount.catalog();
                if (dir_catalog != nullptr && pkg_catalog != nullptr)
                {
                    bool entries_equal = true;
                    for (const AssetId& id : { kIdRootA, kIdHardB, kIdRootC })
                    {
                        const CatalogEntry* const left = dir_catalog->find(id);
                        const CatalogEntry* const right = pkg_catalog->find(id);
                        if (left == nullptr || right == nullptr || left->type_key != right->type_key
                            || left->format_key != right->format_key || left->layout_key != right->layout_key
                            || left->variant != right->variant || left->relative_path != right->relative_path
                            || left->revision != right->revision || left->is_tombstone != right->is_tombstone
                            || left->dependencies.size() != right->dependencies.size())
                        {
                            entries_equal = false;
                            break;
                        }
                        for (std::size_t index = 0; index < left->dependencies.size(); ++index)
                        {
                            const CatalogDependency& lhs_dep = left->dependencies[index];
                            const CatalogDependency& rhs_dep = right->dependencies[index];
                            if (lhs_dep.asset_id != rhs_dep.asset_id || lhs_dep.type_key != rhs_dep.type_key
                                || lhs_dep.is_hard != rhs_dep.is_hard)
                            {
                                entries_equal = false;
                                break;
                            }
                        }
                        if (!entries_equal)
                        {
                            break;
                        }
                    }
                    Check(entries_equal, "idasset.collection.pkg.catalog_equivalent",
                          "包挂载目录与目录挂载目录的 3 个条目字段与依赖完全等价");
                }
            }
        }

        // 目录闭包与包闭包等价
        {
            auto dir_closure_result = ID::Asset::load_collection_closure(mount_new,
                std::span<const AssetId>(roots_a, 1), CollectionClosureOptions{});
            auto pkg_closure_result = ID::Asset::load_collection_closure(pkg_mount,
                std::span<const AssetId>(roots_a, 1), CollectionClosureOptions{});
            Check(static_cast<bool>(dir_closure_result) && static_cast<bool>(pkg_closure_result),
                  "idasset.collection.pkg.closure_loaded",
                  "目录挂载与包挂载都能按根 ID 加载硬依赖闭包");
            if (dir_closure_result && pkg_closure_result)
            {
                AssetCollectionClosure dir_closure = std::move(dir_closure_result).value();
                AssetCollectionClosure pkg_closure = std::move(pkg_closure_result).value();
                const std::span<const CollectionClosureMember> dir_members = dir_closure.members();
                const std::span<const CollectionClosureMember> pkg_members = pkg_closure.members();
                bool members_equal = dir_members.size() == 2 && pkg_members.size() == 2;
                if (members_equal)
                {
                    for (std::size_t index = 0; index < 2; ++index)
                    {
                        const CollectionClosureMember& lhs = dir_members[index];
                        const CollectionClosureMember& rhs = pkg_members[index];
                        if (lhs.asset_id != rhs.asset_id || lhs.type_key != rhs.type_key
                            || lhs.format_key != rhs.format_key || lhs.layout_key != rhs.layout_key
                            || lhs.variant != rhs.variant || lhs.relative_path != rhs.relative_path
                            || lhs.revision != rhs.revision || lhs.is_root != rhs.is_root
                            || lhs.is_fully_resident != rhs.is_fully_resident)
                        {
                            members_equal = false;
                            break;
                        }
                    }
                }
                Check(members_equal, "idasset.collection.pkg.closure_members_equal",
                      "目录闭包与包闭包的成员数量、顺序与字段完全等价");
                auto dir_root_lease = dir_closure.acquire(kIdRootA);
                auto pkg_root_lease = pkg_closure.acquire(kIdRootA);
                Check(static_cast<bool>(dir_root_lease) && static_cast<bool>(pkg_root_lease)
                          && bytes_equal(dir_root_lease.value().view(), kRootContent)
                          && bytes_equal(pkg_root_lease.value().view(), kRootContent),
                      "idasset.collection.pkg.closure_root_bytes_equal",
                      "目录与包闭包 acquire(根) 字节都等于原 Blob 载荷");
                auto dir_dep_lease = dir_closure.acquire(kIdHardB);
                auto pkg_dep_lease = pkg_closure.acquire(kIdHardB);
                Check(static_cast<bool>(dir_dep_lease) && static_cast<bool>(pkg_dep_lease)
                          && bytes_equal(dir_dep_lease.value().view(), kDepContent)
                          && bytes_equal(pkg_dep_lease.value().view(), kDepContent),
                      "idasset.collection.pkg.closure_dep_bytes_equal",
                      "目录与包闭包 acquire(硬依赖) 字节都等于原 Text 载荷");
                AssetId dir_soft[1] = {};
                AssetId pkg_soft[1] = {};
                auto dir_soft_result = dir_closure.soft_dependencies(std::span<AssetId>(dir_soft, 1));
                auto pkg_soft_result = pkg_closure.soft_dependencies(std::span<AssetId>(pkg_soft, 1));
                Check(static_cast<bool>(dir_soft_result) && static_cast<bool>(pkg_soft_result)
                          && dir_soft_result.value() == 0 && pkg_soft_result.value() == 0,
                      "idasset.collection.pkg.closure_soft_equal",
                      "目录与包闭包的软依赖列表都为空（根 A 只有硬依赖 B）");
                dir_closure.close();
                pkg_closure.close();
            }
            auto pkg_c_closure = ID::Asset::load_collection_closure(pkg_mount,
                std::span<const AssetId>(roots_c, 1), CollectionClosureOptions{});
            Check(static_cast<bool>(pkg_c_closure) && pkg_c_closure.value().member_count() == 1
                      && pkg_c_closure.value().members()[0].asset_id == kIdRootC
                      && pkg_c_closure.value().members()[0].is_root,
                  "idasset.collection.pkg.single_root_closure",
                  "包挂载按根 C 加载单成员闭包（无依赖）成功");
            if (pkg_c_closure)
            {
                auto root_c_lease = pkg_c_closure.value().acquire(kIdRootC);
                Check(static_cast<bool>(root_c_lease)
                          && bytes_equal(root_c_lease.value().view(), kSecondRootContent),
                      "idasset.collection.pkg.single_root_bytes",
                      "包闭包 acquire(C) 字节等于原 Blob 载荷");
                pkg_c_closure.value().close();
            }
        }

        // 包条目 CRC 实际损坏反例：篡改包内 catalog.json（非 IDAS，无内层容器 CRC）条目字节；读回必须失败
        {
            const std::string tampered_path = pkg_dir + "/tampered-catalog.idpak";
            auto probe_result = AssetPackage::open_file(pkg_path, 4u * 1024u * 1024u);
            Check(static_cast<bool>(probe_result), "idasset.collection.pkg.tamper_probe_open",
                  "前置：打开原包定位 catalog.json 条目区间");
            bool has_catalog_entry = false;
            std::uint64_t catalog_offset = 0;
            std::uint64_t catalog_bytes = 0;
            if (probe_result)
            {
                AssetPackage probe = std::move(probe_result).value();
                const AssetPackageEntry* const catalog_entry = probe.find(ID::Asset::kCatalogFileName);
                if (catalog_entry != nullptr)
                {
                    has_catalog_entry = true;
                    catalog_offset = catalog_entry->data_offset;
                    catalog_bytes = catalog_entry->stored_bytes;
                }
                probe.close();
            }
            const std::string package_bytes = read_binary_file(pkg_path);
            std::string tampered = package_bytes;
            bool mutated = false;
            if (has_catalog_entry && catalog_bytes != 0
                && catalog_offset <= static_cast<std::uint64_t>(tampered.size())
                && catalog_bytes <= static_cast<std::uint64_t>(tampered.size()) - catalog_offset)
            {
                const std::size_t begin = static_cast<std::size_t>(catalog_offset);
                const std::size_t end = begin + static_cast<std::size_t>(catalog_bytes);
                const std::string needle = "\"revision\":1";
                const std::size_t position = tampered.find(needle, begin);
                if (position != std::string::npos && position + needle.size() <= end)
                {
                    // 只把条目数据区内的 revision 1 改成 2：索引导航与条目表项不变（索引 CRC 仍有效），
                    // 篡改后字节仍是合法目录 JSON，因此仅包条目 CRC 能发现损坏
                    tampered[position + needle.size() - 1u] = '2';
                    mutated = true;
                }
            }
            Check(mutated, "idasset.collection.pkg.tamper_fixture",
                  "前置：在包数据区把 catalog.json 条目的 revision 1 改为 2（索引区与条目表未改）");
            if (mutated)
            {
                const bool written = write_binary_file(tampered_path, tampered.data(), tampered.size());
                Check(written, "idasset.collection.pkg.tamper_written",
                      "前置：写出 catalog.json 条目字节被篡改的 .idpak");
                const std::span<const std::byte> tampered_catalog(
                    reinterpret_cast<const std::byte*>(tampered.data()) + static_cast<std::size_t>(catalog_offset),
                    static_cast<std::size_t>(catalog_bytes));
                auto reparsed = AssetCatalog::parse(tampered_catalog);
                Check(static_cast<bool>(reparsed), "idasset.collection.pkg.tamper_json_still_valid",
                      "篡改后的 catalog.json 字节仍可解析为合法目录（非 IDAS，无内层容器 CRC 可依赖）");
                if (reparsed)
                {
                    reparsed.value().close();
                }
                auto tampered_package = AssetPackage::open_file(tampered_path, 4u * 1024u * 1024u);
                Check(written && static_cast<bool>(tampered_package),
                      "idasset.collection.pkg.tamper_open_index_only",
                      "open_file 只核对索引区 CRC：数据区 catalog 条目被篡改时仍能建立索引快照");
                if (tampered_package)
                {
                    AssetPackage package = std::move(tampered_package).value();
                    check_error_of(package.verify(ID::Asset::kCatalogFileName), AssetError::InvalidData,
                        "idasset.collection.pkg.tamper_verify_detects",
                        "包条目 CRC 核对 catalog.json 完整存储字节 → InvalidData");
                    Check(static_cast<bool>(package.verify(root_rel)),
                          "idasset.collection.pkg.tamper_other_entry_ok",
                          "其它未篡改条目的包条目 CRC 仍通过（按条目区间校验）");
                    package.close();
                }
                check_error_of(AssetCollectionMount::open_package(tampered_path), AssetError::InvalidData,
                    "idasset.collection.pkg.tamper_readback_rejected",
                    "读回含被篡改 catalog.json 条目的包挂载点必须失败（包条目 CRC 不符 → InvalidData）");
            }
        }

        // 包/挂载反例
        {
            check_error_of(ID::Asset::write_collection_package("relative/dir", pkg_path),
                AssetError::InvalidData, "idasset.collection.pkg.relative_directory",
                "write_collection_package 相对目录 → InvalidData");
            check_error_of(ID::Asset::write_collection_package(TempPath("idasset/collection/snap/missing_dir"),
                              pkg_not_package_path),
                AssetError::IoError, "idasset.collection.pkg.missing_directory",
                "目录不存在 → IoError");
            check_error_of(ID::Asset::write_collection_package(empty_dir, pkg_not_package_path),
                AssetError::IoError, "idasset.collection.pkg.empty_directory_no_catalog",
                "目录缺少 catalog.json → IoError");
            check_error_of(ID::Asset::write_collection_package(snap_dir, "relative/path.idpak"),
                AssetError::InvalidData, "idasset.collection.pkg.relative_package_path",
                "包目标相对路径 → InvalidData");
            check_error_of(AssetCollectionMount::open_package(TempPath("idasset/collection/snap/pkg/missing.idpak")),
                AssetError::IoError, "idasset.collection.pkg.open_missing",
                "open_package 目标包不存在 → IoError");

            const bool note_written = write_text_file(pkg_not_package_path, "not an idpak file");
            Check(note_written, "idasset.collection.pkg.non_package_fixture",
                  "前置：写出非包文件夹具");
            if (note_written)
            {
                check_error_of(AssetCollectionMount::open_package(pkg_not_package_path),
                    AssetError::InvalidData, "idasset.collection.pkg.open_non_package",
                    "open_package 非 IDPK 文件 → InvalidData");
            }

            AssetPackageWriteEntry no_catalog_entry{};
            copy_text(no_catalog_entry.path, sizeof(no_catalog_entry.path), "x.bin");
            const std::byte no_catalog_bytes[1] = { std::byte{ 0x11 } };
            no_catalog_entry.bytes = no_catalog_bytes;
            no_catalog_entry.size = 1;
            no_catalog_entry.alignment = static_cast<std::uint16_t>(ID::Asset::kIdpakDataStartAlignment);
            no_catalog_entry.is_required = true;
            const bool no_catalog_written = static_cast<bool>(ID::Asset::write_package_file(
                pkg_no_catalog_path, std::span<const AssetPackageWriteEntry>(&no_catalog_entry, 1)));
            Check(no_catalog_written, "idasset.collection.pkg.no_catalog_fixture",
                  "前置：写出不含 catalog.json 的合法 .idpak 夹具");
            if (no_catalog_written)
            {
                check_error_of(AssetCollectionMount::open_package(pkg_no_catalog_path),
                    AssetError::IoError, "idasset.collection.pkg.open_package_without_catalog",
                    "包内缺少 catalog.json 条目 → IoError");
            }

            check_error_of(AssetCollectionMount::open_directory("relative/dir"),
                AssetError::InvalidData, "idasset.collection.mount.directory_relative",
                "open_directory 相对路径 → InvalidData");
            check_error_of(AssetCollectionMount::open_directory(TempPath("idasset/collection/snap/missing_dir")),
                AssetError::IoError, "idasset.collection.mount.directory_missing",
                "open_directory 目录不存在 → IoError");
            check_error_of(AssetCollectionMount::open_directory(empty_dir),
                AssetError::IoError, "idasset.collection.mount.directory_no_catalog",
                "open_directory 无 catalog.json → IoError");

            AssetCollectionMount default_mount;
            Check(!default_mount.is_open() && default_mount.storage_kind() == CollectionStorage::Directory
                      && default_mount.catalog() == nullptr,
                  "idasset.collection.mount.default_state",
                  "默认挂载点未打开、storage_kind 返回 Directory、catalog() 为空");
            default_mount.close();
            Check(!default_mount.is_open(), "idasset.collection.mount.default_close_idempotent",
                  "默认挂载点 close() 幂等");
        }

        // trim 与旧快照/租约可读性
        {
            auto hold_result = ID::Asset::load_collection_closure(mount_new,
                std::span<const AssetId>(roots_a, 1), CollectionClosureOptions{});
            Check(static_cast<bool>(hold_result), "idasset.collection.trim.closure_loaded",
                  "trim 取证前从新挂载快照加载根 A 闭包");
            if (hold_result)
            {
                AssetCollectionClosure hold = std::move(hold_result).value();
                {
                    const auto trim_blocked = assets.trim_to_budget(0);
                    Check(!trim_blocked && trim_blocked.error() == AssetError::OutOfBudget,
                          "idasset.collection.trim.blocked_by_closure_leases",
                          "闭包强持有租约时 trim_to_budget(0) 不强删有租约数据 → OutOfBudget");
                }
                {
                    auto lease = hold.acquire(kIdRootA);
                    Check(static_cast<bool>(lease) && bytes_equal(lease.value().view(), kRootContent),
                          "idasset.collection.trim.closure_readable_after_blocked_trim",
                          "trim 被租约阻止后闭包仍可按 ID 取得租约并读到原内容");
                }
                const AssetCatalog* const old_catalog = mount_old.catalog();
                const AssetCatalog* const new_catalog = mount_new.catalog();
                Check(old_catalog != nullptr && old_catalog->entry_count() == 2
                          && new_catalog != nullptr && new_catalog->entry_count() == 3,
                      "idasset.collection.trim.mounted_snapshots_readable_after_blocked_trim",
                      "trim 被阻止后已挂载旧快照（2 条）与新快照（3 条）仍可读");
                hold.close();
            }
            const auto trim_after = assets.trim_to_budget(0);
            Check(static_cast<bool>(trim_after), "idasset.collection.trim.success_after_closure_closed",
                  "释放全部闭包租约后 trim_to_budget(0) 回收全部无租约槽位成功");

            const AssetCatalog* const old_catalog = mount_old.catalog();
            const AssetCatalog* const new_catalog = mount_new.catalog();
            const AssetCatalog* const pkg_catalog = pkg_mount.catalog();
            Check(old_catalog != nullptr && old_catalog->entry_count() == 2
                      && old_catalog->find(kIdRootA) != nullptr && old_catalog->find(kIdRootC) == nullptr,
                  "idasset.collection.trim.old_snapshot_readable_after_trim",
                  "trim 成功后已挂载旧快照仍可读且保持 2 条（不含 C）");
            Check(new_catalog != nullptr && new_catalog->entry_count() == 3
                      && pkg_catalog != nullptr && pkg_catalog->entry_count() == 3,
                  "idasset.collection.trim.other_snapshots_readable_after_trim",
                  "trim 成功后新目录快照与包快照仍各含 3 条");
            {
                auto reopen_old = ID::Asset::load_collection_closure(mount_old,
                    std::span<const AssetId>(roots_a, 1), CollectionClosureOptions{});
                Check(static_cast<bool>(reopen_old) && reopen_old.value().member_count() == 2,
                      "idasset.collection.trim.reopen_old_snapshot_by_id",
                      "trim 后从旧挂载快照按根 ID 重新加载闭包成功（2 成员）");
                if (reopen_old)
                {
                    auto lease = reopen_old.value().acquire(kIdRootA);
                    Check(static_cast<bool>(lease) && bytes_equal(lease.value().view(), kRootContent),
                          "idasset.collection.trim.reopen_old_snapshot_content",
                          "trim 后复开旧快照闭包内容仍等于原 Blob 载荷");
                    reopen_old.value().close();
                }
            }
            {
                auto reopen_pkg = ID::Asset::load_collection_closure(pkg_mount,
                    std::span<const AssetId>(roots_c, 1), CollectionClosureOptions{});
                Check(static_cast<bool>(reopen_pkg) && reopen_pkg.value().member_count() == 1,
                      "idasset.collection.trim.reopen_package_snapshot_by_id",
                      "trim 后从包挂载快照按根 C 重新加载单成员闭包成功");
                if (reopen_pkg)
                {
                    auto lease = reopen_pkg.value().acquire(kIdRootC);
                    Check(static_cast<bool>(lease)
                              && bytes_equal(lease.value().view(), kSecondRootContent),
                          "idasset.collection.trim.reopen_package_snapshot_content",
                          "trim 后复开包快照闭包内容仍等于原 Blob 载荷");
                    reopen_pkg.value().close();
                }
            }
        }

        mount_old.close();
        mount_new.close();
        pkg_mount.close();
        Check(!mount_old.is_open() && !mount_new.is_open() && !pkg_mount.is_open(),
              "idasset.collection.snap.mounts_closed", "全部挂载点 close() 后关闭");
        end_session_checked("idasset.collection.snap.session_end");
    }

    // ---- 用例 3：分块流送（打开/基础与完整驻留/预算拒绝/租约存活/损坏块校验/包条目与源） ----

    void CaseStreamingChunksCorrectness() noexcept
    {
        const std::string stream_dir = TempPath("idasset/stream/basic");
        const std::string good_path = stream_dir + "/good.idasset";
        const std::string corrupt_data_path = stream_dir + "/corrupt_data.idasset";
        const std::string corrupt_meta_path = stream_dir + "/corrupt_meta.idasset";
        const std::string bad_magic_path = stream_dir + "/bad_magic.idasset";
        const std::string short_path = stream_dir + "/short.idasset";
        const std::string pkg_path = stream_dir + "/payload.idpak";
        const bool fixtures_ready = reset_directory(stream_dir);
        Check(fixtures_ready, "idasset.stream.fixtures_ready", "前置：准备流送与损坏块夹具目录");
        if (!fixtures_ready)
        {
            return;
        }

        std::vector<std::byte> payload(4096);
        for (std::size_t index = 0; index < payload.size(); ++index)
        {
            payload[index] = static_cast<std::byte>((index * 31u + 7u) & 0xFFu);
        }
        const std::span<const std::byte> payload_span(payload.data(), payload.size());

        if (!begin_or_skip("idasset.stream.session"))
        {
            return;
        }
        {
            auto loaded = AssetManager::instance().load_memory<Blob>(payload_span);
            Check(static_cast<bool>(loaded), "idasset.stream.fixture_blob_loaded",
                  "前置：加载 4KiB 固定模式 Blob 句柄");
            if (loaded)
            {
                AssetLease<Blob> lease = std::move(loaded).value();
                SaveOptions options{};
                options.asset_id = kStreamAssetId;
                options.revision = 5;
                const AssetHandle handle = lease.handle();
                const auto saved = AssetManager::instance().save_to_file(handle, good_path, options);
                Check(static_cast<bool>(saved), "idasset.stream.fixture_saved",
                      "以默认 IDAS v1 格式写出 3 块容器（META/DESC/DATA）");
                lease.reset();
            }
        }
        end_session_checked("idasset.stream.session_end");

        const std::string file_bytes = read_binary_file(good_path);
        Check(!file_bytes.empty(), "idasset.stream.fixture_file_nonempty",
              "前置：读取 IDAS 容器文件字节");
        if (file_bytes.empty())
        {
            return;
        }
        const std::span<const std::byte> file_span = std::as_bytes(
            std::span<const char>(file_bytes.data(), file_bytes.size()));

        {
            AssetStreaming unopened;
            Check(!unopened.is_open() && unopened.container_bytes() == 0 && unopened.chunk_count() == 0
                      && unopened.chunks().empty()
                      && unopened.find_chunk(ID::Asset::kChunkKindData, 0) == nullptr
                      && !unopened.is_base_ready() && !unopened.is_fully_resident(),
                  "idasset.stream.unopened_state",
                  "默认未打开快照：is_open 为假、长度/块数/视图为空、find 返回 nullptr");
            check_error_of(unopened.ensure_base(), AssetError::InvalidData,
                "idasset.stream.unopened_ensure_base", "未打开 ensure_base → InvalidData");
            check_error_of(unopened.base_info(), AssetError::InvalidData,
                "idasset.stream.unopened_base_info", "未打开 base_info → InvalidData");
            check_error_of(unopened.pin_chunk(0), AssetError::InvalidData,
                "idasset.stream.unopened_pin_chunk", "未打开 pin_chunk → InvalidData");
            check_error_of(unopened.pin_range(0, 0, 0), AssetError::InvalidData,
                "idasset.stream.unopened_pin_range", "未打开 pin_range → InvalidData");
            check_error_of(unopened.update(), AssetError::InvalidData,
                "idasset.stream.unopened_update", "未打开 update → InvalidData");
            const StreamingStats unopened_stats = unopened.stats();
            Check(unopened_stats.pinned_chunks == 0 && unopened_stats.pinned_bytes == 0
                      && unopened_stats.budget_bytes == 0 && unopened_stats.verified_bytes == 0
                      && unopened_stats.hits == 0 && unopened_stats.misses == 0
                      && unopened_stats.evictions == 0 && unopened_stats.verify_failures == 0,
                  "idasset.stream.unopened_stats", "未打开 stats 全零");
            unopened.close();
            unopened.close();
        }

        std::size_t meta_index = 0;
        std::size_t desc_index = 0;
        std::size_t data_index = 0;
        StreamingChunkDesc meta_chunk{};
        StreamingChunkDesc desc_chunk{};
        StreamingChunkDesc data_chunk{};
        bool chunks_ok = false;

        auto opened = AssetStreaming::open_file(good_path);
        Check(static_cast<bool>(opened), "idasset.stream.open_ok",
              "open_file 只读头与块表打开 IDAS v1 容器成功");
        if (opened)
        {
            AssetStreaming stream = std::move(opened).value();
            const std::span<const StreamingChunkDesc> chunks = stream.chunks();
            Check(stream.is_open() && stream.container_bytes() == file_bytes.size()
                      && stream.chunk_count() == 3 && chunks.size() == 3,
                  "idasset.stream.open_header",
                  "打开后 is_open、容器长度等于文件字节数、块表为 3 块（META/DESC/DATA）");
            const StreamingChunkDesc* const meta_desc = stream.find_chunk(ID::Asset::kChunkKindMeta, 0);
            const StreamingChunkDesc* const desc_desc = stream.find_chunk(ID::Asset::kChunkKindDesc, 0);
            const StreamingChunkDesc* const data_desc = stream.find_chunk(ID::Asset::kChunkKindData, 0);
            Check(meta_desc != nullptr && desc_desc != nullptr && data_desc != nullptr
                      && stream.find_chunk(ID::Asset::kChunkKindData, 1) == nullptr
                      && stream.find_chunk(ID::Asset::make_ias_fourcc('X', 'X', 'X', 'X'), 0) == nullptr,
                  "idasset.stream.find_chunks",
                  "find_chunk 命中 META/DESC/DATA 序号 0；未知 kind 或不存在序号返回 nullptr");
            if (meta_desc != nullptr && desc_desc != nullptr && data_desc != nullptr)
            {
                chunks_ok = true;
                meta_index = static_cast<std::size_t>(meta_desc - chunks.data());
                desc_index = static_cast<std::size_t>(desc_desc - chunks.data());
                data_index = static_cast<std::size_t>(data_desc - chunks.data());
                meta_chunk = *meta_desc;
                desc_chunk = *desc_desc;
                data_chunk = *data_desc;

                bool desc_fields_ok = true;
                for (const StreamingChunkDesc& desc : chunks)
                {
                    const bool alignment_ok = desc.alignment >= 1 && desc.alignment <= 4096
                        && (desc.alignment & (desc.alignment - 1)) == 0;
                    if (desc.ordinal != 0 || !desc.is_known || !desc.is_required
                        || desc.compression != ID::Asset::kIdasCompressionNone
                        || desc.stored_bytes != desc.decoded_bytes || !alignment_ok
                        || desc.offset < ID::Asset::kIdasHeaderBytes
                        || desc.offset > stream.container_bytes()
                        || desc.stored_bytes > stream.container_bytes() - desc.offset
                        || (desc.offset % desc.alignment) != 0)
                    {
                        desc_fields_ok = false;
                    }
                }
                Check(desc_fields_ok, "idasset.stream.chunk_desc_fields",
                      "v1 已知块描述：序号 0、必需、零压缩、解码/存储等长、偏移对齐且落在容器内");
                Check(meta_desc->stored_bytes <= ID::Asset::kIdasMaxMetaBytes
                          && desc_desc->stored_bytes <= ID::Asset::kIdasMaxDescBytes
                          && data_desc->stored_bytes == payload.size()
                          && data_desc->decoded_bytes == payload.size(),
                      "idasset.stream.chunk_sizes",
                      "META/DESC 不超上限；DATA 块存储与解码字节等于 4KiB 载荷长度");

                Check(!stream.is_base_ready() && !stream.is_fully_resident(),
                      "idasset.stream.pre_base_state",
                      "打开后尚未基础就绪、尚未完整驻留");
                check_error_of(stream.base_info(), AssetError::NotReady,
                    "idasset.stream.base_info_not_ready",
                    "尚未 ensure_base 时 base_info → NotReady");
                const StreamingStats pre_stats = stream.stats();
                Check(pre_stats.pinned_chunks == 0 && pre_stats.pinned_bytes == 0
                          && pre_stats.budget_bytes == ID::Asset::kStreamingDefaultBudgetBytes
                          && pre_stats.verified_bytes == 0 && pre_stats.hits == 0 && pre_stats.misses == 0
                          && pre_stats.evictions == 0 && pre_stats.verify_failures == 0,
                      "idasset.stream.pre_base_stats",
                      "打开后未读取任何块：驻留 0、默认预算、累计计数全零");

                auto base = stream.ensure_base();
                Check(static_cast<bool>(base) && stream.is_base_ready(),
                      "idasset.stream.ensure_base_ok", "ensure_base pin 并校验 META 成功");
                auto base_again = stream.ensure_base();
                Check(static_cast<bool>(base_again), "idasset.stream.ensure_base_idempotent",
                      "ensure_base 幂等：再次调用成功");
                auto info_result = stream.base_info();
                Check(static_cast<bool>(info_result), "idasset.stream.base_info_ok",
                      "基础就绪后 base_info 成功");
                if (info_result)
                {
                    const StreamingBaseInfo info = info_result.value();
                    Check(info.asset_id == kStreamAssetId
                              && info.schema_version == ID::Asset::kBuiltinSchemaVersion
                              && info.revision == 5 && std::string_view(info.type_key) == "id.blob"
                              && std::string_view(info.format_key) == "idas.v1"
                              && std::string_view(info.layout_key) == "default"
                              && std::string_view(info.variant).empty(),
                          "idasset.stream.base_info_fields",
                          "META 解析：头资产 ID、schema=1、revision=5、id.blob/idas.v1/default");
                }
                const StreamingStats base_stats = stream.stats();
                Check(base_stats.pinned_chunks == 1
                          && base_stats.pinned_bytes == meta_desc->stored_bytes
                          && base_stats.verified_bytes == meta_desc->stored_bytes
                          && base_stats.misses == 1 && base_stats.hits == 0
                          && base_stats.verify_failures == 0,
                      "idasset.stream.ensure_base_stats",
                      "ensure_base 后仅 META 驻留，misses=1、verified_bytes=META 字节");

                {
                    auto meta_hit = stream.pin_chunk(meta_index);
                    Check(static_cast<bool>(meta_hit), "idasset.stream.pin_meta_hit",
                          "已驻留 META 再 pin 直接命中");
                    if (meta_hit)
                    {
                        AssetChunkLease lease = std::move(meta_hit).value();
                        Check(lease.is_valid() && lease.chunk_index() == meta_index && lease.offset() == 0
                                  && lease.size() == meta_desc->decoded_bytes
                                  && lease.desc().kind == ID::Asset::kChunkKindMeta
                                  && lease.desc().checksum == meta_desc->checksum,
                              "idasset.stream.meta_lease_fields",
                              "META 租约字段：块序号/偏移 0/整块长度/描述与块表一致");
                        lease.reset();
                        Check(!lease.is_valid(), "idasset.stream.meta_lease_reset",
                              "租约 reset() 后无效");
                    }
                    Check(stream.stats().hits == 1 && stream.stats().misses == 1,
                          "idasset.stream.meta_hit_counted",
                          "命中已驻留块计入 hits（hits=1、misses=1）");
                }

                {
                    auto data_pin = stream.pin_chunk(ID::Asset::kChunkKindData, 0);
                    Check(static_cast<bool>(data_pin), "idasset.stream.pin_data_ok",
                          "按 (DATA,0) pin 整块按需读取并核对 CRC 成功");
                    if (data_pin)
                    {
                        AssetChunkLease lease = std::move(data_pin).value();
                        Check(lease.is_valid() && lease.chunk_index() == data_index && lease.offset() == 0
                                  && lease.size() == payload.size()
                                  && lease.desc().kind == ID::Asset::kChunkKindData
                                  && lease.desc().stored_bytes == data_desc->stored_bytes
                                  && lease.desc().checksum == data_desc->checksum,
                              "idasset.stream.data_lease_fields",
                              "DATA 租约字段：整块长度 4KiB、描述与块表一致");
                        Check(bytes_equal(lease.bytes(), payload_span),
                              "idasset.stream.data_lease_bytes",
                              "DATA 块字节等于原始 Blob 载荷");
                        const StreamingStats pin_stats = stream.stats();
                        Check(pin_stats.pinned_chunks == 2
                                  && pin_stats.pinned_bytes == meta_desc->stored_bytes + data_desc->stored_bytes
                                  && pin_stats.verified_bytes == pin_stats.pinned_bytes
                                  && pin_stats.misses == 2 && pin_stats.hits == 1,
                              "idasset.stream.pin_data_stats",
                              "驻留 2 块（META+DATA），pinned_bytes/verified_bytes/misses/hits 一致");

                        std::vector<std::byte> read_full(payload.size());
                        auto full_read = stream.read_range(data_index, 0,
                            std::span<std::byte>(read_full.data(), read_full.size()));
                        Check(static_cast<bool>(full_read) && full_read.value() == payload.size()
                                  && bytes_equal(std::span<const std::byte>(read_full.data(), read_full.size()),
                                      payload_span),
                              "idasset.stream.read_range_full",
                              "read_range 读取整块复制到调用方缓冲并等于载荷");

                        std::byte sub[32] = {};
                        auto sub_read = stream.read_range(data_index, 7,
                            std::span<std::byte>(sub, sizeof(sub)));
                        Check(static_cast<bool>(sub_read) && sub_read.value() == sizeof(sub)
                                  && std::memcmp(sub, payload.data() + 7, sizeof(sub)) == 0,
                              "idasset.stream.read_range_subrange",
                              "read_range 子范围 [7,39) 字节等于载荷对应区间");

                        auto empty_read = stream.read_range(data_index, 0, std::span<std::byte>());
                        Check(static_cast<bool>(empty_read) && empty_read.value() == 0,
                              "idasset.stream.read_range_empty",
                              "空输出缓冲 read_range 成功返回 0");

                        std::byte one = {};
                        std::byte two[2] = {};
                        check_error_of(stream.read_range(data_index, payload.size(),
                                          std::span<std::byte>(&one, 1)),
                            AssetError::InvalidData, "idasset.stream.read_range_past_end",
                            "范围越过块尾 → InvalidData");
                        check_error_of(stream.read_range(data_index, payload.size() - 1,
                                          std::span<std::byte>(two, 2)),
                            AssetError::InvalidData, "idasset.stream.read_range_cross_end",
                            "范围部分越过块尾 → InvalidData");
                        check_error_of(stream.read_range(data_index, payload.size() + 1,
                                          std::span<std::byte>()),
                            AssetError::InvalidData, "idasset.stream.read_range_offset_past_end",
                            "偏移超过块解码长度 → InvalidData");
                        check_error_of(stream.read_range(stream.chunk_count(), 0,
                                          std::span<std::byte>(&one, 1)),
                            AssetError::InvalidData, "idasset.stream.read_range_bad_index",
                            "块序号越界 → InvalidData");

                        auto prefix_range = stream.pin_range(data_index, 0, 16);
                        Check(static_cast<bool>(prefix_range) && prefix_range.value().is_valid()
                                  && prefix_range.value().chunk_index() == data_index
                                  && prefix_range.value().offset() == 0 && prefix_range.value().size() == 16
                                  && bytes_equal(prefix_range.value().bytes(),
                                      std::span<const std::byte>(payload.data(), 16)),
                              "idasset.stream.pin_range_prefix",
                              "pin_range 取块内前缀 [0,16) 字节正确");
                        auto tail_zero = stream.pin_range(data_index, payload.size(), 0);
                        Check(static_cast<bool>(tail_zero) && tail_zero.value().offset() == payload.size()
                                  && tail_zero.value().size() == 0,
                              "idasset.stream.pin_range_zero_at_end",
                              "pin_range 允许零长度且起点等于块尾");
                        check_error_of(stream.pin_range(data_index, payload.size(), 1),
                            AssetError::InvalidData, "idasset.stream.pin_range_past_end",
                            "pin_range 范围越界 → InvalidData");
                        check_error_of(stream.pin_range(data_index, payload.size() + 1, 0),
                            AssetError::InvalidData, "idasset.stream.pin_range_offset_past_end",
                            "pin_range 起点超过块尾 → InvalidData");
                        check_error_of(stream.pin_range(data_index, static_cast<std::uint64_t>(-1), 0),
                            AssetError::InvalidData, "idasset.stream.pin_range_offset_overflow",
                            "pin_range 起点为极大值 → InvalidData");
                        check_error_of(stream.pin_chunk(stream.chunk_count()), AssetError::InvalidData,
                            "idasset.stream.pin_chunk_bad_index",
                            "pin_chunk 块序号越界 → InvalidData");
                        check_error_of(stream.pin_chunk(ID::Asset::make_ias_fourcc('X', 'X', 'X', 'X'), 0),
                            AssetError::InvalidData, "idasset.stream.pin_chunk_unknown_kind",
                            "pin_chunk 未知 (kind,ordinal) → InvalidData");
                    }
                }
            }
        }

        if (chunks_ok)
        {
            const std::size_t meta_bytes = static_cast<std::size_t>(meta_chunk.stored_bytes);
            const std::size_t desc_bytes = static_cast<std::size_t>(desc_chunk.stored_bytes);
            const std::size_t data_bytes = static_cast<std::size_t>(data_chunk.stored_bytes);

            // update：默认预算下全部驻留
            {
                auto fresh_open = AssetStreaming::open_file(good_path);
                Check(static_cast<bool>(fresh_open), "idasset.stream.update_open",
                      "update 取证前重新打开快照");
                if (fresh_open)
                {
                    AssetStreaming fresh = std::move(fresh_open).value();
                    auto updated = fresh.update();
                    Check(static_cast<bool>(updated) && updated.value().pinned_now == 3
                              && updated.value().skipped_for_budget == 0 && updated.value().is_fully_resident
                              && !updated.value().is_base_ready,
                          "idasset.stream.update_all",
                          "默认预算 update() 按 META→DESC→DATA 全部驻留：pinned_now=3、skipped=0、完整驻留");
                    Check(fresh.is_fully_resident() && !fresh.is_base_ready(),
                          "idasset.stream.update_state",
                          "update 只 pin 不改基础就绪标志（尚未 ensure_base）");
                    const StreamingStats update_stats = fresh.stats();
                    Check(update_stats.pinned_chunks == 3
                              && update_stats.pinned_bytes == meta_bytes + desc_bytes + data_bytes
                              && update_stats.misses == 3 && update_stats.hits == 0,
                          "idasset.stream.update_stats",
                          "update 后 3 块驻留且各读一次（misses=3、hits=0）");
                    auto base = fresh.ensure_base();
                    Check(static_cast<bool>(base) && fresh.is_base_ready() && fresh.stats().hits == 1,
                          "idasset.stream.update_then_base",
                          "完整驻留后 ensure_base 命中 META 并解析基础信息成功");
                    fresh.close();
                }
            }

            // 预算不足拒绝新块（已有租约占满预算）
            const bool low_budget_fixture = meta_bytes + desc_bytes < data_bytes;
            Check(low_budget_fixture, "idasset.stream.low_budget_precondition",
                  "前置：META+DESC 字节小于 DATA 块字节");
            if (low_budget_fixture)
            {
                StreamingOptions low_options{};
                low_options.budget_bytes = meta_bytes + desc_bytes;
                auto low_open = AssetStreaming::open_file(good_path, low_options);
                Check(static_cast<bool>(low_open), "idasset.stream.low_budget_open",
                      "以 META+DESC 字节预算打开快照成功");
                if (low_open)
                {
                    AssetStreaming low = std::move(low_open).value();
                    auto base = low.ensure_base();
                    Check(static_cast<bool>(base), "idasset.stream.low_budget_base",
                          "META 在预算内：ensure_base 成功");
                    auto desc_pin = low.pin_chunk(desc_index);
                    Check(static_cast<bool>(desc_pin), "idasset.stream.low_budget_desc",
                          "DESC 在预算内：pin 成功占满预算");
                    if (desc_pin)
                    {
                        AssetChunkLease desc_lease = std::move(desc_pin).value();
                        const StreamingStats full_stats = low.stats();
                        Check(full_stats.pinned_chunks == 2 && full_stats.pinned_bytes == low_options.budget_bytes,
                              "idasset.stream.low_budget_full",
                              "META+DESC 驻留字节恰等于预算");
                        check_error_of(low.pin_chunk(data_index), AssetError::OutOfBudget,
                            "idasset.stream.budget_rejects_new_chunk",
                            "预算不足以驻留 DATA 且无可回收租约块 → OutOfBudget");
                        const StreamingStats after_reject = low.stats();
                        Check(after_reject.verify_failures == 0 && after_reject.pinned_chunks == 2
                                  && after_reject.pinned_bytes == low_options.budget_bytes,
                              "idasset.stream.budget_reject_no_state_change",
                              "预算拒绝不改驻留状态、不计 CRC 失败");
                        Check(bytes_equal(desc_lease.bytes(),
                                  file_span.subspan(static_cast<std::size_t>(desc_chunk.offset),
                                      desc_bytes)),
                              "idasset.stream.budget_reject_lease_readable",
                              "预算拒绝后已有 DESC 租约字节仍可读且等于文件区间");
                        auto low_update = low.update();
                        Check(static_cast<bool>(low_update) && low_update.value().pinned_now == 0
                                  && low_update.value().skipped_for_budget == 1
                                  && low_update.value().is_base_ready
                                  && !low_update.value().is_fully_resident,
                              "idasset.stream.update_skips_for_budget",
                              "预算不足时 update 不计失败：DATA 计入 skipped_for_budget=1");
                        desc_lease.reset();
                    }
                    low.close();
                }
            }

            // 预算回收（trim）时未租约块被回收，既有 ChunkLease 仍可读
            {
                const std::size_t evict_budget = meta_bytes + desc_bytes + data_bytes - 1;
                StreamingOptions evict_options{};
                evict_options.budget_bytes = evict_budget;
                auto evict_open = AssetStreaming::open_file(good_path, evict_options);
                Check(static_cast<bool>(evict_open), "idasset.stream.evict_open",
                      "以总块字节减 1 为预算打开快照成功");
                if (evict_open)
                {
                    AssetStreaming evict = std::move(evict_open).value();
                    auto data_pin = evict.pin_chunk(data_index);
                    Check(static_cast<bool>(data_pin), "idasset.stream.evict_pin_data",
                          "先 pin DATA 并保留租约");
                    if (data_pin)
                    {
                        AssetChunkLease protected_lease = std::move(data_pin).value();
                        Check(bytes_equal(protected_lease.bytes(), payload_span),
                              "idasset.stream.evict_data_bytes_initial",
                              "保护租约初始字节等于载荷");
                        {
                            auto meta_pin = evict.pin_chunk(meta_index);
                            Check(static_cast<bool>(meta_pin), "idasset.stream.evict_pin_meta",
                                  "再 pin META（临时租约随即释放）");
                            if (meta_pin)
                            {
                                meta_pin.value().reset();
                            }
                        }
                        {
                            auto desc_pin = evict.pin_chunk(desc_index);
                            Check(static_cast<bool>(desc_pin), "idasset.stream.evict_pin_desc",
                                  "pin DESC 触发按预算回收无租约的 META");
                            if (desc_pin)
                            {
                                desc_pin.value().reset();
                            }
                        }
                        const StreamingStats evict_stats = evict.stats();
                        Check(evict_stats.evictions >= 1 && evict_stats.pinned_chunks == 2
                                  && evict_stats.pinned_bytes <= evict_budget
                                  && evict_stats.verify_failures == 0,
                              "idasset.stream.evict_stats",
                              "回收至少 1 块、驻留 2 块且不超过预算");
                        Check(protected_lease.is_valid() && protected_lease.bytes().size() == payload.size()
                                  && bytes_equal(protected_lease.bytes(), payload_span),
                              "idasset.stream.lease_readable_after_budget_trim",
                              "预算回收（trim）其他块后活动 ChunkLease 字节仍有效且内容不变");
                        {
                            auto meta_again = evict.pin_chunk(meta_index);
                            Check(static_cast<bool>(meta_again), "idasset.stream.evict_pin_meta_again",
                                  "再次 pin META 触发回收无租约的 DESC");
                            if (meta_again)
                            {
                                meta_again.value().reset();
                            }
                        }
                        Check(evict.stats().evictions >= 2 && protected_lease.is_valid()
                                  && bytes_equal(protected_lease.bytes(), payload_span),
                              "idasset.stream.lease_readable_after_multiple_trim",
                              "多次回收后活动 ChunkLease 仍可读且不被强删");
                        protected_lease.reset();
                    }
                    evict.close();
                }
            }

            // 关闭快照不使已有租约失效
            {
                auto close_open = AssetStreaming::open_file(good_path);
                if (close_open)
                {
                    AssetStreaming closing = std::move(close_open).value();
                    auto base = closing.ensure_base();
                    Check(static_cast<bool>(base), "idasset.stream.close_lease_base",
                          "关闭快照前 ensure_base 成功");
                    auto data_pin = closing.pin_chunk(data_index);
                    Check(static_cast<bool>(data_pin), "idasset.stream.close_lease_pin",
                          "关闭快照前 pin DATA 取得租约");
                    if (data_pin)
                    {
                        AssetChunkLease keep = std::move(data_pin).value();
                        closing.close();
                        Check(!closing.is_open() && closing.chunk_count() == 0 && closing.chunks().empty()
                                  && closing.container_bytes() == 0,
                              "idasset.stream.closed_snapshot_state",
                              "close() 后快照关闭、块数与块表清空");
                        Check(keep.is_valid() && keep.size() == payload.size()
                                  && bytes_equal(keep.bytes(), payload_span),
                              "idasset.stream.lease_readable_after_snapshot_close",
                              "关闭快照后 ChunkLease 仍持有快照引用且字节可读");
                        keep.reset();
                        check_error_of(closing.ensure_base(), AssetError::InvalidData,
                            "idasset.stream.closed_ensure_base", "已关闭快照 ensure_base → InvalidData");
                        check_error_of(closing.pin_chunk(data_index), AssetError::InvalidData,
                            "idasset.stream.closed_pin", "已关闭快照 pin_chunk → InvalidData");
                        check_error_of(closing.update(), AssetError::InvalidData,
                            "idasset.stream.closed_update", "已关闭快照 update → InvalidData");
                        closing.close();
                    }
                    else
                    {
                        closing.close();
                    }
                }
                else
                {
                    Check(false, "idasset.stream.close_lease_open", "关闭租约取证前重新打开快照失败");
                }
            }

            // 损坏块校验：DATA 字节损坏、META 字节损坏
            {
                std::string corrupt_data = file_bytes;
                const std::size_t data_offset = static_cast<std::size_t>(data_chunk.offset);
                const std::size_t data_middle = data_offset + data_bytes / 2;
                corrupt_data[data_middle] = static_cast<char>(
                    static_cast<unsigned char>(corrupt_data[data_middle]) ^ 0xFFu);
                const bool corrupt_data_written = write_binary_file(corrupt_data_path, corrupt_data.data(),
                    corrupt_data.size());
                Check(corrupt_data_written, "idasset.stream.corrupt_data_fixture",
                      "前置：写出 DATA 块中段字节损坏的容器副本");
                auto corrupt_open = AssetStreaming::open_file(corrupt_data_path);
                Check(static_cast<bool>(corrupt_open), "idasset.stream.corrupt_data_open",
                      "打开只校验头与块表，不读块体：损坏 DATA 字节仍可打开");
                if (corrupt_open)
                {
                    AssetStreaming corrupt = std::move(corrupt_open).value();
                    auto base = corrupt.ensure_base();
                    Check(static_cast<bool>(base), "idasset.stream.corrupt_data_base",
                          "损坏 DATA 不影响 META 校验：ensure_base 成功");
                    check_error_of(corrupt.pin_chunk(data_index), AssetError::InvalidData,
                        "idasset.stream.corrupt_data_crc_failure",
                        "pin 损坏 DATA 块时 CRC-32 不符 → InvalidData");
                    const StreamingStats corrupt_stats = corrupt.stats();
                    Check(corrupt_stats.verify_failures == 1 && corrupt_stats.pinned_chunks == 1
                              && corrupt_stats.pinned_bytes == meta_bytes,
                          "idasset.stream.corrupt_data_stats",
                          "CRC 失败计入 verify_failures=1，损坏块不进入缓存（仅 META 驻留）");
                    std::byte out[8] = {};
                    check_error_of(corrupt.read_range(data_index, 0, std::span<std::byte>(out, sizeof(out))),
                        AssetError::InvalidData, "idasset.stream.corrupt_data_read_range",
                        "read_range 读损坏 DATA 块同样 CRC 失败 → InvalidData");
                    corrupt.close();
                }

                std::string corrupt_meta = file_bytes;
                const std::size_t meta_offset = static_cast<std::size_t>(meta_chunk.offset);
                corrupt_meta[meta_offset] = static_cast<char>(
                    static_cast<unsigned char>(corrupt_meta[meta_offset]) ^ 0xFFu);
                const bool corrupt_meta_written = write_binary_file(corrupt_meta_path, corrupt_meta.data(),
                    corrupt_meta.size());
                Check(corrupt_meta_written, "idasset.stream.corrupt_meta_fixture",
                      "前置：写出 META 块字节损坏的容器副本");
                auto corrupt_meta_open = AssetStreaming::open_file(corrupt_meta_path);
                Check(static_cast<bool>(corrupt_meta_open), "idasset.stream.corrupt_meta_open",
                      "损坏 META 字节的容器仍可打开（只看块表）");
                if (corrupt_meta_open)
                {
                    AssetStreaming corrupt = std::move(corrupt_meta_open).value();
                    check_error_of(corrupt.ensure_base(), AssetError::InvalidData,
                        "idasset.stream.corrupt_meta_crc_failure",
                        "ensure_base pin META 时 CRC 不符 → InvalidData");
                    Check(!corrupt.is_base_ready() && corrupt.stats().verify_failures == 1
                              && corrupt.stats().pinned_chunks == 0,
                          "idasset.stream.corrupt_meta_state",
                          "基础未就绪、verify_failures=1、损坏 META 不驻留");
                    check_error_of(corrupt.base_info(), AssetError::NotReady,
                        "idasset.stream.corrupt_meta_base_info_not_ready",
                        "损坏 META 校验失败后 base_info → NotReady");
                    corrupt.close();
                }

                std::string bad_magic = file_bytes;
                bad_magic[0] = static_cast<char>(
                    static_cast<unsigned char>(bad_magic[0]) ^ 0xFFu);
                const bool bad_magic_written = write_binary_file(bad_magic_path, bad_magic.data(),
                    bad_magic.size());
                Check(bad_magic_written, "idasset.stream.bad_magic_fixture",
                      "前置：写出魔数损坏的容器副本");
                check_error_of(AssetStreaming::open_file(bad_magic_path), AssetError::InvalidData,
                    "idasset.stream.bad_magic_open", "魔数不符 → InvalidData");
                const bool short_written = write_binary_file(short_path, file_bytes.data(), 32);
                Check(short_written, "idasset.stream.short_fixture",
                      "前置：写出不足 64 字节头的截断文件");
                check_error_of(AssetStreaming::open_file(short_path), AssetError::InvalidData,
                    "idasset.stream.short_open", "容器短于头长度 → InvalidData");
            }
        }

        // 打开选项与路径反例
        {
            StreamingOptions over_budget{};
            over_budget.budget_bytes = ID::Asset::kStreamingMaxBudgetBytes + 1;
            check_error_of(AssetStreaming::open_file(good_path, over_budget), AssetError::InvalidData,
                "idasset.stream.options_budget_overflow", "预算超过上限 → InvalidData");
            StreamingOptions over_container{};
            over_container.max_container_bytes = ID::Asset::kStreamingMaxContainerBytes + 1;
            check_error_of(AssetStreaming::open_file(good_path, over_container), AssetError::InvalidData,
                "idasset.stream.options_container_overflow", "容器长度上限超过上限 → InvalidData");
            StreamingOptions over_chunk{};
            over_chunk.max_chunk_bytes = ID::Asset::kStreamingMaxChunkBytes + 1;
            check_error_of(AssetStreaming::open_file(good_path, over_chunk), AssetError::InvalidData,
                "idasset.stream.options_chunk_overflow", "单块上限超过上限 → InvalidData");
            StreamingOptions small_container{};
            small_container.max_container_bytes = 32;
            check_error_of(AssetStreaming::open_file(good_path, small_container), AssetError::OutOfBudget,
                "idasset.stream.options_small_container", "容器长度上限 32 小于文件 → OutOfBudget");
            StreamingOptions tiny_chunk{};
            tiny_chunk.max_chunk_bytes = 8;
            check_error_of(AssetStreaming::open_file(good_path, tiny_chunk), AssetError::OutOfBudget,
                "idasset.stream.options_tiny_chunk", "单块上限 8 小于块字节 → OutOfBudget");
            check_error_of(AssetStreaming::open_file("relative/good.idasset"), AssetError::InvalidData,
                "idasset.stream.open_relative_path", "相对路径 → InvalidData");
            check_error_of(AssetStreaming::open_file(stream_dir + "/missing.idasset"), AssetError::IoError,
                "idasset.stream.open_missing_file", "文件不存在 → IoError");
            check_error_of(AssetStreaming::open_source(AssetSource{}), AssetError::InvalidData,
                "idasset.stream.open_empty_source", "未打开的默认源 → InvalidData");
        }

        // 包内条目与调用方移交源
        if (chunks_ok)
        {
            AssetPackageWriteEntry package_entry{};
            copy_text(package_entry.path, sizeof(package_entry.path), "payload.idasset");
            package_entry.asset_id = kStreamAssetId;
            package_entry.bytes = reinterpret_cast<const std::byte*>(file_bytes.data());
            package_entry.size = file_bytes.size();
            package_entry.alignment = static_cast<std::uint16_t>(ID::Asset::kIdpakDataStartAlignment);
            package_entry.is_required = true;
            const bool packaged = static_cast<bool>(ID::Asset::write_package_file(pkg_path,
                std::span<const AssetPackageWriteEntry>(&package_entry, 1)));
            Check(packaged, "idasset.stream.pkg_fixture", "前置：写出含 IDAS 条目 payload.idasset 的 .idpak");

            if (packaged)
            {
                auto package_result = AssetPackage::open_file(pkg_path, 2u * 1024u * 1024u);
                Check(static_cast<bool>(package_result), "idasset.stream.pkg_open",
                      "AssetPackage 打开 .idpak 成功");
                if (package_result)
                {
                    AssetPackage package = std::move(package_result).value();
                    const AssetPackageEntry* const entry = package.find("payload.idasset");
                    Check(entry != nullptr && entry->asset_id == kStreamAssetId
                              && entry->stored_bytes == file_bytes.size(),
                          "idasset.stream.pkg_entry", "包条目路径/资产 ID/字节数与源容器一致");
                    auto pkg_stream_result = AssetStreaming::open_package_entry(package, "payload.idasset");
                    Check(static_cast<bool>(pkg_stream_result), "idasset.stream.pkg_stream_open",
                          "open_package_entry 按包内条目打开流送快照成功");
                    if (pkg_stream_result)
                    {
                        AssetStreaming pkg_stream = std::move(pkg_stream_result).value();
                        package.close();
                        Check(!package.is_open(), "idasset.stream.pkg_closed_after_open",
                              "先关闭包快照：范围源持有快照引用，流送仍应可读");
                        auto base = pkg_stream.ensure_base();
                        auto info = pkg_stream.base_info();
                        Check(static_cast<bool>(base) && static_cast<bool>(info)
                                  && info.value().asset_id == kStreamAssetId
                                  && pkg_stream.chunk_count() == 3,
                              "idasset.stream.pkg_stream_base",
                              "包关闭后 ensure_base 与 base_info 仍成功（卡片资产 ID 一致）");
                        auto data_pin = pkg_stream.pin_chunk(ID::Asset::kChunkKindData, 0);
                        Check(static_cast<bool>(data_pin)
                                  && bytes_equal(data_pin.value().bytes(), payload_span),
                              "idasset.stream.pkg_stream_data",
                              "包内条目 DATA 块字节等于原 Blob 载荷");
                        if (data_pin)
                        {
                            data_pin.value().reset();
                        }
                        pkg_stream.close();
                    }
                }
                auto package_again = AssetPackage::open_file(pkg_path, 2u * 1024u * 1024u);
                if (package_again)
                {
                    check_error_of(AssetStreaming::open_package_entry(package_again.value(), "missing.idasset"),
                        AssetError::IoError, "idasset.stream.pkg_entry_missing",
                        "包内条目路径缺失 → IoError");
                    package_again.value().close();
                }
                else
                {
                    Check(false, "idasset.stream.pkg_reopen", "包夹具应可再次打开");
                }
            }
            {
                AssetPackage unopened_package;
                check_error_of(AssetStreaming::open_package_entry(unopened_package, "payload.idasset"),
                    AssetError::InvalidData, "idasset.stream.pkg_unopened",
                    "未打开的包 → InvalidData");
            }
            {
                auto source_result = AssetSource::open_file(good_path, ID::Asset::kStreamingMaxContainerBytes);
                Check(static_cast<bool>(source_result), "idasset.stream.source_open_file",
                      "AssetSource::open_file 打开散文件成功");
                if (source_result)
                {
                    AssetSource source = std::move(source_result).value();
                    Check(source.is_open() && source.size() == file_bytes.size(),
                          "idasset.stream.source_size", "源长度等于容器文件长度");
                    auto stream_result = AssetStreaming::open_source(std::move(source));
                    Check(static_cast<bool>(stream_result), "idasset.stream.source_open_stream",
                          "open_source 接管调用方移交的只读源成功");
                    if (stream_result)
                    {
                        AssetStreaming stream = std::move(stream_result).value();
                        auto base = stream.ensure_base();
                        auto data_pin = stream.pin_chunk(ID::Asset::kChunkKindData, 0);
                        Check(static_cast<bool>(base) && static_cast<bool>(data_pin)
                                  && bytes_equal(data_pin.value().bytes(), payload_span),
                              "idasset.stream.source_stream_data",
                              "移交源的流送快照 base 与 DATA 块字节正确");
                        if (data_pin)
                        {
                            data_pin.value().reset();
                        }
                        stream.close();
                    }
                }
            }
        }
    }

    // ---- 用例 4：PackedMesh 自定义布局（静态策略、.pmesh 往返、交叉 acquire） ----

    void CasePackedMeshCustomLayout() noexcept
    {
        const std::string root_dir = TempPath("idasset/collection/packed/mount");
        const std::string out_dir = TempPath("idasset/collection/packed/out");
        const bool fixtures_ready = reset_directory(root_dir) && reset_directory(out_dir);
        Check(fixtures_ready, "idasset.collection.packed.fixtures_ready",
              "前置：准备 PackedMesh 挂载根与写出目录");
        if (!fixtures_ready)
        {
            return;
        }

        const char* const obj_content = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
        std::array<PackedVertex, 3> expected{};
        expected[0].position[0] = 0.5f;
        expected[0].position[1] = -1.0f;
        expected[0].position[2] = 2.0f;
        expected[0].texcoord[0] = 0.25f;
        expected[0].texcoord[1] = 0.75f;
        expected[1].position[0] = 1.5f;
        expected[1].position[1] = 0.25f;
        expected[1].position[2] = -0.5f;
        expected[1].texcoord[0] = 1.0f;
        expected[1].texcoord[1] = 0.0f;
        expected[2].position[0] = -2.0f;
        expected[2].position[1] = 3.0f;
        expected[2].position[2] = 0.0f;
        expected[2].texcoord[0] = 0.5f;
        expected[2].texcoord[1] = 0.5f;

        const std::vector<std::byte> source_bytes = make_packed_source_bytes(expected.data(), expected.size());
        const bool fixture_files = write_text_file(root_dir + "/tri.obj", obj_content)
            && write_binary_file(root_dir + "/source.pmeshsrc", source_bytes.data(), source_bytes.size());
        Check(fixture_files, "idasset.collection.packed.fixture_files",
              "前置：写出 tri.obj（默认 Mesh）与 source.pmeshsrc（PackedMesh 源格式）");
        if (!fixture_files)
        {
            return;
        }
        if (!begin_or_skip("idasset.collection.packed.session"))
        {
            return;
        }

        AssetManager& assets = AssetManager::instance();
        const auto layout_registered = assets.register_layout(ID::Asset::LayoutDesc{
            .type_key = "id.mesh",
            .layout_key = "packed.vertex.v1",
            .view_version = 1,
            .alignment = 16,
        });
        Check(static_cast<bool>(layout_registered), "idasset.collection.packed.layout_register_ok",
              "在内置 id.mesh 上注册自定义布局 packed.vertex.v1（布局索引 1）成功");
        check_error_of(assets.register_layout(ID::Asset::LayoutDesc{
                           .type_key = "id.mesh",
                           .layout_key = "packed.vertex.v1",
                           .view_version = 1,
                           .alignment = 16,
                       }),
            AssetError::InvalidData, "idasset.collection.packed.layout_duplicate_rejected",
            "重复注册同一布局键 → InvalidData");
        check_error_of(assets.register_layout(ID::Asset::LayoutDesc{
                           .type_key = "unknown.type",
                           .layout_key = "packed.vertex.v1",
                           .view_version = 1,
                           .alignment = 16,
                       }),
            AssetError::InvalidData, "idasset.collection.packed.layout_unknown_type",
            "未注册类型上注册布局 → InvalidData");
        const auto mounted = assets.mount(root_dir);
        Check(static_cast<bool>(mounted), "idasset.collection.packed.mount_ok",
              "start 前挂载测试根目录成功");

        AssetHandle mesh_handle{};
        {
            auto loaded_mesh = assets.load<Mesh>("tri.obj");
            Check(static_cast<bool>(loaded_mesh), "idasset.collection.packed.mesh_load_ok",
                  "内置 Mesh 默认布局加载 tri.obj 成功");
            if (loaded_mesh)
            {
                AssetLease<Mesh> lease = std::move(loaded_mesh).value();
                mesh_handle = lease.handle();
                const MeshView view = lease.view();
                Check(ID::Asset::mesh_vertex_count(view) == 3 && ID::Asset::mesh_index_count(view) == 3
                          && view.positions.size() == 9 && view.indices16.size() == 3 && view.indices32.empty(),
                      "idasset.collection.packed.mesh_view",
                      "默认 Mesh 视图：3 顶点、9 个位置分量、u16 索引 3 个");
                Check(ID::Asset::type_of(mesh_handle)
                          == ID::Asset::to_asset_type_uint(AssetType::Mesh),
                      "idasset.collection.packed.mesh_type", "默认 Mesh 句柄类型编号为内置 6");
                lease.reset();
            }
        }

        AssetHandle packed_handle{};
        {
            auto loaded_packed = assets.load<ID::Bench::PackedMeshTag, PackedMeshSourcePolicy>(
                "source.pmeshsrc");
            Check(static_cast<bool>(loaded_packed), "idasset.collection.packed.source_load_ok",
                  "静态策略自定义布局从 source.pmeshsrc 源文件加载 PackedMesh 成功");
            if (loaded_packed)
            {
                AssetLease<ID::Bench::PackedMeshTag> lease = std::move(loaded_packed).value();
                packed_handle = lease.handle();
                const ID::Bench::PackedMeshView view = lease.view();
                Check(view.vertices.size() == 3 && packed_vertices_equal(view.vertices, expected),
                      "idasset.collection.packed.source_view",
                      "交错 PackedVertex[] 视图 3 项逐字节等于期望");
                Check(ID::Asset::type_of(packed_handle)
                          == ID::Asset::to_asset_type_uint(AssetType::Mesh),
                      "idasset.collection.packed.source_type",
                      "PackedMesh 句柄类型编号同为 6（id.mesh、独立 LayoutKey）");
                Check(g_packed_state.source_parse_ok && g_packed_state.saw_source_context,
                      "idasset.collection.packed.source_context",
                      "parse 回调收到 id.mesh/packed.vertex.v1/pmesh.text.v1 与 source.pmeshsrc 文件上下文");
                lease.reset();
            }
        }

        // 静态策略显式 opt-in 正反例：只有调用点显式传 Policy 才使用静态策略；不传 Policy 的运行时路径
        // 不得静默回退到静态策略，也不得把策略 codec 登记进运行期注册表
        {
            check_error_of(assets.load<ID::Bench::PackedMeshTag>("source.pmeshsrc"),
                AssetError::UnknownFormat, "idasset.collection.packed.runtime_load_without_policy_rejected",
                "未显式传 Policy 的 load<PackedMeshTag> 不命中静态策略 → UnknownFormat");
            check_error_of(assets.load_memory<ID::Bench::PackedMeshTag>(
                               std::span<const std::byte>(source_bytes.data(), source_bytes.size())),
                AssetError::UnknownFormat, "idasset.collection.packed.runtime_memory_without_policy_rejected",
                "未显式传 Policy 的 load_memory<PackedMeshTag> 不命中静态策略 → UnknownFormat");
            check_error_of(assets.load_as("source.pmeshsrc", "id.mesh", "packed.vertex.v1",
                               SelectOptions{ .format_key = "pmesh.text.v1" }, ID::Asset::LoadOptions{}),
                AssetError::UnknownFormat, "idasset.collection.packed.runtime_load_as_without_policy_rejected",
                "运行时注册表路径按未注册的静态策略格式键加载 → UnknownFormat");
            auto policy_still_works = assets.load<ID::Bench::PackedMeshTag, PackedMeshSourcePolicy>(
                "source.pmeshsrc");
            Check(static_cast<bool>(policy_still_works)
                      && policy_still_works.value().handle() == packed_handle,
                  "idasset.collection.packed.explicit_policy_cache_still_works",
                  "显式传 Policy 仍命中同一修订（显式 opt-in，与运行时路径隔离）");
            if (policy_still_works)
            {
                policy_still_works.value().reset();
            }
        }

        check_error_of(assets.acquire<Mesh>(packed_handle), AssetError::LayoutMismatch,
            "idasset.collection.packed.acquire_mesh_on_packed_layout_mismatch",
            "把 PackedMesh 句柄按默认 Mesh 布局 acquire → LayoutMismatch");
        check_error_of(assets.acquire<ID::Bench::PackedMeshTag>(mesh_handle), AssetError::LayoutMismatch,
            "idasset.collection.packed.acquire_packed_on_mesh_layout_mismatch",
            "把默认 Mesh 句柄按 PackedMesh 布局 acquire → LayoutMismatch");
        {
            auto packed_again = assets.acquire<ID::Bench::PackedMeshTag>(packed_handle);
            Check(static_cast<bool>(packed_again) && packed_again.value().view().vertices.size() == 3
                      && packed_vertices_equal(packed_again.value().view().vertices, expected),
                  "idasset.collection.packed.acquire_packed_ok",
                  "按 PackedMesh 布局 acquire 成功且交错顶点视图正确");
        }
        {
            auto mesh_again = assets.acquire<Mesh>(mesh_handle);
            Check(static_cast<bool>(mesh_again)
                      && ID::Asset::mesh_vertex_count(mesh_again.value().view()) == 3,
                  "idasset.collection.packed.acquire_mesh_ok",
                  "按默认 Mesh 布局 acquire 成功");
        }

        const std::string pmesh_out_path = out_dir + "/packed.pmesh";
        {
            auto load_for_save = assets.load<ID::Bench::PackedMeshTag, PackedMeshSourcePolicy>(
                "source.pmeshsrc");
            Check(static_cast<bool>(load_for_save), "idasset.collection.packed.save_precondition",
                  "前置：为写出 .pmesh 重新加载 PackedMesh 修订");
            if (load_for_save)
            {
                AssetLease<ID::Bench::PackedMeshTag> lease = std::move(load_for_save).value();
                SaveOptions save_options{};
                save_options.format_key = "pmesh.v1";
                save_options.revision = 7;
                const auto saved = assets.save_to_file<ID::Bench::PackedMeshTag, PackedMeshFilePolicy>(
                    lease, pmesh_out_path, save_options);
                Check(static_cast<bool>(saved) && g_packed_state.serialize_saw_revision,
                      "idasset.collection.packed.pmesh_save_ok",
                      "静态策略 serialize 写出 .pmesh 成功，SerializeContext.revision=7");
                const std::string saved_bytes = read_binary_file(pmesh_out_path);
                Check(saved_bytes.size() == 16u + expected.size() * sizeof(PackedVertex)
                          && saved_bytes.compare(0, 6, "PMESH1") == 0,
                      "idasset.collection.packed.pmesh_bytes",
                      "写出 .pmesh 以 PMESH1 开头且长度为 16 + 3×20 字节");
                SaveOptions wrong_options{};
                wrong_options.format_key = "other.v1";
                check_error_of(assets.save_to_file<ID::Bench::PackedMeshTag, PackedMeshFilePolicy>(
                                   lease, out_dir + "/wrong.pmesh", wrong_options),
                    AssetError::UnknownFormat, "idasset.collection.packed.save_unknown_format",
                    "静态策略写出显式格式键与策略不一致 → UnknownFormat");
                Check(!file_exists(out_dir + "/wrong.pmesh"),
                      "idasset.collection.packed.save_unknown_format_no_file",
                      "格式键不符不产生目标文件");
                lease.reset();
            }
        }

        {
            std::error_code remove_error;
            std::filesystem::remove(root_dir + "/source.pmeshsrc", remove_error);
            Check(!remove_error && !file_exists(root_dir + "/source.pmeshsrc"),
                  "idasset.collection.packed.source_removed",
                  "移走源格式文件（.pmeshsrc）");
            const std::string saved_bytes = read_binary_file(pmesh_out_path);
            const bool copied = !saved_bytes.empty()
                && write_binary_file(root_dir + "/packed.pmesh", saved_bytes.data(), saved_bytes.size());
            Check(copied, "idasset.collection.packed.pmesh_copied_to_mount",
                  "前置：把 .pmesh 放入挂载根供 load 读取");
            if (copied)
            {
                auto reloaded = assets.load<ID::Bench::PackedMeshTag, PackedMeshFilePolicy>("packed.pmesh");
                Check(static_cast<bool>(reloaded) && g_packed_state.deserialize_ok
                          && g_packed_state.saw_file_context,
                      "idasset.collection.packed.pmesh_load_ok",
                      "移走源文件后以静态策略 deserialize 恢复 .pmesh 成功并见到 packed.pmesh 文件上下文");
                if (reloaded)
                {
                    AssetLease<ID::Bench::PackedMeshTag> lease = std::move(reloaded).value();
                    const ID::Bench::PackedMeshView view = lease.view();
                    Check(view.vertices.size() == 3 && packed_vertices_equal(view.vertices, expected),
                          "idasset.collection.packed.pmesh_roundtrip_view",
                          ".pmesh 读回交错顶点数据与期望逐字节一致");
                    check_error_of(assets.acquire<Mesh>(lease.handle()), AssetError::LayoutMismatch,
                        "idasset.collection.packed.pmesh_cross_layout_mismatch",
                        "读回的 PackedMesh 句柄按默认 Mesh 布局 acquire 仍 LayoutMismatch");
                    lease.reset();
                }
            }
            auto mesh_after = assets.load<Mesh>("tri.obj");
            Check(static_cast<bool>(mesh_after)
                      && ID::Asset::mesh_vertex_count(mesh_after.value().view()) == 3,
                  "idasset.collection.packed.mesh_coexists",
                  "PackedMesh 布局存在时默认 Mesh 仍可按默认格式加载（并存）");
            check_error_of(assets.load_as("packed.pmesh", "id.mesh", "packed.vertex.v1",
                               SelectOptions{ .format_key = "pmesh.v1" }, ID::Asset::LoadOptions{}),
                AssetError::UnknownFormat, "idasset.collection.packed.runtime_pmesh_without_policy_rejected",
                "未显式传 Policy 时运行时注册表路径加载 .pmesh（静态策略格式键未注册）→ UnknownFormat");
            check_error_of(assets.load<ID::Bench::PackedMeshTag>("packed.pmesh"),
                AssetError::UnknownFormat, "idasset.collection.packed.runtime_pmesh_extension_without_policy_rejected",
                "未显式传 Policy 的 load<PackedMeshTag> 按扩展名不命中静态策略 → UnknownFormat");
        }

        {
            std::vector<std::byte> bad_source = source_bytes;
            bad_source[0] = static_cast<std::byte>('X');
            check_error_of(assets.load_memory<ID::Bench::PackedMeshTag, PackedMeshSourcePolicy>(
                               std::span<const std::byte>(bad_source.data(), bad_source.size())),
                AssetError::InvalidData, "idasset.collection.packed.source_bad_magic",
                "源魔数不符 → InvalidData");
            std::vector<std::byte> short_source = source_bytes;
            short_source.pop_back();
            check_error_of(assets.load_memory<ID::Bench::PackedMeshTag, PackedMeshSourcePolicy>(
                               std::span<const std::byte>(short_source.data(), short_source.size())),
                AssetError::InvalidData, "idasset.collection.packed.source_truncated",
                "源长度与帧头声明不符 → InvalidData");
            SelectOptions select{};
            select.format_key = "wrong.v1";
            check_error_of(assets.load_memory<ID::Bench::PackedMeshTag, PackedMeshSourcePolicy>(
                               std::span<const std::byte>(source_bytes.data(), source_bytes.size()), select),
                AssetError::UnknownFormat, "idasset.collection.packed.select_format_mismatch",
                "显式格式键与静态策略不一致 → UnknownFormat");
            std::string truncated_pmesh(8, '\0');
            truncated_pmesh[0] = 'P';
            const bool truncated_written = write_binary_file(root_dir + "/bad.pmesh",
                truncated_pmesh.data(), truncated_pmesh.size());
            Check(truncated_written, "idasset.collection.packed.bad_pmesh_fixture",
                  "前置：写出截断 .pmesh 文件");
            if (truncated_written)
            {
                check_error_of(assets.load<ID::Bench::PackedMeshTag, PackedMeshFilePolicy>("bad.pmesh"),
                    AssetError::InvalidData, "idasset.collection.packed.bad_pmesh_rejected",
                    "截断 .pmesh 文件 deserialize 拒绝 → InvalidData");
            }
            std::string odd_pmesh(16u + 5u, '\0');
            for (std::size_t index = 0; index < 6; ++index)
            {
                odd_pmesh[index] = "PMESH1"[index];
            }
            odd_pmesh[12] = static_cast<char>(5);
            const bool odd_written = write_binary_file(root_dir + "/odd.pmesh", odd_pmesh.data(),
                odd_pmesh.size());
            Check(odd_written, "idasset.collection.packed.odd_pmesh_fixture",
                  "前置：写出载荷长度非顶点整数倍的 .pmesh 文件");
            if (odd_written)
            {
                check_error_of(assets.load<ID::Bench::PackedMeshTag, PackedMeshFilePolicy>("odd.pmesh"),
                    AssetError::InvalidData, "idasset.collection.packed.odd_pmesh_rejected",
                    "载荷长度非 PackedVertex 整数倍 → InvalidData");
            }
        }

        // build 接缝：复用内置 OBJ 解析（AssetMeshBuild.hpp 的 build_mesh_layout_from_source）派生交错视图
        {
            const std::string seam_source = root_dir + "/seam.obj";
            const char* const seam_obj_content = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
            const bool seam_fixture = write_text_file(seam_source, seam_obj_content);
            Check(seam_fixture, "idasset.collection.packed.build_seam_fixture",
                  "前置：写出独立源文件 seam.obj（唯一对象三顶点单三角）");
            std::array<PackedVertex, 3> seam_expected{};
            seam_expected[0].position[0] = 0.0f;
            seam_expected[0].position[1] = 0.0f;
            seam_expected[0].position[2] = 0.0f;
            seam_expected[1].position[0] = 1.0f;
            seam_expected[1].position[1] = 0.0f;
            seam_expected[1].position[2] = 0.0f;
            seam_expected[2].position[0] = 0.0f;
            seam_expected[2].position[1] = 1.0f;
            seam_expected[2].position[2] = 0.0f;
            g_packed_build_state = PackedBuildState{};
            if (seam_fixture)
            {
                auto loaded_seam = assets.load<ID::Bench::PackedMeshTag, PackedMeshBuildPolicy>("seam.obj");
                const bool build_loaded = static_cast<bool>(loaded_seam);
                ID::Asset::AssetHandle build_handle{};
                if (loaded_seam)
                {
                    AssetLease<ID::Bench::PackedMeshTag> lease = std::move(loaded_seam).value();
                    build_handle = lease.handle();
                    const ID::Bench::PackedMeshView view = lease.view();
                    Check(view.vertices.size() == 3 && packed_vertices_equal(view.vertices, seam_expected)
                              && g_packed_build_state.build_called && g_packed_build_state.saw_source_file,
                          "idasset.collection.packed.build_seam_layout_ok",
                          "公开 build_mesh_layout_from_source 复用内置 OBJ 解析并派生交错 PackedVertex[] 视图（3 项实值）");
                    auto packed_acquire = assets.acquire<ID::Bench::PackedMeshTag>(build_handle);
                    Check(static_cast<bool>(packed_acquire)
                              && packed_acquire.value().view().vertices.size() == 3
                              && packed_vertices_equal(packed_acquire.value().view().vertices, seam_expected),
                          "idasset.collection.packed.build_seam_acquire_ok",
                          "build 接缝发布的 PackedMesh 句柄按 PackedMesh 布局 acquire 视图一致");
                    if (packed_acquire)
                    {
                        packed_acquire.value().reset();
                    }
                    check_error_of(assets.acquire<Mesh>(build_handle), AssetError::LayoutMismatch,
                        "idasset.collection.packed.build_seam_layout_mismatch",
                        "build 接缝产生的 PackedMesh 句柄按默认 Mesh 布局 acquire → LayoutMismatch");
                    SaveOptions seam_save{};
                    seam_save.format_key = "pmesh.v1";
                    seam_save.revision = 7;
                    const std::string seam_pmesh_out = out_dir + "/seam.pmesh";
                    const auto seam_saved = assets.save_to_file<ID::Bench::PackedMeshTag, PackedMeshBuildPolicy>(
                        lease, seam_pmesh_out, seam_save);
                    const std::string seam_saved_bytes = read_binary_file(seam_pmesh_out);
                    Check(static_cast<bool>(seam_saved) && g_packed_build_state.serialize_saw_revision
                              && seam_saved_bytes.size() == 16u + seam_expected.size() * sizeof(PackedVertex)
                              && seam_saved_bytes.compare(0, 6, "PMESH1") == 0,
                          "idasset.collection.packed.build_seam_pmesh_saved",
                          "build 接缝产物经静态策略 serialize 写出 .pmesh（PMESH1 + revision=7 + 3×20 字节）");
                    lease.reset();
                    std::error_code remove_error;
                    std::filesystem::remove(seam_source, remove_error);
                    Check(!remove_error && !file_exists(seam_source),
                          "idasset.collection.packed.build_seam_source_removed",
                          "移走源文件 seam.obj 后不再依赖源文件读回 .pmesh");
                    const bool seam_copied = !seam_saved_bytes.empty()
                        && write_binary_file(root_dir + "/seam.pmesh", seam_saved_bytes.data(),
                               seam_saved_bytes.size());
                    Check(seam_copied, "idasset.collection.packed.build_seam_pmesh_copied",
                          "前置：把 build 接缝写出的 .pmesh 放入挂载根");
                    if (seam_copied)
                    {
                        auto reloaded_seam = assets.load<ID::Bench::PackedMeshTag, PackedMeshBuildPolicy>(
                            "seam.pmesh");
                        bool reload_ok = false;
                        if (reloaded_seam)
                        {
                            AssetLease<ID::Bench::PackedMeshTag> lease = std::move(reloaded_seam).value();
                            const ID::Bench::PackedMeshView view = lease.view();
                            reload_ok = view.vertices.size() == 3
                                && packed_vertices_equal(view.vertices, seam_expected)
                                && g_packed_build_state.saw_pmesh_file;
                            check_error_of(assets.acquire<Mesh>(lease.handle()), AssetError::LayoutMismatch,
                                "idasset.collection.packed.build_seam_pmesh_layout_mismatch",
                                "源移走后读回的 build 接缝 .pmesh 句柄按默认 Mesh 布局 acquire → LayoutMismatch");
                            lease.reset();
                        }
                        Check(reload_ok, "idasset.collection.packed.build_seam_pmesh_reload_ok",
                              "源移走 .pmesh 仍可读回：deserialize 恢复交错视图且 3 项逐字节等于期望");
                    }
                }
                Check(build_loaded, "idasset.collection.packed.build_seam_load_ok",
                      "静态策略经 build_mesh_layout_from_source 从 seam.obj 加载 PackedMesh 成功");
                if (build_handle.is_valid())
                {
                    Check(static_cast<bool>(assets.unload(build_handle)),
                          "idasset.collection.packed.build_seam_unload_ok",
                          "build 接缝发布的槽位在租约释放后可卸载");
                }
            }
        }

        end_session_checked("idasset.collection.packed.session_end");
    }

    // ---- 跨进程复开办例的父进程与子进程辅助 ----

    constexpr const char* kChildCaseName = "collection_reopen_closure";

#if defined(_WIN32)
    struct CollectionChildOutcome
    {
        bool            spawned     = false;
        bool            timed_out   = false;
        unsigned long   exit_code   = 0;
    };

    CollectionChildOutcome run_collection_child_process(const std::string& capture_path) noexcept
    {
        CollectionChildOutcome outcome;

        char exe_path[MAX_PATH] = {};
        const DWORD exe_length = ::GetModuleFileNameA(nullptr, exe_path, sizeof(exe_path));
        if (exe_length == 0 || exe_length >= sizeof(exe_path))
        {
            return outcome;
        }

        SECURITY_ATTRIBUTES security{};
        security.nLength = sizeof(security);
        security.bInheritHandle = TRUE;

        HANDLE output_handle = ::CreateFileA(capture_path.c_str(), GENERIC_WRITE,
                                             FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output_handle == INVALID_HANDLE_VALUE)
        {
            return outcome;
        }

        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = output_handle;
        startup.hStdError = output_handle;
        startup.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);

        std::string command_line = std::string("\"") + exe_path + "\" \"--idasset-catalog-child="
            + kChildCaseName + "\"";
        PROCESS_INFORMATION process{};
        std::fflush(stdout);
        const BOOL created = ::CreateProcessA(nullptr, command_line.data(), nullptr, nullptr, TRUE, 0,
                                              nullptr, nullptr, &startup, &process);
        ::CloseHandle(output_handle);
        if (created == FALSE)
        {
            return outcome;
        }
        outcome.spawned = true;

        if (::WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0)
        {
            DWORD exit_code = 0;
            if (::GetExitCodeProcess(process.hProcess, &exit_code) != FALSE)
            {
                outcome.exit_code = static_cast<unsigned long>(exit_code);
            }
        }
        else
        {
            outcome.timed_out = true;
            ::TerminateProcess(process.hProcess, 1);
            ::WaitForSingleObject(process.hProcess, 5000);
        }

        ::CloseHandle(process.hThread);
        ::CloseHandle(process.hProcess);
        return outcome;
    }
#endif

    void CaseCollectionCrossProcessReopen() noexcept
    {
        const std::string export_dir = TempPath(kChildExportDir);
        const std::string capture_path = TempPath(kChildCapturePath);
        const bool fixtures_ready = reset_directory(export_dir);
        Check(fixtures_ready, "idasset.collection.child.fixtures_ready",
              "前置：准备跨进程复开导出目录");
        if (!fixtures_ready)
        {
            return;
        }

        bool exported_ok = false;
        if (begin_or_skip("idasset.collection.child.session"))
        {
            const LoadedHandle root = load_blob_handle(kChildRootContent);
            const LoadedHandle dep = load_text_handle(kChildDepContent);
            if (root.ok && dep.ok)
            {
                CollectionExportItem items[2] = {};
                items[0] = make_item("root", root.handle, "id.blob", "", "", 1, &kIdChildRoot, false);
                items[1] = make_item("dep", dep.handle, "id.text", "default", "idas.v1", 1, &kIdChildDep, false);
                CollectionReference references[2] = {};
                references[0] = make_reference("root", "dep", ID::Asset::kEmptyAssetId, "id.text", true,
                    CollectionReferenceKind::Meta);
                references[1] = make_reference("root", nullptr, kIdChildSoft, "id.text", false,
                    CollectionReferenceKind::Meta);
                const std::string_view roots[1] = { "root" };
                std::array<CollectionExportedEntry, 4> out{};
                auto exported = call_export(export_dir, items, 2, references, 2, roots, 1, out.data(),
                    out.size());
                exported_ok = static_cast<bool>(exported);
                Check(exported_ok, "idasset.collection.child.export_ok",
                      exported_ok ? std::string("前置：导出跨进程复开集合（固定根/硬依赖/软外部 ID）成功")
                                  : IdAssetTest::with_last_error("前置：导出跨进程复开集合失败"));
            }
            else
            {
                Check(false, "idasset.collection.child.handles_loaded",
                      IdAssetTest::with_last_error("前置：加载跨进程复开夹具句柄失败"));
            }
            end_session_checked("idasset.collection.child.session_end");
        }

#if defined(_WIN32)
        if (!exported_ok)
        {
            Check(false, "idasset.collection.child.export_precondition",
                  IdAssetTest::with_last_error("跨进程复开前置导出失败，无法启动子进程取证"));
            return;
        }
        std::error_code remove_error;
        std::filesystem::remove(capture_path, remove_error);
        const CollectionChildOutcome outcome = run_collection_child_process(capture_path);
        if (!outcome.spawned || outcome.timed_out)
        {
            Check(false, "idasset.collection.child.isolated_process",
                  "跨进程复开子进程应可启动并正常结束（spawned=true、未超时）");
            return;
        }
        const std::string capture = read_binary_file(capture_path);
        Check(outcome.exit_code == 0, "idasset.collection.child.exit_zero",
              "子进程退出码应为 0，实际 " + std::to_string(outcome.exit_code));
        Check(capture.find("RESULT collection_reopen_closure pass=") != std::string::npos
                  && capture.find("fail=0") != std::string::npos,
              "idasset.collection.child.capture_fail_zero",
              "子进程捕获文件含 RESULT 行且 fail=0（判定依据为退出码 + 落盘内容）");
#else
        (void)exported_ok;
        Uncovered("idasset.collection.child_reopen_closure",
                  "非 Windows 平台没有子进程隔离实现（framework.md §9），跨进程按 ID 复开闭包未取证");
#endif
    }

    // ---- 子进程入口实现（由 RunIdAssetCollectionChildCase 分派） ----

    int g_child_pass = 0;
    int g_child_fail = 0;

    void child_check(bool ok, const char* name, std::string_view detail = {}) noexcept
    {
        if (ok)
        {
            ++g_child_pass;
            std::fprintf(stdout, "PASS %s\n", name);
            return;
        }
        ++g_child_fail;
        if (detail.empty())
        {
            std::fprintf(stdout, "FAIL %s\n", name);
            return;
        }
        const std::string text(detail);
        std::fprintf(stdout, "FAIL %s (%s)\n", name, text.c_str());
    }

    int finish_child(const char* case_name) noexcept
    {
        std::fprintf(stdout, "RESULT %s pass=%d fail=%d\n", case_name, g_child_pass, g_child_fail);
        std::fflush(stdout);
        return (g_child_fail == 0) ? 0 : 1;
    }

    int run_collection_reopen_child() noexcept
    {
        const std::string export_dir = TempPath(kChildExportDir);
        auto opened = AssetCollectionMount::open_directory(export_dir);
        std::string open_detail;
        if (!opened)
        {
            open_detail = IdAssetTest::with_last_error("open_directory 失败");
        }
        child_check(static_cast<bool>(opened), "collection_child.open_directory", open_detail);
        if (!opened)
        {
            return finish_child(kChildCaseName);
        }
        AssetCollectionMount mount = std::move(opened).value();
        const AssetCatalog* const catalog = mount.catalog();
        child_check(catalog != nullptr && catalog->entry_count() == 2
                        && catalog->find(kIdChildRoot) != nullptr && catalog->find(kIdChildDep) != nullptr
                        && catalog->find(kIdChildSoft) == nullptr,
                    "collection_child.catalog_entries");
        if (!ID::Asset::init())
        {
            child_check(false, "collection_child.init", IdAssetTest::with_last_error("init() 返回 false"));
            return finish_child(kChildCaseName);
        }
        const AssetId roots[1] = { kIdChildRoot };
        auto loaded = ID::Asset::load_collection_closure(mount, std::span<const AssetId>(roots, 1),
            CollectionClosureOptions{});
        std::string load_detail;
        if (!loaded)
        {
            load_detail = IdAssetTest::with_last_error("load_collection_closure 失败");
        }
        child_check(static_cast<bool>(loaded), "collection_child.load_closure", load_detail);
        if (loaded)
        {
            AssetCollectionClosure closure = std::move(loaded).value();
            const std::span<const CollectionClosureMember> members = closure.members();
            child_check(members.size() == 2 && members[0].asset_id == kIdChildRoot && members[0].is_root
                            && members[1].asset_id == kIdChildDep && !members[1].is_root,
                        "collection_child.closure_members");
            {
                auto lease = closure.acquire(kIdChildRoot);
                child_check(static_cast<bool>(lease) && bytes_equal(lease.value().view(), kChildRootContent),
                            "collection_child.acquire_root_bytes");
            }
            {
                auto lease = closure.acquire(kIdChildDep);
                child_check(static_cast<bool>(lease) && bytes_equal(lease.value().view(), kChildDepContent),
                            "collection_child.acquire_dep_bytes");
            }
            AssetId soft[2] = {};
            auto soft_result = closure.soft_dependencies(std::span<AssetId>(soft, 2));
            child_check(static_cast<bool>(soft_result) && soft_result.value() == 1
                            && soft[0] == kIdChildSoft && closure.find(kIdChildSoft) == nullptr,
                        "collection_child.soft_dependency_listed_not_loaded");
            closure.close();
        }
        (void)ID::Asset::shutdown();
        return finish_child(kChildCaseName);
    }
} // namespace

namespace ID::Bench
{
    void IdAssetCollectionCorrectnessTest() noexcept
    {
        ReportLine("config (IDAsset collection): 被测对象 = IDPlugin/IDAsset 集合与流送公开面"
                   "（AssetCollection：导出/挂载/闭包/包；AssetStreaming：分块 pin/预算回收/CRC 校验）；"
                   "夹具与导出产物全部在构建临时目录运行时生成");
        ReportLine("config (IDAsset collection): 覆盖 = 导出与稳定 ID 去重/派生确定性 + 按 ID 复开硬软闭包"
                   " + 目录与 .idpak 包等价 + 包 catalog.json 条目 CRC 篡改反例（非 IDAS、读回必须失败）"
                   " + 旧挂载快照与 ChunkLease 在预算回收/trim 后仍可读 + 预算拒绝新块"
                   " + 损坏块 CRC 校验 + 跨进程复开子进程（collection_reopen_closure 已转发）"
                   " + PackedMesh 自定义布局（静态策略显式 opt-in 正反例、.pmesh 往返、交叉 LayoutMismatch、"
                   "build_mesh_layout_from_source 复用内置 OBJ 派生交错视图与源移走后 .pmesh 读回）");
        ReportLine("config (IDAsset collection): 未实现/契约外能力（语言/平台回退、补丁覆盖优先级、载荷内嵌 ID 重写、"
                   "业务级 mip/LOD/时间块流送、压缩块）不设用例、不记 Skip/Uncovered；"
                   "PackedMesh build 接缝已按 AssetMeshBuild.hpp 覆盖，非 Windows 子进程隔离按 Uncovered 登记");

        CaseCollectionExportAndReopen();
        CaseCollectionSnapshotPackageAndTrim();
        CaseCollectionCrossProcessReopen();
        CaseStreamingChunksCorrectness();
        CasePackedMeshCustomLayout();
    }

    int RunIdAssetCollectionChildCase(const char* case_name) noexcept
    {
        if (case_name == nullptr)
        {
            return 2;
        }
        if (std::strcmp(case_name, kChildCaseName) == 0)
        {
            return run_collection_reopen_child();
        }
        std::fprintf(stdout, "UNKNOWN_CASE %s\n", case_name);
        std::fflush(stdout);
        return 2;
    }
} // namespace ID::Bench
