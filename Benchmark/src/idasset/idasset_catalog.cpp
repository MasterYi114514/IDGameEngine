#include "idasset/idasset_catalog.hpp"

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
#include <utility>
#include <vector>

#include "IDAsset.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Storage/AssetCatalog.hpp"
#include "IDAsset/Storage/AssetPackage.hpp"
#include "IDAsset/Storage/AssetSource.hpp"
#include "IDAsset/Types/Blob.hpp"
#include "IDAsset/Types/Text.hpp"
#include "benchmark_support.hpp"
#include "idasset/idasset_collection.hpp"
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
 *  IDAsset 存储层正确性用例（散文件目录 `catalog.json` 与 `.idpak` 资源包）。
 *
 *  契约来源：`IDPlugin/IDAsset/include/IDAsset/Storage/AssetCatalog.hpp`、`AssetPackage.hpp`、`AssetSource.hpp`。
 *
 *  覆盖：
 *  - `AssetId` 十六进制文本往返、大小写与非法输入；
 *  - `serialize_catalog` 确定性（同集合不同输入顺序字节相同、条目按 ID 升序、依赖硬在前软在后并按 ID 去重、
 *    硬覆盖软）、字段校验反例（重复 ID、空 ID、revision=0、tombstone 带路径、键/路径/变体非法）、
 *    缓冲不足 `OutOfBudget`；
 *  - `write_catalog_file` 原子发布与失败保留既有文件、目录不存在 `IoError`、相对目录 `InvalidData`；
 *  - `open_file` / `parse`：条目实值、旧快照与覆盖层（高优先级整体覆盖、tombstone 显式保留并带修订号）、
 *    快照不可变（覆盖层建立后旧快照仍给旧值）、移动与关闭语义、重复/乱序条目与依赖、未知字段、
 *    版本不符、非法 JSON、截断、`max_bytes` 不足等反例；
 *  - `hard_closure` 发现顺序（根自身 → 硬依赖按 ID 升序深度优先）、软依赖不参与、缺失根/缺失硬依赖/tombstone
 *    目标 `MissingDependency`、成环 `DependencyCycle`、缓冲不足，`find_hard_cycle` 环路径与截断计数；
 *  - `.idpak`：写出、排序、条目实值、`read_at` 区间与越界/溢出、`open_source` 生命周期（包关闭后范围仍可读完）、
 *    `verify` 分块 CRC、数据区损坏后 `verify` 报 `InvalidData` 而 `open_file` 仍只看索引 CRC，
 *    路径/对齐/重复/空条目列表反例；
 *  - 跨进程目录回读：父进程导出 IDAS 文件与目录，子进程（`RunIdAssetCatalogChildCase`）仅挂载目录、
 *    按根 ID 查表并读回根与其硬依赖；`--idasset-catalog-child=` 已在主入口接线（Windows 子进程；非 Windows
 *    平台隔离按环境不适用登记 `Uncovered`）。本入口末尾同时调用集合与流送聚合入口
 *    `IdAssetCollectionCorrectnessTest()`（`RunIdAssetCatalogChildCase` 把 `collection_reopen_closure` 转发到
 *    `RunIdAssetCollectionChildCase`）。
 *
 *  纪律：夹具与产物全部在构建注入的临时目录内；每个用例自包含、失败由 `Check` 收集不终止进程。
 */

namespace
{
    namespace IdAssetTest = ID::Bench::IdAssetTest;

    using ID::Asset::AssetCatalog;
    using ID::Asset::AssetError;
    using ID::Asset::AssetId;
    using ID::Asset::AssetLease;
    using ID::Asset::AssetManager;
    using ID::Asset::AssetPackage;
    using ID::Asset::AssetPackageEntry;
    using ID::Asset::AssetPackageWriteEntry;
    using ID::Asset::AssetSource;
    using ID::Asset::Blob;
    using ID::Asset::CatalogEntry;
    using ID::Asset::CatalogRecord;
    using ID::Asset::CatalogRecordDependency;
    using ID::Asset::SaveOptions;
    using ID::Asset::Text;
    using ID::Bench::Check;
    using ID::Bench::ReportLine;
    using ID::Bench::Skip;
    using ID::Bench::TempPath;
    using ID::Bench::Uncovered;

    constexpr const char* kRedirectUnavailable =
        "环境不适用：StdoutRedirect 无法建立（非 Windows 平台未实现），生命周期入口的 IDLog 终端日志无法与报告输出分离";

    constexpr const char* kCrossProcessExportDir = "idasset/catalog/cross/export";
    constexpr const char* kCrossProcessSourceDir = "idasset/catalog/cross/src";
    constexpr const char* kCrossRootContent = "root-payload-bytes";
    constexpr const char* kCrossDependencyContent = "dep-text\r\n";

    constexpr std::size_t kControlBufferBytes = 16u * 1024u;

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
                  IdAssetTest::with_last_error("前置：干净会话 init() 返回 false"));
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

    bool ensure_directory(const std::string& path) noexcept
    {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        error.clear();
        return std::filesystem::is_directory(path, error);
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

    std::string read_binary_file(const std::string& path) noexcept
    {
        std::ifstream stream(path, std::ios::binary);
        if (!stream.is_open())
        {
            return std::string();
        }
        return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }

    std::span<const std::byte> as_bytes(const void* data, std::size_t size) noexcept
    {
        if (size == 0)
        {
            return std::span<const std::byte>();
        }
        return std::span<const std::byte>(static_cast<const std::byte*>(data), size);
    }

    template <typename T>
    void CheckErrorOf(const ID::Asset::Result<T>& result, AssetError expected,
                      const char* name, const char* detail) noexcept
    {
        Check(!result && result.error() == expected, name,
              std::string(detail) + "；期望 " + ID::Asset::asset_error_name(expected) + "，实际 "
                  + ID::Asset::asset_error_name(result.error()));
    }

    // ---- 记录构造与序列化辅助 ----

    constexpr AssetId make_asset_id(std::uint8_t tag) noexcept
    {
        AssetId id{};
        id.bytes[0] = tag;
        id.bytes[ID::Asset::kAssetIdBytes - 1] = static_cast<std::uint8_t>(tag ^ 0x5Au);
        return id;
    }

    constexpr AssetId kIdHardB = make_asset_id(0x10);
    constexpr AssetId kIdSoftC = make_asset_id(0x20);
    constexpr AssetId kIdRootA = make_asset_id(0x30);
    constexpr AssetId kIdOwnerT = make_asset_id(0x40);
    constexpr AssetId kIdTombstoneDep = make_asset_id(0x41);
    constexpr AssetId kIdCycleX = make_asset_id(0x50);
    constexpr AssetId kIdCycleY = make_asset_id(0x60);
    constexpr AssetId kIdMissing = make_asset_id(0x77);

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

    CatalogRecord make_record(const AssetId& id, const char* type_key, const char* format_key,
                              const char* layout_key, const char* variant, const char* relative_path,
                              std::uint32_t revision) noexcept
    {
        CatalogRecord record{};
        record.asset_id = id;
        copy_text(record.type_key, sizeof(record.type_key), type_key);
        copy_text(record.format_key, sizeof(record.format_key), format_key);
        copy_text(record.layout_key, sizeof(record.layout_key), layout_key);
        copy_text(record.variant, sizeof(record.variant), variant);
        copy_text(record.relative_path, sizeof(record.relative_path), relative_path);
        record.revision = revision;
        return record;
    }

    CatalogRecord make_tombstone(const AssetId& id, const char* type_key, std::uint32_t revision) noexcept
    {
        CatalogRecord record{};
        record.asset_id = id;
        copy_text(record.type_key, sizeof(record.type_key), type_key);
        record.revision = revision;
        record.is_tombstone = true;
        return record;
    }

    void add_dependency(CatalogRecord& record, const AssetId& target, const char* type_key, bool is_hard) noexcept
    {
        if (record.dependency_count >= ID::Asset::kMaxDependencies)
        {
            return;
        }
        CatalogRecordDependency& dependency = record.dependencies[record.dependency_count];
        dependency = CatalogRecordDependency{};
        dependency.asset_id = target;
        copy_text(dependency.type_key, sizeof(dependency.type_key), type_key);
        dependency.is_hard = is_hard;
        ++record.dependency_count;
    }

    struct SerializedCatalog
    {
        bool            ok      = false;
        AssetError      error   = AssetError::None;
        std::string     text{};
    };

    SerializedCatalog serialize_catalog_bytes(std::span<const CatalogRecord> records) noexcept
    {
        SerializedCatalog out{};
        std::vector<std::byte> buffer(kControlBufferBytes);
        const auto written = ID::Asset::serialize_catalog(records, std::span<std::byte>(buffer.data(), buffer.size()));
        if (!written)
        {
            out.error = written.error();
            return out;
        }
        out.text.assign(reinterpret_cast<const char*>(buffer.data()), written.value());
        out.ok = true;
        return out;
    }

    void CheckSerializeErrorOf(std::span<const CatalogRecord> records, AssetError expected,
                               const char* name, const char* detail) noexcept
    {
        std::vector<std::byte> buffer(kControlBufferBytes);
        CheckErrorOf(ID::Asset::serialize_catalog(records, std::span<std::byte>(buffer.data(), buffer.size())),
                     expected, name, detail);
    }

    // ---- 用例：AssetId 文本 ----

    void CaseAssetIdHex() noexcept
    {
        const AssetId id = make_asset_id(0x21);
        const ID::Asset::AssetIdHex hex = ID::Asset::format_asset_id_hex(id);
        const std::string text(hex.text, ID::Asset::kAssetIdBytes * 2);
        Check(text.size() == 32 && text[0] == '2' && text[1] == '1'
                  && text.find_first_not_of("0123456789abcdef") == std::string::npos,
              "idasset.catalog.hex.format", "format_asset_id_hex 输出 32 位小写十六进制（前导零保留）");
        const auto parsed = ID::Asset::parse_asset_id_hex(text);
        Check(parsed.has_value() && *parsed == id, "idasset.catalog.hex.roundtrip",
              "parse_asset_id_hex 解析规范文本得到同一 128 位 ID");
        std::string upper = text;
        for (char& ch : upper)
        {
            if (ch >= 'a' && ch <= 'f')
            {
                ch = static_cast<char>(ch - 'a' + 'A');
            }
        }
        const auto parsed_upper = ID::Asset::parse_asset_id_hex(upper);
        Check(parsed_upper.has_value() && *parsed_upper == id, "idasset.catalog.hex.uppercase_accepted",
              "解析接受大写十六进制并得到同一 ID");
        Check(!ID::Asset::parse_asset_id_hex(std::string_view(text).substr(0, 31)).has_value(),
              "idasset.catalog.hex.short_rejected", "31 字符文本 → 无值");
        Check(!ID::Asset::parse_asset_id_hex(text + "0").has_value(),
              "idasset.catalog.hex.long_rejected", "33 字符文本 → 无值");
        Check(!ID::Asset::parse_asset_id_hex("zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz").has_value(),
              "idasset.catalog.hex.invalid_char_rejected", "含非十六进制字符 → 无值");
        const AssetId empty{};
        const ID::Asset::AssetIdHex empty_hex = ID::Asset::format_asset_id_hex(empty);
        Check(std::string_view(empty_hex.text, 32) == "00000000000000000000000000000000",
              "idasset.catalog.hex.empty_id_all_zero", "全零 ID 写出 32 个 '0'");
    }

    // ---- 用例：目录序列化与原子发布 ----

    void CaseCatalogSerializeAndWrite() noexcept
    {
        const std::string dir = TempPath("idasset/catalog/serialize");
        Check(ensure_directory(dir), "idasset.catalog.serialize.dir_created", "前置：创建目录夹具目录");

        CatalogRecord root = make_record(kIdRootA, "id.blob", "idas.v1", "default", "", "blob/a.idasset", 1);
        add_dependency(root, kIdSoftC, "id.blob", false);
        add_dependency(root, kIdHardB, "id.text", true);
        add_dependency(root, kIdHardB, "id.text", true);     // 重复依赖：写出去重

        const CatalogRecord hard_b = make_record(kIdHardB, "id.text", "idas.v1", "default", "", "text/b.idasset", 2);
        const CatalogRecord soft_c = make_record(kIdSoftC, "id.blob", "idas.v1", "default", "", "blob/c.idasset", 1);

        const CatalogRecord ordered[] = { root, hard_b, soft_c };
        const CatalogRecord shuffled[] = { soft_c, root, hard_b };
        const SerializedCatalog first = serialize_catalog_bytes(std::span<const CatalogRecord>(ordered, 3));
        const SerializedCatalog second = serialize_catalog_bytes(std::span<const CatalogRecord>(shuffled, 3));
        Check(first.ok, "idasset.catalog.serialize.ok", "三条记录序列化成功");
        Check(first.ok && second.ok && first.text == second.text,
              "idasset.catalog.serialize.deterministic", "输入顺序打乱后输出字节完全相同（确定性写出）");
        if (first.ok)
        {
            const ID::Asset::AssetIdHex b_hex = ID::Asset::format_asset_id_hex(kIdHardB);
            const ID::Asset::AssetIdHex c_hex = ID::Asset::format_asset_id_hex(kIdSoftC);
            const ID::Asset::AssetIdHex a_hex = ID::Asset::format_asset_id_hex(kIdRootA);
            const std::size_t b_pos = first.text.find(std::string(b_hex.text, 32));
            const std::size_t c_pos = first.text.find(std::string(c_hex.text, 32));
            const std::size_t a_pos = first.text.find(std::string(a_hex.text, 32));
            Check(b_pos != std::string::npos && c_pos != std::string::npos && a_pos != std::string::npos
                      && b_pos < c_pos && c_pos < a_pos,
                  "idasset.catalog.serialize.entries_sorted_by_id",
                  "条目按 ID 字节升序写出（0x10 < 0x20 < 0x30）");
            Check(first.text.find("\"catalog_version\":1") != std::string::npos
                      && first.text.find("\"deleted\":false") != std::string::npos,
                  "idasset.catalog.serialize.fields",
                  "根对象含 catalog_version=1、条目含九个固定字段（deleted=false）");

            auto parsed = AssetCatalog::parse(as_bytes(first.text.data(), first.text.size()));
            Check(static_cast<bool>(parsed), "idasset.catalog.serialize.parse_back_ok", "序列化字节可被 parse 读回");
            if (parsed)
            {
                AssetCatalog catalog = std::move(parsed).value();
                Check(catalog.is_open() && catalog.entry_count() == 3 && catalog.entries().size() == 3,
                      "idasset.catalog.serialize.parse_back_entries", "读回 3 个条目并处于打开状态");
                const CatalogEntry* entry = catalog.find(kIdRootA);
                Check(entry != nullptr && entry->type_key == "id.blob" && entry->format_key == "idas.v1"
                          && entry->layout_key == "default" && entry->relative_path == "blob/a.idasset"
                          && entry->revision == 1 && !entry->is_tombstone,
                      "idasset.catalog.serialize.entry_fields", "根条目字段与写入记录一致");
                Check(entry != nullptr && entry->dependencies.size() == 2
                          && entry->dependencies[0].asset_id == kIdHardB && entry->dependencies[0].is_hard
                          && entry->dependencies[0].type_key == "id.text"
                          && entry->dependencies[1].asset_id == kIdSoftC && !entry->dependencies[1].is_hard,
                      "idasset.catalog.serialize.dependencies_canonical",
                      "依赖去重（重复 ID 只留一项）且硬依赖在前、软依赖在后");
                const CatalogEntry* b_entry = catalog.find(kIdHardB);
                Check(b_entry != nullptr && b_entry->revision == 2 && b_entry->relative_path == "text/b.idasset",
                      "idasset.catalog.serialize.hard_dep_entry", "第二条目 revision=2 与路径与写入一致");
                catalog.close();
                Check(!catalog.is_open() && catalog.entry_count() == 0 && catalog.find(kIdRootA) == nullptr,
                      "idasset.catalog.serialize.closed_state", "close() 后不再打开、条目数为 0、查找返回 nullptr");
            }

            std::vector<std::byte> tiny(first.text.size() - 1);
            CheckErrorOf(ID::Asset::serialize_catalog(std::span<const CatalogRecord>(ordered, 3),
                             std::span<std::byte>(tiny.data(), tiny.size())),
                         AssetError::OutOfBudget,
                         "idasset.catalog.serialize.buffer_too_small", "输出缓冲少 1 字节 → OutOfBudget");
        }

        // 反例：同 ID 重复、空 ID、revision=0、tombstone 带路径、键/路径/变体非法
        {
            const CatalogRecord duplicate[] = { hard_b, hard_b };
            CheckSerializeErrorOf(std::span<const CatalogRecord>(duplicate, 2), AssetError::InvalidData,
                                  "idasset.catalog.serialize.duplicate_id", "同一 ID 出现两次 → InvalidData");
        }
        {
            const CatalogRecord empty_id =
                make_record(AssetId{}, "id.blob", "idas.v1", "default", "", "blob/x.idasset", 1);
            CheckSerializeErrorOf(std::span<const CatalogRecord>(&empty_id, 1), AssetError::InvalidData,
                                  "idasset.catalog.serialize.empty_id", "全零 AssetId → InvalidData");
        }
        {
            const CatalogRecord bad_revision =
                make_record(kIdRootA, "id.blob", "idas.v1", "default", "", "blob/a.idasset", 0);
            CheckSerializeErrorOf(std::span<const CatalogRecord>(&bad_revision, 1), AssetError::InvalidData,
                                  "idasset.catalog.serialize.revision_zero", "revision=0 → InvalidData");
        }
        {
            CatalogRecord bad_tombstone = make_tombstone(kIdRootA, "id.blob", 2);
            copy_text(bad_tombstone.relative_path, sizeof(bad_tombstone.relative_path), "blob/a.idasset");
            CheckSerializeErrorOf(std::span<const CatalogRecord>(&bad_tombstone, 1), AssetError::InvalidData,
                                  "idasset.catalog.serialize.tombstone_with_path",
                                  "tombstone 带路径 → InvalidData");
        }
        {
            const CatalogRecord bad_path =
                make_record(kIdRootA, "id.blob", "idas.v1", "default", "", "../escape.idasset", 1);
            CheckSerializeErrorOf(std::span<const CatalogRecord>(&bad_path, 1), AssetError::InvalidData,
                                  "idasset.catalog.serialize.invalid_path", "含 `..` 的相对路径 → InvalidData");
        }
        {
            const CatalogRecord bad_variant =
                make_record(kIdRootA, "id.blob", "idas.v1", "default", "bad variant", "blob/a.idasset", 1);
            CheckSerializeErrorOf(std::span<const CatalogRecord>(&bad_variant, 1), AssetError::InvalidData,
                                  "idasset.catalog.serialize.invalid_variant", "变体键含空格 → InvalidData");
        }
        {
            const CatalogRecord bad_type =
                make_record(kIdRootA, "", "idas.v1", "default", "", "blob/a.idasset", 1);
            CheckSerializeErrorOf(std::span<const CatalogRecord>(&bad_type, 1), AssetError::InvalidData,
                                  "idasset.catalog.serialize.empty_type_key", "空类型键 → InvalidData");
        }

        // 原子发布与失败保留既有文件
        const std::string catalog_path = dir + "/catalog.json";
        Check(static_cast<bool>(ID::Asset::write_catalog_file(dir, std::span<const CatalogRecord>(ordered, 3))),
              "idasset.catalog.write.ok", "write_catalog_file 发布 catalog.json 成功");
        const std::string before = read_binary_file(catalog_path);
        Check(!before.empty() && before == first.text, "idasset.catalog.write.content_matches_serialize",
              "写出的 catalog.json 与 serialize_catalog 字节完全相同");
        {
            const CatalogRecord duplicates[2] = { hard_b, hard_b };
            CheckErrorOf(ID::Asset::write_catalog_file(dir, std::span<const CatalogRecord>(duplicates, 2)),
                         AssetError::InvalidData,
                         "idasset.catalog.write.invalid_records_rejected", "非法记录（含重复 ID）→ InvalidData");
        }
        Check(read_binary_file(catalog_path) == before, "idasset.catalog.write.failure_keeps_file",
              "发布失败保留既有 catalog.json 字节不变");
        CheckErrorOf(ID::Asset::write_catalog_file(TempPath("idasset/catalog/serialize/missing_dir"),
                         std::span<const CatalogRecord>(ordered, 3)),
                     AssetError::IoError,
                     "idasset.catalog.write.missing_directory", "目标目录不存在 → IoError");
        CheckErrorOf(ID::Asset::write_catalog_file("relative/dir", std::span<const CatalogRecord>(ordered, 3)),
                     AssetError::InvalidData,
                     "idasset.catalog.write.relative_directory", "相对目录路径 → InvalidData");

        // 打开：正例与文件系统反例
        auto opened = AssetCatalog::open_file(catalog_path);
        Check(static_cast<bool>(opened) && opened.value().entry_count() == 3,
              "idasset.catalog.open.file_ok", "open_file 读回 3 个条目");
        if (opened)
        {
            opened.value().close();
        }
        CheckErrorOf(AssetCatalog::open_file(TempPath("idasset/catalog/serialize/missing.json")),
                     AssetError::IoError,
                     "idasset.catalog.open.missing_file", "文件不存在 → IoError");
        CheckErrorOf(AssetCatalog::open_file("relative/catalog.json"), AssetError::InvalidData,
                     "idasset.catalog.open.relative_path", "相对路径 → InvalidData");
        CheckErrorOf(AssetCatalog::open_file(catalog_path, 16), AssetError::OutOfBudget,
                     "idasset.catalog.open.max_bytes_exceeded", "max_bytes=16 小于文件 → OutOfBudget");
    }

    // ---- 用例：目录解析反例 ----

    void CaseCatalogParseNegatives() noexcept
    {
        const std::string entry_template =
            "{\"id\":\"00000000000000000000000000000001\",\"type\":\"id.blob\",\"format\":\"idas.v1\","
            "\"layout\":\"default\",\"variant\":\"\",\"path\":\"blob/a.idasset\",\"revision\":1,"
            "\"deleted\":false,\"dependencies\":[]}";
        const std::string good_body = "{\"catalog_version\":1,\"entries\":[" + entry_template + "]}";

        struct BadCase
        {
            const char* name;
            std::string text;
        };
        const BadCase cases[] = {
            { "idasset.catalog.parse.good_baseline", good_body },
            { "idasset.catalog.parse.not_json", "not a catalog" },
            { "idasset.catalog.parse.version_two",
              "{\"catalog_version\":2,\"entries\":[" + entry_template + "]}" },
            { "idasset.catalog.parse.unknown_root_key", "{\"catalog_version\":1,\"entries\":[],\"extra\":1}" },
            { "idasset.catalog.parse.entries_not_array", "{\"catalog_version\":1,\"entries\":{}}" },
            { "idasset.catalog.parse.entry_missing_field",
              "{\"catalog_version\":1,\"entries\":[{\"id\":\"00000000000000000000000000000001\","
              "\"type\":\"id.blob\"}]}" },
            { "idasset.catalog.parse.duplicate_entries",
              "{\"catalog_version\":1,\"entries\":[" + entry_template + "," + entry_template + "]}" },
            { "idasset.catalog.parse.unsorted_entries",
              "{\"catalog_version\":1,\"entries\":["
              "{\"id\":\"00000000000000000000000000000002\",\"type\":\"id.blob\",\"format\":\"idas.v1\","
              "\"layout\":\"default\",\"variant\":\"\",\"path\":\"blob/b.idasset\",\"revision\":1,"
              "\"deleted\":false,\"dependencies\":[]}," + entry_template + "]}" },
            { "idasset.catalog.parse.bad_revision",
              "{\"catalog_version\":1,\"entries\":[{\"id\":\"00000000000000000000000000000001\","
              "\"type\":\"id.blob\",\"format\":\"idas.v1\",\"layout\":\"default\",\"variant\":\"\","
              "\"path\":\"blob/a.idasset\",\"revision\":0,\"deleted\":false,\"dependencies\":[]}]}" },
            { "idasset.catalog.parse.tombstone_with_path",
              "{\"catalog_version\":1,\"entries\":[{\"id\":\"00000000000000000000000000000001\","
              "\"type\":\"id.blob\",\"format\":\"idas.v1\",\"layout\":\"default\",\"variant\":\"\","
              "\"path\":\"blob/a.idasset\",\"revision\":2,\"deleted\":true,\"dependencies\":[]}]}" },
            { "idasset.catalog.parse.soft_before_hard_dependency",
              "{\"catalog_version\":1,\"entries\":[{\"id\":\"00000000000000000000000000000001\","
              "\"type\":\"id.blob\",\"format\":\"idas.v1\",\"layout\":\"default\",\"variant\":\"\","
              "\"path\":\"blob/a.idasset\",\"revision\":1,\"deleted\":false,\"dependencies\":["
              "{\"id\":\"00000000000000000000000000000002\",\"type\":\"id.blob\",\"strength\":0},"
              "{\"id\":\"00000000000000000000000000000002\",\"type\":\"id.blob\",\"strength\":1}]}]}" },
            { "idasset.catalog.parse.duplicate_dependency",
              "{\"catalog_version\":1,\"entries\":[{\"id\":\"00000000000000000000000000000001\","
              "\"type\":\"id.blob\",\"format\":\"idas.v1\",\"layout\":\"default\",\"variant\":\"\","
              "\"path\":\"blob/a.idasset\",\"revision\":1,\"deleted\":false,\"dependencies\":["
              "{\"id\":\"00000000000000000000000000000002\",\"type\":\"id.blob\",\"strength\":1},"
              "{\"id\":\"00000000000000000000000000000002\",\"type\":\"id.blob\",\"strength\":1}]}]}" },
            { "idasset.catalog.parse.bad_strength",
              "{\"catalog_version\":1,\"entries\":[{\"id\":\"00000000000000000000000000000001\","
              "\"type\":\"id.blob\",\"format\":\"idas.v1\",\"layout\":\"default\",\"variant\":\"\","
              "\"path\":\"blob/a.idasset\",\"revision\":1,\"deleted\":false,\"dependencies\":["
              "{\"id\":\"00000000000000000000000000000002\",\"type\":\"id.blob\",\"strength\":2}]}]}" },
        };
        for (const BadCase& item : cases)
        {
            const auto parsed = AssetCatalog::parse(as_bytes(item.text.data(), item.text.size()));
            if (std::strcmp(item.name, "idasset.catalog.parse.good_baseline") == 0)
            {
                Check(static_cast<bool>(parsed) && parsed.value().entry_count() == 1, item.name,
                      "基线合法目录可被 parse 读回 1 个条目");
            }
            else
            {
                CheckErrorOf(parsed, AssetError::InvalidData, item.name,
                             "非法目录内容（版本/字段/顺序/重复/依赖排序/修订）→ InvalidData");
            }
        }
        const std::string truncated = good_body.substr(0, good_body.size() - 4);
        CheckErrorOf(AssetCatalog::parse(as_bytes(truncated.data(), truncated.size())), AssetError::InvalidData,
                     "idasset.catalog.parse.truncated", "截断的 JSON → InvalidData");
    }

    // ---- 用例：覆盖层、tombstone 与旧快照 ----

    void CaseCatalogOverlayAndSnapshots() noexcept
    {
        const std::string base = TempPath("idasset/catalog/overlay");
        const std::string layer0_dir = base + "/l0";
        const std::string layer1_dir = base + "/l1";
        Check(ensure_directory(layer0_dir) && ensure_directory(layer1_dir),
              "idasset.catalog.overlay.dir_created", "前置：创建两个目录层目录");

        const CatalogRecord layer0_records[] = {
            make_record(kIdRootA, "id.blob", "idas.v1", "default", "", "blob/a-v1.idasset", 1),
            make_record(kIdHardB, "id.text", "idas.v1", "default", "", "text/b-v1.idasset", 1),
        };
        const CatalogRecord layer1_records[] = {
            make_tombstone(kIdRootA, "id.blob", 3),
            make_record(kIdHardB, "id.text", "idas.v1", "default", "", "text/b-v2.idasset", 2),
        };
        const bool written =
            static_cast<bool>(ID::Asset::write_catalog_file(layer0_dir,
                std::span<const CatalogRecord>(layer0_records, 2)))
            && static_cast<bool>(ID::Asset::write_catalog_file(layer1_dir,
                std::span<const CatalogRecord>(layer1_records, 2)));
        Check(written, "idasset.catalog.overlay.layers_written", "前置：写出两层 catalog.json");

        const std::string layer0_path = layer0_dir + "/catalog.json";
        const std::string layer1_path = layer1_dir + "/catalog.json";

        auto opened_old = AssetCatalog::open_file(layer0_path);
        Check(static_cast<bool>(opened_old), "idasset.catalog.overlay.old_snapshot_open", "打开第 0 层快照成功");
        if (!opened_old)
        {
            return;
        }
        AssetCatalog old_snapshot = std::move(opened_old).value();
        const CatalogEntry* old_b = old_snapshot.find(kIdHardB);
        Check(old_snapshot.entry_count() == 2 && old_b != nullptr && old_b->revision == 1
                  && old_b->relative_path == "text/b-v1.idasset",
              "idasset.catalog.overlay.old_snapshot_values", "第 0 层快照：B 为 revision 1 与旧路径");
        const CatalogEntry* old_a = old_snapshot.find(kIdRootA);
        Check(old_a != nullptr && !old_a->is_tombstone && old_a->relative_path == "blob/a-v1.idasset",
              "idasset.catalog.overlay.old_snapshot_a_present", "第 0 层快照：A 未被删除");

        const std::string_view layers[2] = { layer0_path, layer1_path };
        auto merged = AssetCatalog::open_overlay(std::span<const std::string_view>(layers, 2));
        Check(static_cast<bool>(merged), "idasset.catalog.overlay.open_ok", "两层目录合并成功");
        if (merged)
        {
            AssetCatalog overlay = std::move(merged).value();
            Check(overlay.entry_count() == 2, "idasset.catalog.overlay.entry_count",
                  "覆盖层条目数为 2（同 ID 整体覆盖，不是追加）");
            const CatalogEntry* a_entry = overlay.find(kIdRootA);
            Check(a_entry != nullptr && a_entry->is_tombstone && a_entry->revision == 3
                      && a_entry->relative_path.empty() && a_entry->dependencies.empty()
                      && a_entry->type_key == "id.blob",
                  "idasset.catalog.overlay.tombstone_preserved",
                  "高优先级的 tombstone 显式保留（is_tombstone=true、路径与依赖为空、保留修订号 3）");
            const CatalogEntry* b_entry = overlay.find(kIdHardB);
            Check(b_entry != nullptr && !b_entry->is_tombstone && b_entry->revision == 2
                      && b_entry->relative_path == "text/b-v2.idasset",
                  "idasset.catalog.overlay.high_priority_overrides", "同 ID 条目被高优先级层整体覆盖");

            // 旧快照不受新快照建立影响
            const CatalogEntry* old_b_after = old_snapshot.find(kIdHardB);
            const CatalogEntry* old_a_after = old_snapshot.find(kIdRootA);
            Check(old_snapshot.is_open() && old_snapshot.entry_count() == 2
                      && old_b_after != nullptr && old_b_after->revision == 1
                      && old_b_after->relative_path == "text/b-v1.idasset"
                      && old_a_after != nullptr && !old_a_after->is_tombstone
                      && old_a_after->relative_path == "blob/a-v1.idasset",
                  "idasset.catalog.overlay.old_snapshot_immutable",
                  "覆盖层建立后旧快照仍返回旧修订/旧路径且 A 仍存在（不可变快照）");

            // 移动语义与关闭
            AssetCatalog moved = std::move(overlay);
            Check(!overlay.is_open() && moved.is_open() && moved.find(kIdHardB) != nullptr,
                  "idasset.catalog.overlay.move_transfers_ownership", "移动后源为空、目标可查找");
            moved.close();
            Check(!moved.is_open() && moved.find(kIdHardB) == nullptr && moved.entry_count() == 0,
                  "idasset.catalog.overlay.moved_close", "移动后的快照 close() 后查找返回 nullptr 且条目数为 0");
            moved.close();
        }

        old_snapshot.close();
        Check(!old_snapshot.is_open(), "idasset.catalog.overlay.old_snapshot_close", "旧快照可独立关闭");
        old_snapshot.close();

        // 覆盖层反例
        CheckErrorOf(AssetCatalog::open_overlay(std::span<const std::string_view>()), AssetError::InvalidData,
                     "idasset.catalog.overlay.empty_layers", "空层列表 → InvalidData");
        const std::string_view missing_layer[1] = { TempPath("idasset/catalog/overlay/none/catalog.json") };
        CheckErrorOf(AssetCatalog::open_overlay(std::span<const std::string_view>(missing_layer, 1)),
                     AssetError::IoError,
                     "idasset.catalog.overlay.missing_layer_file", "某层文件不存在 → IoError");
    }

    // ---- 用例：硬依赖闭包与环诊断 ----

    void CaseCatalogClosureAndCycles() noexcept
    {
        const std::string dir = TempPath("idasset/catalog/closure");
        Check(ensure_directory(dir), "idasset.catalog.closure.dir_created", "前置：创建闭包夹具目录");

        CatalogRecord root = make_record(kIdRootA, "id.blob", "idas.v1", "default", "", "blob/a.idasset", 1);
        add_dependency(root, kIdHardB, "id.text", true);
        add_dependency(root, kIdMissing, "id.text", false);      // 缺失的软依赖不参与闭包
        CatalogRecord b = make_record(kIdHardB, "id.text", "idas.v1", "default", "", "text/b.idasset", 1);
        add_dependency(b, kIdSoftC, "id.blob", true);
        const CatalogRecord c = make_record(kIdSoftC, "id.blob", "idas.v1", "default", "", "blob/c.idasset", 1);
        CatalogRecord owner = make_record(kIdOwnerT, "id.blob", "idas.v1", "default", "", "blob/t.idasset", 1);
        add_dependency(owner, kIdTombstoneDep, "id.blob", true);
        const CatalogRecord tombstone = make_tombstone(kIdTombstoneDep, "id.blob", 4);
        CatalogRecord cycle_x = make_record(kIdCycleX, "id.blob", "idas.v1", "default", "", "blob/x.idasset", 1);
        add_dependency(cycle_x, kIdCycleY, "id.blob", true);
        CatalogRecord cycle_y = make_record(kIdCycleY, "id.blob", "idas.v1", "default", "", "blob/y.idasset", 1);
        add_dependency(cycle_y, kIdCycleX, "id.blob", true);

        const CatalogRecord records[] = { root, b, c, owner, tombstone, cycle_x, cycle_y };
        Check(static_cast<bool>(ID::Asset::write_catalog_file(dir, std::span<const CatalogRecord>(records, 7))),
              "idasset.catalog.closure.catalog_written", "前置：写出含闭包/环/tombstone 的目录");

        auto opened = AssetCatalog::open_file(dir + "/catalog.json");
        Check(static_cast<bool>(opened), "idasset.catalog.closure.open_ok", "打开闭包夹具目录成功");
        if (!opened)
        {
            return;
        }
        AssetCatalog catalog = std::move(opened).value();

        AssetId closure_out[8] = {};
        const AssetId root_ids[1] = { kIdRootA };
        const auto closure = catalog.hard_closure(std::span<const AssetId>(root_ids, 1),
            std::span<AssetId>(closure_out, 8));
        Check(static_cast<bool>(closure) && closure.value() == 3 && closure_out[0] == kIdRootA
                  && closure_out[1] == kIdHardB && closure_out[2] == kIdSoftC,
              "idasset.catalog.closure.order",
              "硬依赖闭包按发现顺序 [A, B, C] 去重输出；缺失的软依赖不参与也不报错");
        CheckErrorOf(catalog.hard_closure(std::span<const AssetId>(root_ids, 1),
                         std::span<AssetId>(closure_out, 2)),
                     AssetError::OutOfBudget,
                     "idasset.catalog.closure.buffer_too_small", "输出缓冲只能放 2 个 ID 而闭包为 3 → OutOfBudget");

        const AssetId owner_ids[1] = { kIdOwnerT };
        CheckErrorOf(catalog.hard_closure(std::span<const AssetId>(owner_ids, 1),
                         std::span<AssetId>(closure_out, 8)),
                     AssetError::MissingDependency,
                     "idasset.catalog.closure.hard_dependency_tombstone",
                     "硬依赖指向 tombstone 条目 → MissingDependency（不当作存在）");
        const AssetId missing_ids[1] = { kIdMissing };
        CheckErrorOf(catalog.hard_closure(std::span<const AssetId>(missing_ids, 1),
                         std::span<AssetId>(closure_out, 8)),
                     AssetError::MissingDependency,
                     "idasset.catalog.closure.missing_root", "根 ID 不存在 → MissingDependency");
        const AssetId empty_root[1] = { AssetId{} };
        CheckErrorOf(catalog.hard_closure(std::span<const AssetId>(empty_root, 1),
                         std::span<AssetId>(closure_out, 8)),
                     AssetError::InvalidData,
                     "idasset.catalog.closure.empty_root_id", "根 ID 为全零 → InvalidData");
        const auto empty_closure = catalog.hard_closure(std::span<const AssetId>(), std::span<AssetId>(closure_out, 8));
        Check(static_cast<bool>(empty_closure) && empty_closure.value() == 0,
              "idasset.catalog.closure.empty_roots_zero", "空根数组返回 0 个 ID");

        const AssetId cycle_ids[1] = { kIdCycleX };
        CheckErrorOf(catalog.hard_closure(std::span<const AssetId>(cycle_ids, 1),
                         std::span<AssetId>(closure_out, 8)),
                     AssetError::DependencyCycle,
                     "idasset.catalog.closure.cycle_detected", "X→Y→X 硬依赖成环 → DependencyCycle");

        AssetId cycle_path[8] = {};
        const auto report = catalog.find_hard_cycle(std::span<AssetId>(cycle_path, 8));
        Check(static_cast<bool>(report) && report.value().has_cycle
                  && report.value().cycle_id_count == 3 && report.value().ids_written == 3
                  && cycle_path[0] == kIdCycleX && cycle_path[1] == kIdCycleY && cycle_path[2] == kIdCycleX,
              "idasset.catalog.closure.cycle_report",
              "环诊断报告完整环路径 [X, Y, X]（首尾同一 ID）与计数 3");
        AssetId short_path[1] = {};
        const auto short_report = catalog.find_hard_cycle(std::span<AssetId>(short_path, 1));
        Check(static_cast<bool>(short_report) && short_report.value().has_cycle
                  && short_report.value().cycle_id_count == 3 && short_report.value().ids_written == 1
                  && short_path[0] == kIdCycleX,
              "idasset.catalog.closure.cycle_report_truncated",
              "输出缓冲不足时按容量截断并如实报告 cycle_id_count=3 与 ids_written=1");

        // 未打开的快照
        AssetCatalog closed;
        Check(closed.find(kIdRootA) == nullptr && closed.entry_count() == 0 && closed.entries().empty(),
              "idasset.catalog.closure.unopened_lookup", "未打开快照查找返回 nullptr、条目为空");
        CheckErrorOf(closed.hard_closure(std::span<const AssetId>(root_ids, 1),
                         std::span<AssetId>(closure_out, 8)),
                     AssetError::InvalidData,
                     "idasset.catalog.closure.unopened_closure", "未打开快照 hard_closure → InvalidData");
        CheckErrorOf(closed.find_hard_cycle(std::span<AssetId>(cycle_path, 8)), AssetError::InvalidData,
                     "idasset.catalog.closure.unopened_cycle", "未打开快照 find_hard_cycle → InvalidData");
    }

    // ---- 用例：资源包区间读取 ----

    void CasePackageRanges() noexcept
    {
        const std::string dir = TempPath("idasset/catalog/package");
        Check(ensure_directory(dir), "idasset.catalog.package.dir_created", "前置：创建包夹具目录");

        const std::string payload_a = "ABCDEFGH";
        const std::string payload_b = "hello-package";
        AssetPackageWriteEntry entries[2] = {};
        copy_text(entries[0].path, sizeof(entries[0].path), "a.bin");
        entries[0].asset_id = kIdHardB;
        entries[0].bytes = reinterpret_cast<const std::byte*>(payload_a.data());
        entries[0].size = payload_a.size();
        entries[0].alignment = 16;
        entries[0].is_required = true;
        copy_text(entries[1].path, sizeof(entries[1].path), "b/c.txt");
        entries[1].asset_id = kIdSoftC;
        entries[1].bytes = reinterpret_cast<const std::byte*>(payload_b.data());
        entries[1].size = payload_b.size();
        entries[1].alignment = 16;
        entries[1].is_required = false;

        const std::string package_path = dir + "/sample.idpak";
        Check(static_cast<bool>(ID::Asset::write_package_file(package_path,
                  std::span<const AssetPackageWriteEntry>(entries, 2))),
              "idasset.catalog.package.write_ok", "write_package_file 写出 .idpak 成功");

        auto opened = AssetPackage::open_file(package_path, 1u << 20);
        Check(static_cast<bool>(opened), "idasset.catalog.package.open_ok", "open_file 打开包成功");
        if (opened)
        {
            AssetPackage package = std::move(opened).value();
            Check(package.is_open() && package.entry_count() == 2 && package.package_bytes() > 48
                      && package.entries().size() == 2,
                  "idasset.catalog.package.shape", "包快照含 2 个条目且记录文件长度");
            const AssetPackageEntry* first = package.find("a.bin");
            const AssetPackageEntry* second = package.find("b/c.txt");
            Check(first != nullptr && second != nullptr
                      && package.entries()[0].path == "a.bin" && package.entries()[1].path == "b/c.txt",
                  "idasset.catalog.package.entries_sorted", "条目按路径字节升序（a.bin 先于 b/c.txt）");
            Check(first != nullptr && first->stored_bytes == payload_a.size()
                      && first->asset_id == kIdHardB && first->is_required
                      && first->alignment == 16 && (first->data_offset % first->alignment) == 0,
                  "idasset.catalog.package.entry_fields",
                  "条目记录存储字节数、AssetId、必需位、对齐与按声明对齐的数据偏移");
            Check(second != nullptr && !second->is_required && second->asset_id == kIdSoftC,
                  "idasset.catalog.package.optional_entry", "非必需条目的 is_required=false 被保留");
            Check(package.find("missing.bin") == nullptr, "idasset.catalog.package.find_missing",
                  "未找到路径返回 nullptr");

            std::byte buffer[16] = {};
            const auto partial = package.read_at("a.bin", 2, std::span<std::byte>(buffer, 3));
            Check(static_cast<bool>(partial) && partial.value() == 3
                      && std::to_integer<unsigned>(buffer[0]) == static_cast<unsigned>('C')
                      && std::to_integer<unsigned>(buffer[1]) == static_cast<unsigned>('D')
                      && std::to_integer<unsigned>(buffer[2]) == static_cast<unsigned>('E'),
                  "idasset.catalog.package.read_at_slice",
                  "read_at 按条目内相对偏移读出区间 [2,5) 且不截断");
            CheckErrorOf(package.read_at("a.bin", 6, std::span<std::byte>(buffer, 3)), AssetError::InvalidData,
                         "idasset.catalog.package.read_at_out_of_range",
                         "偏移 6 读 3 字节超过条目长度 8 → InvalidData（不部分读取）");
            CheckErrorOf(package.read_at("a.bin", ~static_cast<std::uint64_t>(0), std::span<std::byte>(buffer, 2)),
                         AssetError::InvalidData,
                         "idasset.catalog.package.read_at_overflow", "offset + size 溢出 → InvalidData");
            CheckErrorOf(package.read_at("missing.bin", 0, std::span<std::byte>(buffer, 1)), AssetError::IoError,
                         "idasset.catalog.package.read_at_missing_entry", "不存在的条目 → IoError");
            CheckErrorOf(package.open_source("missing.bin"), AssetError::IoError,
                         "idasset.catalog.package.open_source_missing", "不存在的条目打开范围源 → IoError");

            Check(static_cast<bool>(package.verify("a.bin")), "idasset.catalog.package.verify_ok",
                  "verify 顺序读完整条目并核对 CRC-32 通过");
            Check(static_cast<bool>(package.verify("b/c.txt", 3)), "idasset.catalog.package.verify_chunked",
                  "chunk_bytes=3 的分块校验同样通过（不分配与条目等大的缓冲）");

            // 范围源生命周期：包关闭后已打开的范围仍可读完
            auto opened_source = package.open_source("a.bin");
            Check(static_cast<bool>(opened_source), "idasset.catalog.package.open_source_ok",
                  "open_source 返回只读范围源");
            if (opened_source)
            {
                AssetSource source = std::move(opened_source).value();
                Check(source.is_open() && source.size() == payload_a.size(),
                      "idasset.catalog.package.source_size", "范围源大小等于条目存储字节数");
                package.close();
                Check(!package.is_open(), "idasset.catalog.package.closed_after_source",
                      "包快照可关闭，范围源仍持有快照引用");
                std::byte tail[4] = {};
                const auto tail_read = source.read_at(4, std::span<std::byte>(tail, 4));
                Check(static_cast<bool>(tail_read) && tail_read.value() == 4
                          && std::to_integer<unsigned>(tail[0]) == static_cast<unsigned>('E')
                          && std::to_integer<unsigned>(tail[3]) == static_cast<unsigned>('H'),
                      "idasset.catalog.package.source_reads_after_package_close",
                      "包关闭后范围源仍能读出 [4,8) == \"EFGH\"（最后一个范围关闭才释放快照）");
                CheckErrorOf(source.read_at(7, std::span<std::byte>(tail, 3)), AssetError::InvalidData,
                             "idasset.catalog.package.source_out_of_range", "范围源越界读取 → InvalidData");
                source.close();
                Check(!source.is_open(), "idasset.catalog.package.source_closed", "范围源 close() 后可查询状态");
                CheckErrorOf(source.read_at(0, std::span<std::byte>(tail, 1)), AssetError::InvalidData,
                             "idasset.catalog.package.source_read_after_close",
                             "关闭后的范围源 read_at → InvalidData");
            }
            else
            {
                package.close();
            }
        }

        // 写出反例
        {
            const AssetPackageWriteEntry duplicate[2] = { entries[0], entries[0] };
            CheckErrorOf(ID::Asset::write_package_file(dir + "/dup.idpak",
                             std::span<const AssetPackageWriteEntry>(duplicate, 2)),
                         AssetError::InvalidData,
                         "idasset.catalog.package.write_duplicate_path", "同一路径出现两次 → InvalidData");
        }
        {
            AssetPackageWriteEntry bad_path = entries[0];
            copy_text(bad_path.path, sizeof(bad_path.path), "../escape.bin");
            CheckErrorOf(ID::Asset::write_package_file(dir + "/badpath.idpak",
                             std::span<const AssetPackageWriteEntry>(&bad_path, 1)),
                         AssetError::InvalidData,
                         "idasset.catalog.package.write_invalid_path", "非规范相对路径 → InvalidData");
        }
        {
            AssetPackageWriteEntry bad_alignment = entries[0];
            bad_alignment.alignment = 3;
            CheckErrorOf(ID::Asset::write_package_file(dir + "/badalign.idpak",
                             std::span<const AssetPackageWriteEntry>(&bad_alignment, 1)),
                         AssetError::InvalidData,
                         "idasset.catalog.package.write_invalid_alignment", "对齐值 3 不是二次幂 → InvalidData");
        }
        CheckErrorOf(ID::Asset::write_package_file(dir + "/empty.idpak", std::span<const AssetPackageWriteEntry>()),
                     AssetError::InvalidData,
                     "idasset.catalog.package.write_empty_entries", "空条目列表 → InvalidData");

        // 打开反例与数据区损坏：open_file 只看索引 CRC，verify 才校验条目字节
        CheckErrorOf(AssetPackage::open_file(package_path, 16), AssetError::OutOfBudget,
                     "idasset.catalog.package.open_max_bytes", "max_package_bytes=16 小于文件长度 → OutOfBudget");
        CheckErrorOf(AssetPackage::open_file(dir + "/missing.idpak", 1u << 20), AssetError::IoError,
                     "idasset.catalog.package.open_missing_file", "包文件不存在 → IoError");
        const std::string good_bytes = read_binary_file(package_path);
        if (!good_bytes.empty())
        {
            std::size_t data_offset = 0;
            auto probe = AssetPackage::open_file(package_path, 1u << 20);
            if (probe)
            {
                const AssetPackageEntry* entry = probe.value().find("a.bin");
                if (entry != nullptr)
                {
                    data_offset = static_cast<std::size_t>(entry->data_offset);
                }
                probe.value().close();
            }
            std::string corrupted = good_bytes;
            if (data_offset + 8 <= corrupted.size())
            {
                corrupted[data_offset + 3] = static_cast<char>(corrupted[data_offset + 3] ^ 0x33);
                const std::string corrupted_path = dir + "/corrupted.idpak";
                const bool corrupted_written = write_binary_file(corrupted_path, corrupted.data(), corrupted.size());
                auto corrupted_package = AssetPackage::open_file(corrupted_path, 1u << 20);
                Check(corrupted_written && static_cast<bool>(corrupted_package),
                      "idasset.catalog.package.corrupt_open_ok",
                      "只翻转数据区字节时 open_file 仍成功（打开只核对索引区 CRC，不预读全部条目）");
                if (corrupted_package)
                {
                    CheckErrorOf(corrupted_package.value().verify("a.bin"), AssetError::InvalidData,
                                 "idasset.catalog.package.corrupt_verify_detects",
                                 "数据区损坏后 verify 核对条目 CRC 失败 → InvalidData");
                    Check(static_cast<bool>(corrupted_package.value().verify("b/c.txt")),
                          "idasset.catalog.package.corrupt_other_entry_ok",
                          "其它未损坏条目的 verify 仍通过（按条目区间校验）");
                    std::byte raw_byte[1] = {};
                    Check(static_cast<bool>(corrupted_package.value().read_at("a.bin", 3,
                              std::span<std::byte>(raw_byte, 1))),
                          "idasset.catalog.package.corrupt_read_at_no_crc",
                          "read_at 不校验 CRC（只读区间），损坏检测由 verify 负责");
                    corrupted_package.value().close();
                }
            }
            const std::string truncated = good_bytes.substr(0, good_bytes.size() / 2);
            const std::string truncated_path = dir + "/truncated.idpak";
            (void)write_binary_file(truncated_path, truncated.data(), truncated.size());
            CheckErrorOf(AssetPackage::open_file(truncated_path, 1u << 20), AssetError::InvalidData,
                         "idasset.catalog.package.open_truncated",
                         "截断到一半长度的包（索引/数据区越出文件）→ InvalidData");
        }
    }

    // ---- 跨进程目录回读：子进程入口与父进程启动 ----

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

    // 子进程：全新进程只挂载导出目录，按根 ID 读回根与其硬依赖（不依赖上次进程的任何缓存）
    int run_catalog_readback_child() noexcept
    {
        const std::string export_dir = TempPath(kCrossProcessExportDir);
        auto opened = AssetCatalog::open_file(export_dir + "/catalog.json");
        std::string open_detail;
        if (!opened)
        {
            open_detail = IdAssetTest::with_last_error("open_file(catalog.json) 失败");
        }
        child_check(static_cast<bool>(opened), "catalog_child.open_catalog", open_detail);
        if (!opened)
        {
            return finish_child("catalog_readback");
        }
        AssetCatalog catalog = std::move(opened).value();
        const CatalogEntry* root_entry = catalog.find(kIdRootA);
        child_check(catalog.entry_count() == 2 && root_entry != nullptr && !root_entry->is_tombstone,
                    "catalog_child.find_root");
        if (root_entry == nullptr)
        {
            return finish_child("catalog_readback");
        }
        const std::string root_path(root_entry->relative_path);
        child_check(root_entry->type_key == "id.blob" && root_entry->format_key == "idas.v1"
                        && root_entry->layout_key == "default" && root_entry->revision == 1
                        && root_entry->dependencies.size() == 1 && root_entry->dependencies[0].is_hard
                        && root_entry->dependencies[0].asset_id == kIdSoftC
                        && root_entry->dependencies[0].type_key == "id.text",
                    "catalog_child.root_entry_fields");
        const CatalogEntry* dependency_entry = catalog.find(kIdSoftC);
        child_check(dependency_entry != nullptr && !dependency_entry->is_tombstone
                        && dependency_entry->type_key == "id.text",
                    "catalog_child.find_hard_dependency");
        if (dependency_entry == nullptr)
        {
            return finish_child("catalog_readback");
        }
        const std::string dependency_path(dependency_entry->relative_path);

        AssetId closure_ids[4] = {};
        const AssetId roots[1] = { kIdRootA };
        const auto closure = catalog.hard_closure(std::span<const AssetId>(roots, 1),
            std::span<AssetId>(closure_ids, 4));
        child_check(static_cast<bool>(closure) && closure.value() == 2 && closure_ids[0] == kIdRootA
                        && closure_ids[1] == kIdSoftC,
                    "catalog_child.hard_closure");

        if (!ID::Asset::init())
        {
            child_check(false, "catalog_child.init", IdAssetTest::with_last_error("init() 返回 false"));
            return finish_child("catalog_readback");
        }
        AssetManager& assets = AssetManager::instance();
        auto mounted = assets.mount(export_dir);
        std::string mount_detail;
        if (!mounted)
        {
            mount_detail = IdAssetTest::with_last_error("mount(export_dir) 失败");
        }
        child_check(static_cast<bool>(mounted), "catalog_child.mount", mount_detail);

        bool root_ok = false;
        auto loaded_root = assets.load<Blob>(root_path);
        std::string root_detail;
        if (loaded_root)
        {
            AssetLease<Blob> lease = std::move(loaded_root).value();
            const std::span<const std::byte> bytes = lease.view().bytes;
            root_ok = bytes.size() == std::strlen(kCrossRootContent)
                && std::memcmp(bytes.data(), kCrossRootContent, bytes.size()) == 0;
            lease.reset();
        }
        else
        {
            root_detail = IdAssetTest::with_last_error("load<Blob>(root) 失败");
        }
        child_check(root_ok, "catalog_child.load_root_blob_matches", root_detail);

        bool dependency_ok = false;
        auto loaded_dependency = assets.load<Text>(dependency_path);
        std::string dependency_detail;
        if (loaded_dependency)
        {
            AssetLease<Text> lease = std::move(loaded_dependency).value();
            dependency_ok = lease.view().text == std::string_view(kCrossDependencyContent);
            lease.reset();
        }
        else
        {
            dependency_detail = IdAssetTest::with_last_error("load<Text>(dependency) 失败");
        }
        child_check(dependency_ok, "catalog_child.load_dependency_text_matches", dependency_detail);

        (void)ID::Asset::shutdown();
        return finish_child("catalog_readback");
    }

#if defined(_WIN32)
    struct ChildOutcome
    {
        bool            spawned     = false;
        bool            timed_out   = false;
        unsigned long   exit_code   = 0;
    };

    ChildOutcome run_catalog_child_process(const std::string& capture_path) noexcept
    {
        ChildOutcome outcome;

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

        std::string command_line = std::string("\"") + exe_path + "\" \"--idasset-catalog-child=catalog_readback\"";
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

    void CaseCrossProcessCatalogReadback() noexcept
    {
        const std::string export_dir = TempPath(kCrossProcessExportDir);
        const std::string source_dir = TempPath(kCrossProcessSourceDir);
        const bool dirs_ok = ensure_directory(export_dir) && ensure_directory(source_dir);
        const bool seeds_ok =
            write_binary_file(source_dir + "/seed.bin", kCrossRootContent, std::strlen(kCrossRootContent))
            && write_binary_file(source_dir + "/seed.txt", kCrossDependencyContent,
                                 std::strlen(kCrossDependencyContent));
        Check(dirs_ok && seeds_ok, "idasset.catalog.cross.fixtures_written",
              "前置：创建导出/源目录并写入种子文件");

        if (begin_or_skip("idasset.catalog.cross.session"))
        {
            AssetManager& assets = AssetManager::instance();
            const auto mounted_seed = assets.mount(source_dir);
            Check(static_cast<bool>(mounted_seed), "idasset.catalog.cross.mount_ok",
                  mounted_seed ? std::string("挂载种子源目录成功")
                               : IdAssetTest::with_last_error("挂载种子源目录失败"));

            bool root_saved = false;
            auto loaded_root = assets.load<Blob>("seed.bin");
            if (loaded_root)
            {
                AssetLease<Blob> lease = std::move(loaded_root).value();
                const SaveOptions options{ .asset_id = kIdRootA, .revision = 1 };
                root_saved = static_cast<bool>(
                    assets.save_to_file(lease.handle(), export_dir + "/root.idasset", options));
                lease.reset();
            }
            std::string root_export_detail = "根 Blob 以默认 IDAS 格式导出到导出目录";
            if (!root_saved)
            {
                root_export_detail = IdAssetTest::with_last_error(
                    loaded_root ? "save_to_file(root.idasset) 失败" : "load<Blob>(seed.bin) 失败");
            }
            Check(root_saved, "idasset.catalog.cross.root_exported", root_export_detail);

            bool dependency_saved = false;
            auto loaded_dependency = assets.load<Text>("seed.txt");
            if (loaded_dependency)
            {
                AssetLease<Text> lease = std::move(loaded_dependency).value();
                const SaveOptions options{ .asset_id = kIdSoftC, .revision = 1 };
                dependency_saved = static_cast<bool>(
                    assets.save_to_file(lease.handle(), export_dir + "/dep.idasset", options));
                lease.reset();
            }
            std::string dependency_export_detail = "硬依赖 Text 以默认 IDAS 格式导出到导出目录";
            if (!dependency_saved)
            {
                dependency_export_detail = IdAssetTest::with_last_error(
                    loaded_dependency ? "save_to_file(dep.idasset) 失败" : "load<Text>(seed.txt) 失败");
            }
            Check(dependency_saved, "idasset.catalog.cross.dependency_exported", dependency_export_detail);
            end_session_checked("idasset.catalog.cross.session_end");
        }

        CatalogRecord root = make_record(kIdRootA, "id.blob", "idas.v1", "default", "", "root.idasset", 1);
        add_dependency(root, kIdSoftC, "id.text", true);
        const CatalogRecord dependency = make_record(kIdSoftC, "id.text", "idas.v1", "default", "",
                                                     "dep.idasset", 1);
        const CatalogRecord records[] = { root, dependency };
        const bool published = static_cast<bool>(
            ID::Asset::write_catalog_file(export_dir, std::span<const CatalogRecord>(records, 2)));
        Check(published, "idasset.catalog.cross.catalog_published",
              published ? std::string("导出目录发布 catalog.json（最后提交点）")
                        : IdAssetTest::with_last_error("write_catalog_file 失败"));

        auto opened = AssetCatalog::open_file(export_dir + "/catalog.json");
        const bool parent_readback_ok = static_cast<bool>(opened) && opened.value().entry_count() == 2;
        Check(parent_readback_ok, "idasset.catalog.cross.parent_readback_ok",
              parent_readback_ok ? std::string("父进程先确认导出的目录可读（子进程的前置）")
                                 : IdAssetTest::with_last_error("open_file(catalog.json) 或条目数失败"));
        if (opened)
        {
            opened.value().close();
        }

#if defined(_WIN32)
        const std::string capture_path = TempPath("idasset/catalog/cross/child-capture.log");
        std::error_code remove_error;
        std::filesystem::remove(capture_path, remove_error);
        const ChildOutcome outcome = run_catalog_child_process(capture_path);
        Check(outcome.spawned && !outcome.timed_out, "idasset.catalog.cross.child_isolated_process",
              "跨进程回读在独立子进程中执行并正常退出");
        Check(outcome.spawned && !outcome.timed_out && outcome.exit_code == 0,
              "idasset.catalog.cross.child_exit_zero", "子进程退出码为 0（子进程内全部断言通过）");
        const std::string capture = read_binary_file(capture_path);
        Check(capture.find("RESULT catalog_readback pass=") != std::string::npos
                  && capture.find("fail=0") != std::string::npos,
              "idasset.catalog.cross.child_capture_fail_zero",
              "子进程捕获文件含 RESULT 行且 fail=0（判定依据为退出码 + 实际落盘内容）");
#else
        Uncovered("idasset.catalog.cross_process_readback",
                  "非 Windows 平台没有子进程隔离实现（framework.md §9），跨进程目录回读未取证");
#endif
    }
} // namespace

namespace ID::Bench
{
    void IdAssetCatalogCorrectnessTest() noexcept
    {
        ReportLine("config (IDAsset catalog): 被测对象 = IDPlugin/IDAsset 存储层公开面"
                   "（AssetCatalog 目录/覆盖层/tombstone/硬依赖闭包与环；AssetPackage 资源包区间读取与校验）；"
                   "夹具与导出产物全部在构建临时目录内运行时生成");
        ReportLine("config (IDAsset catalog): 覆盖 = ID 文本往返 + 目录确定性序列化与字段/顺序/重复反例 + 原子发布与失败保留"
                   " + open_file/parse 正反例 + 覆盖层与旧快照不可变 + 闭包顺序/缺失/成环/环路径截断"
                   " + 包写出/区间读取/范围源生命周期/分块 CRC 与数据区损坏 + 跨进程目录回读（Windows 子进程隔离）"
                   " + 集合与流送聚合（导出/复开/包与流送，含包 catalog 条目 CRC 篡改反例与跨进程复开子进程）");
        ReportLine("config (IDAsset catalog): 未实现能力（语言/平台回退、补丁覆盖、目录预解析缓存）不设用例、"
                   "不记 Skip/Uncovered；非 Windows 平台的子进程隔离按环境不适用登记");

        CaseAssetIdHex();
        CaseCatalogSerializeAndWrite();
        CaseCatalogParseNegatives();
        CaseCatalogOverlayAndSnapshots();
        CaseCatalogClosureAndCycles();
        CasePackageRanges();
        CaseCrossProcessCatalogReadback();

        // 集合与流送聚合入口（导出/复开、包等价、流送与 PackedMesh；子进程 collection_reopen_closure
        // 已由 RunIdAssetCatalogChildCase 转发到 RunIdAssetCollectionChildCase）
        IdAssetCollectionCorrectnessTest();
    }

    int RunIdAssetCatalogChildCase(const char* case_name) noexcept
    {
        if (case_name == nullptr)
        {
            return 2;
        }
        if (std::strcmp(case_name, "catalog_readback") == 0)
        {
            return run_catalog_readback_child();
        }
        // 集合与流送的子进程入口（如 collection_reopen_closure）由本入口统一转发；未知用例名由被调用方
        // 打印 UNKNOWN_CASE 并返回 2（不进入会话、不写官方报告）
        return RunIdAssetCollectionChildCase(case_name);
    }
} // namespace ID::Bench
