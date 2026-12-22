#include "benchmark_idasset.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "IDAsset.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"
#include "IDAsset/Storage/AssetFormat.hpp"
#include "IDAsset/Types/Blob.hpp"
#include "IDAsset/Types/Text.hpp"
#include "benchmark_support.hpp"
#include "idasset/idasset_test_support.hpp"

/**
 *  IDAsset P1 正确性用例（存储与消费者自定义）：
 *  - IDAS v1 黄金字节（固定 AssetId/revision/variant/依赖/payload 逐字节比对）、公开 CRC-32 标准向量、
 *    头/块表/CRC/截断/版本/保留位/未知必需块/类型与布局错配的损坏反例；
 *  - 运行时注册路径：game.weapon 的类型/布局/codec 校验反例与自定义完整文件读写（不走 IDAS 包装）、
 *    错布局、显式格式冲突、失败保存保留旧文件；
 *  - 静态策略路径：自定义类型 + 自定义 AssetTraits、probe 选路、缓存命中与不同策略不串缓存、
 *    对齐负例、kIsFullFile=false 拒绝、静态策略句柄 reload 返回 UnknownFormat；
 *  - 外部 owner + destroy：成功/校验失败/预算失败/错误对齐的释放次数与 owner 线程、set_payload 对齐检查。
 *
 *  纪律：只经公开接口断言，不读私有状态、不伪造 raw 句柄；夹具均在构建注入的临时目录运行时生成；
 *  失败由 Check 收集，不终止进程。
 */

namespace
{
    namespace IdAssetTest = ID::Bench::IdAssetTest;

    using ID::Asset::AssetError;
    using ID::Asset::AssetId;
    using ID::Asset::AssetLease;
    using ID::Asset::AssetManager;
    using ID::Asset::ImportContext;
    using ID::Asset::AssetBuilder;
    using ID::Asset::AssetWriter;
    using ID::Asset::AssetTraits;
    using ID::Asset::CodecDesc;
    using ID::Asset::LayoutDesc;
    using ID::Asset::LoadOptions;
    using ID::Asset::PayloadView;
    using ID::Asset::ProbeResult;
    using ID::Asset::SaveOptions;
    using ID::Asset::SelectOptions;
    using ID::Asset::SerializeContext;
    using ID::Asset::TypeDesc;
    using ID::Bench::Check;
    using ID::Bench::ReportLine;
    using ID::Bench::Skip;
    using ID::Bench::TempPath;

    constexpr const char* kRedirectUnavailable =
        "环境不适用：StdoutRedirect 无法建立（非 Windows 平台未实现），生命周期入口的 IDLog 终端日志无法与报告输出分离";

    std::thread::id g_owner_thread = std::this_thread::get_id();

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

    bool write_text_file(const std::string& path, const std::string& text) noexcept
    {
        return write_binary_file(path, text.data(), text.size());
    }

    std::string read_file_bytes(const std::string& path)
    {
        std::ifstream stream(path, std::ios::binary);
        if (!stream.is_open())
        {
            return {};
        }
        std::string bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        return bytes;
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

    struct SavedBytes
    {
        bool        ok      = false;
        std::string bytes{};
    };

    bool save_to_memory_checked(AssetManager& assets, ID::Asset::AssetHandle handle, const SaveOptions& options,
                                SavedBytes& out) noexcept
    {
        out = SavedBytes{};
        const auto size = assets.save_size(handle, options);
        if (!size)
        {
            return false;
        }
        std::vector<std::byte> buffer(size.value());
        const auto written = assets.save_to_memory(handle,
            std::span<std::byte>(buffer.data(), buffer.size()), options);
        if (!written)
        {
            return false;
        }
        out.bytes.assign(reinterpret_cast<const char*>(buffer.data()), buffer.size());
        out.ok = true;
        return true;
    }

    // ---- 小端与 CRC 辅助（测试侧独立实现，不复用被测库） ----

    void append_u16_le(std::string& out, std::uint16_t value)
    {
        out.push_back(static_cast<char>(value & 0xFFu));
        out.push_back(static_cast<char>((value >> 8) & 0xFFu));
    }

    void append_u32_le(std::string& out, std::uint32_t value)
    {
        for (std::size_t index = 0; index < 4; ++index)
        {
            out.push_back(static_cast<char>((value >> (index * 8u)) & 0xFFu));
        }
    }

    void append_u64_le(std::string& out, std::uint64_t value)
    {
        for (std::size_t index = 0; index < 8; ++index)
        {
            out.push_back(static_cast<char>((value >> (index * 8u)) & 0xFFu));
        }
    }

    void set_u16_le(std::string& bytes, std::size_t offset, std::uint16_t value)
    {
        if (offset + 2 > bytes.size())
        {
            return;
        }
        bytes[offset] = static_cast<char>(value & 0xFFu);
        bytes[offset + 1] = static_cast<char>((value >> 8) & 0xFFu);
    }

    void set_u32_le(std::string& bytes, std::size_t offset, std::uint32_t value)
    {
        if (offset + 4 > bytes.size())
        {
            return;
        }
        for (std::size_t index = 0; index < 4; ++index)
        {
            bytes[offset + index] = static_cast<char>((value >> (index * 8u)) & 0xFFu);
        }
    }

    void set_u64_le(std::string& bytes, std::size_t offset, std::uint64_t value)
    {
        if (offset + 8 > bytes.size())
        {
            return;
        }
        for (std::size_t index = 0; index < 8; ++index)
        {
            bytes[offset + index] = static_cast<char>((value >> (index * 8u)) & 0xFFu);
        }
    }

    std::uint32_t crc32_ieee(const void* data, std::size_t size) noexcept
    {
        const auto* bytes = static_cast<const unsigned char*>(data);
        std::uint32_t crc = 0xFFFFFFFFu;
        for (std::size_t index = 0; index < size; ++index)
        {
            crc ^= bytes[index];
            for (int bit = 0; bit < 8; ++bit)
            {
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
            }
        }
        return crc ^ 0xFFFFFFFFu;
    }

    std::size_t align_up(std::size_t value, std::size_t alignment)
    {
        return (value + alignment - 1u) & ~(alignment - 1u);
    }

    std::string make_meta_json(std::string_view type_key, std::string_view format_key,
                               std::string_view layout_key, std::string_view variant, std::uint32_t revision,
                               std::string_view dependencies_json)
    {
        std::string out;
        out += "{\"type\":\"";
        out.append(type_key.data(), type_key.size());
        out += "\",\"format\":\"";
        out.append(format_key.data(), format_key.size());
        out += "\",\"layout\":\"";
        out.append(layout_key.data(), layout_key.size());
        out += "\",\"variant\":\"";
        out.append(variant.data(), variant.size());
        out += "\",\"revision\":";
        out += std::to_string(revision);
        out += ",\"dependencies\":";
        out.append(dependencies_json.data(), dependencies_json.size());
        out += "}";
        return out;
    }

    std::string make_desc_json(std::string_view type_key, std::string_view format_key,
                               std::string_view layout_key, std::uint32_t schema_version, std::uint64_t bytes)
    {
        std::string out;
        out += "{\"type\":\"";
        out.append(type_key.data(), type_key.size());
        out += "\",\"format\":\"";
        out.append(format_key.data(), format_key.size());
        out += "\",\"layout\":\"";
        out.append(layout_key.data(), layout_key.size());
        out += "\",\"schema\":";
        out += std::to_string(schema_version);
        out += ",\"bytes\":";
        out += std::to_string(bytes);
        out += "}";
        return out;
    }

    void append_chunk_entry(std::string& table, std::uint32_t kind, std::uint16_t flags,
                            std::uint64_t offset, std::uint64_t size, std::uint32_t checksum,
                            std::uint16_t compression = 0, std::uint32_t alignment = 16,
                            std::uint32_t ordinal = 0, std::uint32_t reserved = 0)
    {
        append_u32_le(table, kind);
        append_u16_le(table, flags);
        append_u16_le(table, compression);
        append_u64_le(table, offset);
        append_u64_le(table, size);
        append_u64_le(table, size);
        append_u32_le(table, alignment);
        append_u32_le(table, ordinal);
        append_u32_le(table, checksum);
        append_u32_le(table, reserved);
    }

    std::string build_idas_from_parts(const std::string& meta_json, const std::string& desc_json,
                                      std::uint32_t schema_version, const AssetId& asset_id,
                                      const std::string& payload)
    {
        const std::size_t header_bytes = 64;
        const std::size_t table_bytes = 3 * 48;
        const std::size_t meta_offset = align_up(header_bytes + table_bytes, 16);
        const std::size_t desc_offset = align_up(meta_offset + meta_json.size(), 16);
        const std::size_t data_offset = align_up(desc_offset + desc_json.size(), 16);
        const std::size_t total = data_offset + payload.size();

        std::string file(static_cast<std::size_t>(total), '\0');
        file[0] = 'I';
        file[1] = 'D';
        file[2] = 'A';
        file[3] = 'S';
        set_u16_le(file, 4, 1);
        set_u16_le(file, 6, static_cast<std::uint16_t>(header_bytes));
        set_u32_le(file, 8, 0);
        set_u32_le(file, 12, schema_version);
        for (std::size_t index = 0; index < ID::Asset::kAssetIdBytes; ++index)
        {
            file[16 + index] = static_cast<char>(asset_id.bytes[index]);
        }
        set_u64_le(file, 32, total);
        set_u64_le(file, 40, header_bytes);
        set_u32_le(file, 48, 3);
        set_u32_le(file, 52, 0);
        set_u64_le(file, 56, 0);

        std::string table;
        append_chunk_entry(table, ID::Asset::kChunkKindMeta, ID::Asset::kIdasChunkFlagRequired,
            meta_offset, meta_json.size(), crc32_ieee(meta_json.data(), meta_json.size()));
        append_chunk_entry(table, ID::Asset::kChunkKindDesc, ID::Asset::kIdasChunkFlagRequired,
            desc_offset, desc_json.size(), crc32_ieee(desc_json.data(), desc_json.size()));
        const std::uint32_t payload_crc = payload.empty()
            ? 0u : crc32_ieee(payload.data(), payload.size());
        append_chunk_entry(table, ID::Asset::kChunkKindData, ID::Asset::kIdasChunkFlagRequired,
            data_offset, payload.size(), payload_crc);
        std::memcpy(file.data() + header_bytes, table.data(), table.size());
        if (!meta_json.empty())
        {
            std::memcpy(file.data() + meta_offset, meta_json.data(), meta_json.size());
        }
        if (!desc_json.empty())
        {
            std::memcpy(file.data() + desc_offset, desc_json.data(), desc_json.size());
        }
        if (!payload.empty())
        {
            std::memcpy(file.data() + data_offset, payload.data(), payload.size());
        }
        return file;
    }

    // ---- 自定义静态策略类型与策略 ----

    struct PolicyState
    {
        std::atomic<int>        parse_count             { 0 };
        std::atomic<int>        validate_count          { 0 };
        std::atomic<int>        serialize_count         { 0 };
        std::atomic<bool>       parse_on_owner          { false };
        std::atomic<bool>       validate_on_owner       { false };
        std::atomic<bool>       serialize_on_owner      { false };
        std::atomic<bool>       parse_saw_file_context  { false };
        std::atomic<bool>       parse_saw_memory_context{ false };
        std::atomic<bool>       parse_saw_alt           { false };
        std::atomic<bool>       serialize_saw_revision  { false };
        std::atomic<bool>       fail_validate           { false };
        bool                    alt_mode                = false;
        std::size_t             request_alignment       = 0;

        void reset() noexcept
        {
            parse_count.store(0);
            validate_count.store(0);
            serialize_count.store(0);
            parse_on_owner.store(false);
            validate_on_owner.store(false);
            serialize_on_owner.store(false);
            parse_saw_file_context.store(false);
            parse_saw_memory_context.store(false);
            parse_saw_alt.store(false);
            serialize_saw_revision.store(false);
            fail_validate.store(false);
            alt_mode = false;
            request_alignment = 0;
        }
    };

    PolicyState g_policy_state;
} // namespace

namespace ID::Bench
{
    struct P1WeaponDataTag
    {
    };

    struct P1WeaponView
    {
        std::span<const std::byte> bytes{};
    };
} // namespace ID::Bench

namespace ID::Asset
{
    template <>
    struct AssetTraits<ID::Bench::P1WeaponDataTag>
    {
        AssetTraits() = delete;

        static inline constexpr AssetType      kType        = static_cast<AssetType>(0x8F0);
        static inline constexpr std::uint16_t  kLayoutIndex = 0;
        static inline constexpr std::uint32_t  kViewVersion = 1;

        using View = ID::Bench::P1WeaponView;

        static constexpr View make_view(const void* data, std::size_t size) noexcept
        {
            return View{ std::span<const std::byte>(static_cast<const std::byte*>(data), size) };
        }
    };
} // namespace ID::Asset

namespace ID::Bench::P1
{
    struct WeaponTextPolicy
    {
        static inline constexpr std::string_view    kTypeKey          = "game.weapon.static";
        static inline constexpr std::string_view    kLayoutKey        = "default";
        static inline constexpr std::string_view    kFormatKey        = "weapon.text.v1";
        static inline constexpr std::string_view    kCodecId          = "bench.weapon.text";
        static inline constexpr std::string_view    kExtension        = "weapon";
        static inline constexpr std::uint32_t       kCodecVersion     = 1;
        static inline constexpr std::uint32_t       kSchemaVersion    = 2;
        static inline constexpr std::size_t         kPayloadAlignment = 16;
        static inline constexpr bool                kIsFullFile       = true;

        static ProbeResult probe(ID::Asset::ByteView prefix) noexcept
        {
            return (!prefix.data || prefix.size == 0) ? ProbeResult::NoMatch
                : ((prefix.data[0] == std::byte{ 'w' } || prefix.data[0] == std::byte{ 'W' })
                       ? ProbeResult::Match
                       : ProbeResult::NoMatch);
        }

        static AssetError parse(const ImportContext& context, AssetBuilder& builder) noexcept
        {
            g_policy_state.parse_count.fetch_add(1, std::memory_order_relaxed);
            if (std::this_thread::get_id() == g_owner_thread)
            {
                g_policy_state.parse_on_owner.store(true, std::memory_order_relaxed);
            }
            if (context.type_key == kTypeKey && context.layout_key == kLayoutKey
                && context.format_key == kFormatKey && context.codec_id == kCodecId
                && context.codec_version == kCodecVersion && context.schema_version == kSchemaVersion)
            {
                if (context.is_memory)
                {
                    g_policy_state.parse_saw_memory_context.store(true, std::memory_order_relaxed);
                }
                else
                {
                    g_policy_state.parse_saw_file_context
                        = (context.source_path == "weapons/sword.weapon");
                }
            }
            return builder.set_payload(context.input.data, context.input.size,
                g_policy_state.request_alignment);
        }

        static AssetError validate(PayloadView payload) noexcept
        {
            g_policy_state.validate_count.fetch_add(1, std::memory_order_relaxed);
            if (std::this_thread::get_id() == g_owner_thread)
            {
                g_policy_state.validate_on_owner.store(true, std::memory_order_relaxed);
            }
            if (g_policy_state.fail_validate.load(std::memory_order_relaxed))
            {
                return AssetError::InvalidData;
            }
            return (payload.data == nullptr && payload.size != 0) ? AssetError::InvalidData
                                                                   : AssetError::None;
        }

        static AssetError serialize(const SerializeContext& context, PayloadView payload,
                                    AssetWriter& writer) noexcept
        {
            g_policy_state.serialize_count.fetch_add(1, std::memory_order_relaxed);
            if (std::this_thread::get_id() == g_owner_thread)
            {
                g_policy_state.serialize_on_owner.store(true, std::memory_order_relaxed);
            }
            if (context.type_key != kTypeKey || context.layout_key != kLayoutKey
                || context.format_key != kFormatKey || context.codec_id != kCodecId)
            {
                return AssetError::InvalidData;
            }
            g_policy_state.serialize_saw_revision.store(context.revision == 4u,
                std::memory_order_relaxed);
            const char prefix[4] = { 'W', 'P', 'N', 'T' };
            if (writer.write(prefix, 4) != AssetError::None)
            {
                return AssetError::OutOfBudget;
            }
            const std::uint32_t revision = context.revision;
            char revision_bytes[4] = {
                static_cast<char>(revision & 0xFFu),
                static_cast<char>((revision >> 8) & 0xFFu),
                static_cast<char>((revision >> 16) & 0xFFu),
                static_cast<char>((revision >> 24) & 0xFFu),
            };
            if (writer.write(revision_bytes, 4) != AssetError::None)
            {
                return AssetError::OutOfBudget;
            }
            return writer.write(payload.data, payload.size);
        }
    };

    struct WeaponAltPolicy
    {
        static inline constexpr std::string_view    kTypeKey          = "game.weapon.static";
        static inline constexpr std::string_view    kLayoutKey        = "default";
        static inline constexpr std::string_view    kFormatKey        = "weapon.alt.v1";
        static inline constexpr std::string_view    kCodecId          = "bench.weapon.alt";
        static inline constexpr std::string_view    kExtension        = "weapon";
        static inline constexpr std::uint32_t       kCodecVersion     = 3;
        static inline constexpr std::uint32_t       kSchemaVersion    = 2;
        static inline constexpr std::size_t         kPayloadAlignment = 16;
        static inline constexpr bool                kIsFullFile       = true;

        static ProbeResult probe(ID::Asset::ByteView prefix) noexcept
        {
            return (!prefix.data || prefix.size == 0) ? ProbeResult::NoMatch
                : ((prefix.data[0] == std::byte{ 'w' } || prefix.data[0] == std::byte{ 'W' })
                       ? ProbeResult::Match
                       : ProbeResult::NoMatch);
        }

        static AssetError parse(const ImportContext& context, AssetBuilder& builder) noexcept
        {
            g_policy_state.parse_count.fetch_add(1, std::memory_order_relaxed);
            g_policy_state.parse_saw_alt.store(true, std::memory_order_relaxed);
            if (context.format_key != kFormatKey || context.codec_id != kCodecId)
            {
                return AssetError::InvalidData;
            }
            char buffer[512] = {};
            if (context.input.size + 4 > sizeof(buffer))
            {
                return AssetError::OutOfBudget;
            }
            const char prefix[4] = { 'A', 'L', 'T', '|' };
            std::memcpy(buffer, prefix, 4);
            if (context.input.size > 0)
            {
                std::memcpy(buffer + 4, context.input.data, context.input.size);
            }
            return builder.set_payload(buffer, context.input.size + 4, 16);
        }

        static AssetError serialize(const SerializeContext& context, PayloadView payload,
                                    AssetWriter& writer) noexcept
        {
            (void)context;
            return writer.write(payload.data, payload.size);
        }
    };

    struct WeaponBadAlignPolicy
    {
        static inline constexpr std::string_view    kTypeKey          = "game.weapon.static";
        static inline constexpr std::string_view    kLayoutKey        = "default";
        static inline constexpr std::string_view    kFormatKey        = "weapon.bad.v1";
        static inline constexpr std::string_view    kCodecId          = "bench.weapon.bad";
        static inline constexpr std::uint32_t       kCodecVersion     = 1;
        static inline constexpr std::uint32_t       kSchemaVersion    = 1;
        static inline constexpr std::size_t         kPayloadAlignment = 16;
        static inline constexpr bool                kIsFullFile       = true;

        static AssetError parse(const ImportContext& context, AssetBuilder& builder) noexcept
        {
            return builder.set_payload(context.input.data, context.input.size, 4);
        }
    };

    struct WeaponPayloadOnlyPolicy
    {
        static inline constexpr std::string_view    kTypeKey          = "game.weapon.static";
        static inline constexpr std::string_view    kLayoutKey        = "default";
        static inline constexpr std::string_view    kFormatKey        = "weapon.payload.v1";
        static inline constexpr std::string_view    kCodecId          = "bench.weapon.payload";
        static inline constexpr std::uint32_t       kCodecVersion     = 1;
        static inline constexpr std::uint32_t       kSchemaVersion    = 1;
        static inline constexpr std::size_t         kPayloadAlignment = 16;
        static inline constexpr bool                kIsFullFile       = false;

        static AssetError parse(const ImportContext& context, AssetBuilder& builder) noexcept
        {
            return builder.set_payload(context.input.data, context.input.size, 0);
        }
    };
} // namespace ID::Bench::P1

namespace
{
    // ---- 运行时注册回调状态 ----

    struct RuntimeWeaponState
    {
        std::atomic<int>    parse_count             { 0 };
        std::atomic<int>    validate_count          { 0 };
        std::atomic<int>    serialize_count         { 0 };
        std::atomic<bool>   parse_on_owner          { false };
        std::atomic<bool>   validate_on_owner       { false };
        std::atomic<bool>   serialize_on_owner      { false };
        std::atomic<bool>   saw_file_context        { false };
        std::atomic<bool>   saw_memory_context      { false };
        std::atomic<bool>   saw_variant_v1          { false };
        std::atomic<bool>   serialize_saw_context   { false };
        std::atomic<bool>   serialize_saw_revision7 { false };
        bool                fail_validate           = false;
        bool                fail_serialize          = false;
    };

    AssetError runtime_weapon_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
    {
        auto* state = static_cast<RuntimeWeaponState*>(user);
        state->parse_count.fetch_add(1, std::memory_order_relaxed);
        if (std::this_thread::get_id() == g_owner_thread)
        {
            state->parse_on_owner.store(true, std::memory_order_relaxed);
        }
        if (context.type_key != "game.weapon" || context.layout_key != "default"
            || context.format_key != "weapon.bin" || context.codec_id != "bench.weapon.bin"
            || context.codec_version != 2u || context.schema_version != 1u)
        {
            return AssetError::InvalidData;
        }
        if (context.variant == "v1")
        {
            state->saw_variant_v1.store(true, std::memory_order_relaxed);
        }
        if (context.is_memory)
        {
            state->saw_memory_context = context.source_path.empty();
        }
        else
        {
            state->saw_file_context = (context.source_path == "weapons/sword.weapon");
        }
        char buffer[512] = {};
        if (context.input.size + 2 > sizeof(buffer))
        {
            return AssetError::OutOfBudget;
        }
        buffer[0] = 'C';
        buffer[1] = '|';
        if (context.input.size > 0)
        {
            std::memcpy(buffer + 2, context.input.data, context.input.size);
        }
        return builder.set_payload(buffer, context.input.size + 2, 0);
    }

    AssetError runtime_weapon_validate(void* user, PayloadView payload) noexcept
    {
        auto* state = static_cast<RuntimeWeaponState*>(user);
        state->validate_count.fetch_add(1, std::memory_order_relaxed);
        if (std::this_thread::get_id() == g_owner_thread)
        {
            state->validate_on_owner.store(true, std::memory_order_relaxed);
        }
        if (state->fail_validate)
        {
            return AssetError::InvalidData;
        }
        const auto* bytes = static_cast<const std::byte*>(payload.data);
        if (payload.size < 2 || bytes == nullptr || bytes[0] != std::byte{ 'C' }
            || bytes[1] != std::byte{ '|' })
        {
            return AssetError::InvalidData;
        }
        return AssetError::None;
    }

    AssetError runtime_weapon_serialize(void* user, const SerializeContext& context, PayloadView payload,
                                        AssetWriter& writer) noexcept
    {
        auto* state = static_cast<RuntimeWeaponState*>(user);
        state->serialize_count.fetch_add(1, std::memory_order_relaxed);
        if (std::this_thread::get_id() == g_owner_thread)
        {
            state->serialize_on_owner.store(true, std::memory_order_relaxed);
        }
        state->serialize_saw_context = context.type_key == "game.weapon"
            && context.layout_key == "default" && context.format_key == "weapon.bin"
            && context.codec_id == "bench.weapon.bin";
        if (context.revision == 7u)
        {
            state->serialize_saw_revision7.store(true, std::memory_order_relaxed);
        }
        if (state->fail_serialize)
        {
            const char partial[4] = { 'P', 'A', 'R', 'T' };
            (void)writer.write(partial, 4);
            return AssetError::InvalidData;
        }
        const char prefix[4] = { 'W', 'P', 'N', '1' };
        if (writer.write(prefix, 4) != AssetError::None)
        {
            return AssetError::OutOfBudget;
        }
        const std::uint32_t revision = context.revision;
        char revision_bytes[4] = {
            static_cast<char>(revision & 0xFFu),
            static_cast<char>((revision >> 8) & 0xFFu),
            static_cast<char>((revision >> 16) & 0xFFu),
            static_cast<char>((revision >> 24) & 0xFFu),
        };
        if (writer.write(revision_bytes, 4) != AssetError::None)
        {
            return AssetError::OutOfBudget;
        }
        return writer.write(payload.data, payload.size);
    }

    // ---- 外部 owner 与 destroy 状态 ----

    struct AdoptState
    {
        std::atomic<int>    destroy_count       { 0 };
        std::atomic<bool>   destroy_on_owner    { false };
        std::atomic<bool>   destroy_off_owner   { false };
        std::atomic<int>    parse_count         { 0 };
        std::atomic<int>    validate_count      { 0 };
        std::atomic<int>    serialize_count     { 0 };
        std::atomic<bool>   parse_on_owner      { false };
        std::atomic<bool>   validate_on_owner   { false };
        std::atomic<bool>   serialize_on_owner  { false };
        bool                fail_validate       = false;
        bool                misalign_adopt      = false;
        bool                wrong_set_alignment = false;
        std::size_t         payload_size        = 16;

        void reset() noexcept
        {
            destroy_count.store(0);
            destroy_on_owner.store(false);
            destroy_off_owner.store(false);
            parse_count.store(0);
            validate_count.store(0);
            serialize_count.store(0);
            parse_on_owner.store(false);
            validate_on_owner.store(false);
            serialize_on_owner.store(false);
            fail_validate = false;
            misalign_adopt = false;
            wrong_set_alignment = false;
            payload_size = 16;
        }
    };

    struct OwnedPayload
    {
        void*           base        = nullptr;
        const std::byte* data       = nullptr;
        std::size_t     size        = 0;
        AdoptState*     state       = nullptr;
    };

    void adopt_destroy(void* owner) noexcept
    {
        auto* owned = static_cast<OwnedPayload*>(owner);
        if (owned == nullptr)
        {
            return;
        }
        AdoptState* state = owned->state;
        if (state != nullptr)
        {
            state->destroy_count.fetch_add(1, std::memory_order_relaxed);
            if (std::this_thread::get_id() == g_owner_thread)
            {
                state->destroy_on_owner.store(true, std::memory_order_relaxed);
            }
            else
            {
                state->destroy_off_owner.store(true, std::memory_order_relaxed);
            }
        }
        ::operator delete(owned->base, std::align_val_t{ 16 });
        delete owned;
    }

    AssetError adopt_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
    {
        auto* state = static_cast<AdoptState*>(user);
        state->parse_count.fetch_add(1, std::memory_order_relaxed);
        if (std::this_thread::get_id() == g_owner_thread)
        {
            state->parse_on_owner.store(true, std::memory_order_relaxed);
        }
        if (state->wrong_set_alignment)
        {
            return builder.set_payload(context.input.data, context.input.size, 4);
        }
        const std::size_t size = state->payload_size;
        void* raw = ::operator new(size, std::align_val_t{ 16 }, std::nothrow);
        if (raw == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        auto* bytes = static_cast<std::byte*>(raw);
        std::memset(raw, 0, size);
        const std::size_t copy_size = context.input.size < size ? context.input.size : size;
        if (copy_size > 0 && context.input.data != nullptr)
        {
            std::memcpy(bytes, context.input.data, copy_size);
        }
        auto* owned = new (std::nothrow) OwnedPayload{};
        if (owned == nullptr)
        {
            ::operator delete(raw, std::align_val_t{ 16 });
            return AssetError::OutOfBudget;
        }
        owned->base = raw;
        owned->data = bytes;
        owned->size = size;
        owned->state = state;
        const void* adopt_data = state->misalign_adopt ? static_cast<const void*>(bytes + 1)
                                                       : static_cast<const void*>(bytes);
        const AssetError error = builder.adopt_payload(owned, adopt_data, size, 16, &adopt_destroy);
        if (error != AssetError::None)
        {
            ::operator delete(raw, std::align_val_t{ 16 });
            delete owned;
        }
        return error;
    }

    AssetError adopt_validate(void* user, PayloadView payload) noexcept
    {
        auto* state = static_cast<AdoptState*>(user);
        state->validate_count.fetch_add(1, std::memory_order_relaxed);
        if (std::this_thread::get_id() == g_owner_thread)
        {
            state->validate_on_owner.store(true, std::memory_order_relaxed);
        }
        if (state->fail_validate)
        {
            return AssetError::InvalidData;
        }
        return payload.size >= 2 ? AssetError::None : AssetError::InvalidData;
    }

    AssetError adopt_serialize(void* user, const SerializeContext& context, PayloadView payload,
                               AssetWriter& writer) noexcept
    {
        (void)context;
        auto* state = static_cast<AdoptState*>(user);
        state->serialize_count.fetch_add(1, std::memory_order_relaxed);
        if (std::this_thread::get_id() == g_owner_thread)
        {
            state->serialize_on_owner.store(true, std::memory_order_relaxed);
        }
        return writer.write(payload.data, payload.size);
    }

    // ---- 用例：IDAS 黄金字节与损坏 ----

    void CaseIdasGoldenAndCorruption() noexcept
    {
        const AssetId asset_id = { { 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                                     0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F } };
        const std::string payload("\x00\x01\x7F\x80\xFF", 5);
        const std::string dependencies =
            "[{\"id\":\"dep-1\",\"type\":\"id.text\",\"strength\":1},"
            "{\"id\":\"dep-2\",\"type\":\"id.text\",\"strength\":0}]";
        const std::string meta = make_meta_json("id.blob", "idas.v1", "default", "v1", 3, dependencies);
        const std::string desc = make_desc_json("id.blob", "idas.v1", "default", 1, payload.size());
        const std::string golden = build_idas_from_parts(meta, desc, 1, asset_id, payload);

        const ID::Asset::DependencyDesc deps[2] = {
            { .id = "dep-1", .type_key = "id.text", .is_hard = true },
            { .id = "dep-2", .type_key = "id.text", .is_hard = false },
        };

        if (!begin_or_skip("idasset.p1.idas_golden.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();

        // 公开 CRC-32/ISO-HDLC：标准向量与空输入
        const char check_vector[] = "123456789";
        Check(ID::Asset::idas_crc32(reinterpret_cast<const std::byte*>(check_vector), 9) == 0xCBF43926u,
              "idasset.p1.idas.crc32_check_vector", "CRC-32/ISO-HDLC(\"123456789\") == 0xCBF43926");
        Check(ID::Asset::idas_crc32(nullptr, 0) == 0u, "idasset.p1.idas.crc32_empty_zero",
              "CRC-32 空输入返回 0");

        auto loaded = assets.load_memory<ID::Asset::Blob>(as_bytes(payload.data(), payload.size()));
        Check(static_cast<bool>(loaded), "idasset.p1.idas.golden_blob_load_ok",
              "前置：加载固定 Blob 作为黄金字节来源");
        if (loaded)
        {
            AssetLease<ID::Asset::Blob> lease = std::move(loaded).value();
            SaveOptions options{};
            options.revision = 3;
            options.variant = "v1";
            options.asset_id = asset_id;
            options.dependencies = std::span<const ID::Asset::DependencyDesc>(deps, 2);
            SavedBytes saved{};
            const bool saved_ok = save_to_memory_checked(assets, lease.handle(), options, saved);
            Check(saved_ok && saved.bytes == golden, "idasset.p1.idas.golden_bytes",
                  "Blob 默认 IDAS 写出与独立构造的黄金字节逐字节一致（含头/块表/对齐/META/DESC/DATA 与 CRC）");
            if (saved_ok)
            {
                auto back = assets.load_memory<ID::Asset::Blob>(
                    as_bytes(saved.bytes.data(), saved.bytes.size()));
                bool back_ok = static_cast<bool>(back)
                    && back.value().view().bytes.size() == payload.size()
                    && std::memcmp(back.value().view().bytes.data(), payload.data(), payload.size()) == 0;
                if (back)
                {
                    back.value().reset();
                }
                Check(back_ok, "idasset.p1.idas.golden_roundtrip",
                      "黄金字节经 load_memory<Blob> 自动按 IDAS 魔数读回原 payload");
                auto explicit_back = assets.load_memory<ID::Asset::Blob>(
                    as_bytes(saved.bytes.data(), saved.bytes.size()),
                    SelectOptions{ .format_key = "idas.v1" });
                Check(static_cast<bool>(explicit_back), "idasset.p1.idas.explicit_idas_format_ok",
                      "显式 SelectOptions{format_key=idas.v1} 读回黄金字节成功");
                if (explicit_back)
                {
                    explicit_back.value().reset();
                }
            }

            // 损坏与拒绝反例：全部基于黄金字节的定点改写
            const auto load_explicit = [&assets](const std::string& bytes)
            {
                return assets.load_memory<ID::Asset::Blob>(as_bytes(bytes.data(), bytes.size()),
                    SelectOptions{ .format_key = "idas.v1" });
            };
            const auto load_auto = [&assets](const std::string& bytes)
            {
                return assets.load_memory<ID::Asset::Blob>(as_bytes(bytes.data(), bytes.size()));
            };

            std::string bad = golden;
            bad[0] = 'X';
            CheckErrorOf(load_explicit(bad), AssetError::InvalidData,
                         "idasset.p1.idas.corrupt_magic_explicit_invalid",
                         "显式 idas.v1 且魔数被改写 → InvalidData（不回退原始读取）");

            bad = golden;
            set_u16_le(bad, 4, 2);
            CheckErrorOf(load_auto(bad), AssetError::UnsupportedVersion,
                         "idasset.p1.idas.container_version_unsupported", "容器版本 2 → UnsupportedVersion");
            bad = golden;
            set_u16_le(bad, 6, 63);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.header_bytes_wrong", "header_bytes=63 → InvalidData");
            bad = golden;
            set_u32_le(bad, 8, 1);
            CheckErrorOf(load_auto(bad), AssetError::UnsupportedVersion,
                         "idasset.p1.idas.header_flags_nonzero", "头 flags 非 0 → UnsupportedVersion");
            bad = golden;
            set_u32_le(bad, 12, 2);
            CheckErrorOf(load_auto(bad), AssetError::UnsupportedVersion,
                         "idasset.p1.idas.schema_version_unsupported", "schema_version=2 → UnsupportedVersion");
            bad = golden;
            set_u64_le(bad, 32, static_cast<std::uint64_t>(golden.size() + 1));
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.total_bytes_mismatch", "total_bytes 与实际长度不符 → InvalidData");
            bad = golden;
            set_u64_le(bad, 40, 63);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.chunk_table_offset_invalid", "块表偏移 < 64 → InvalidData");
            bad = golden;
            set_u32_le(bad, 48, 0);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.chunk_count_zero", "chunk_count=0 → InvalidData");
            bad = golden;
            set_u32_le(bad, 48, 257);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.chunk_count_over_max", "chunk_count=257 超过上限 256 → InvalidData");
            bad = golden;
            set_u64_le(bad, 56, 1);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.header_reserved_nonzero", "头 reserved 非 0 → InvalidData");

            const std::size_t meta_entry = 64;
            const std::size_t desc_entry = 64 + 48;
            const std::size_t data_entry = 64 + 96;
            bad = golden;
            set_u32_le(bad, meta_entry + 44, 1);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.chunk_reserved_nonzero", "块表项 reserved 非 0 → InvalidData");
            bad = golden;
            set_u16_le(bad, meta_entry + 4, 3);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.chunk_flags_reserved_bit", "块 flags 保留位非 0 → InvalidData");
            bad = golden;
            set_u16_le(bad, meta_entry + 4, 0);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.known_chunk_missing_required",
                         "已知必需块缺少 required 位 → InvalidData");
            bad = golden;
            set_u16_le(bad, meta_entry + 6, 1);
            CheckErrorOf(load_auto(bad), AssetError::UnsupportedOperation,
                         "idasset.p1.idas.compression_zstd_unsupported",
                         "块 compression=1（Zstd 保留值）→ UnsupportedOperation");
            bad = golden;
            set_u64_le(bad, meta_entry + 24, 1);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.chunk_decoded_mismatch", "decoded_bytes != stored_bytes → InvalidData");
            bad = golden;
            set_u32_le(bad, meta_entry + 36, 1);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.known_chunk_ordinal_nonzero",
                         "已知块 ordinal=1 → InvalidData");
            bad = golden;
            set_u32_le(bad, meta_entry + 32, 3);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.chunk_alignment_invalid", "块 alignment=3 非二次幂 → InvalidData");
            bad = golden;
            set_u64_le(bad, meta_entry + 8, 209);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.chunk_offset_unaligned", "块 offset 未按 alignment 对齐 → InvalidData");
            bad = golden;
            set_u32_le(bad, meta_entry + 0, ID::Asset::make_ias_fourcc('U', 'N', 'K', 'N'));
            CheckErrorOf(load_auto(bad), AssetError::UnsupportedVersion,
                         "idasset.p1.idas.unknown_required_chunk_rejected",
                         "未知必需块（flags required）→ UnsupportedVersion");

            const std::size_t meta_offset = 208;
            bad = golden;
            bad[meta_offset] = static_cast<char>(bad[meta_offset] ^ 0x01);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.meta_content_crc_mismatch", "META 块内容损坏 → CRC 失败 InvalidData");
            bad = golden;
            bad[meta_entry + 40] = static_cast<char>(bad[meta_entry + 40] ^ 0x01);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.meta_checksum_field_corrupt", "META 块 checksum 字段改写 → InvalidData");

            // 取 DATA 块偏移：黄金布局固定为 64 + 144 后各块 16 字节对齐；从块表项读取避免手算
            const std::size_t data_offset = static_cast<std::size_t>(
                static_cast<unsigned char>(golden[data_entry + 8])
                | (static_cast<std::size_t>(static_cast<unsigned char>(golden[data_entry + 9])) << 8)
                | (static_cast<std::size_t>(static_cast<unsigned char>(golden[data_entry + 10])) << 16)
                | (static_cast<std::size_t>(static_cast<unsigned char>(golden[data_entry + 11])) << 24));
            bad = golden;
            bad[data_offset + 1] = static_cast<char>(bad[data_offset + 1] ^ 0x5A);
            CheckErrorOf(load_auto(bad), AssetError::InvalidData,
                         "idasset.p1.idas.data_content_crc_mismatch", "DATA 块内容损坏 → InvalidData");
            (void)desc_entry;

            const std::string bad_desc = make_desc_json("id.blob", "idas.v1", "default", 1, payload.size() + 1);
            CheckErrorOf(load_auto(build_idas_from_parts(meta, bad_desc, 1, asset_id, payload)),
                         AssetError::InvalidData,
                         "idasset.p1.idas.desc_bytes_mismatch", "DESC.bytes 与 DATA 实际长度不符 → InvalidData");
            const std::string bad_schema_desc = make_desc_json("id.blob", "idas.v1", "default", 2, payload.size());
            CheckErrorOf(load_auto(build_idas_from_parts(meta, bad_schema_desc, 1, asset_id, payload)),
                         AssetError::InvalidData,
                         "idasset.p1.idas.desc_schema_mismatch", "DESC.schema 与头 schema_version 不符 → InvalidData");

            const std::string text_meta = make_meta_json("id.text", "idas.v1", "default", "", 1, "[]");
            const std::string text_desc = make_desc_json("id.text", "idas.v1", "default", 1, 2);
            CheckErrorOf(load_auto(build_idas_from_parts(text_meta, text_desc, 1, asset_id, "ok")),
                         AssetError::TypeMismatch,
                         "idasset.p1.idas.meta_type_mismatch", "META.type=id.text 按 Blob 请求 → TypeMismatch");
            const std::string alt_meta = make_meta_json("id.blob", "idas.v1", "alt", "", 1, "[]");
            const std::string alt_desc = make_desc_json("id.blob", "idas.v1", "alt", 1, payload.size());
            CheckErrorOf(load_auto(build_idas_from_parts(alt_meta, alt_desc, 1, asset_id, payload)),
                         AssetError::LayoutMismatch,
                         "idasset.p1.idas.meta_layout_mismatch", "META.layout=alt 按默认布局请求 → LayoutMismatch");
            const std::string format_meta = make_meta_json("id.blob", "custom.v1", "default", "", 1, "[]");
            const std::string format_desc = make_desc_json("id.blob", "custom.v1", "default", 1, payload.size());
            CheckErrorOf(load_auto(build_idas_from_parts(format_meta, format_desc, 1, asset_id, payload)),
                         AssetError::UnknownFormat,
                         "idasset.p1.idas.meta_format_mismatch", "META.format=custom.v1 与内置 idas.v1 不符 → UnknownFormat");

            CheckErrorOf(load_auto(golden.substr(0, golden.size() - 1)), AssetError::InvalidData,
                         "idasset.p1.idas.truncated_last_byte", "截去最后一个字节 → InvalidData");
            std::string trailing = golden + 'x';
            CheckErrorOf(load_auto(trailing), AssetError::InvalidData,
                         "idasset.p1.idas.trailing_bytes", "尾部追加字节但 total_bytes 未变 → InvalidData");
            CheckErrorOf(load_auto(golden.substr(0, 32)), AssetError::InvalidData,
                         "idasset.p1.idas.short_header", "不足 64 字节头 → InvalidData");

            SaveOptions zero_revision{};
            zero_revision.revision = 0;
            CheckErrorOf(assets.save_size(lease.handle(), zero_revision), AssetError::InvalidData,
                         "idasset.p1.idas.save_revision_zero", "SaveOptions.revision=0 → InvalidData");
            lease.reset();
        }
        end_session_checked("idasset.p1.idas_golden.session_end");
    }

    // ---- 用例：运行时注册 game.weapon 与自定义完整文件 ----

    void CaseRuntimeGameWeapon() noexcept
    {
        const std::string root = TempPath("idasset/p1/gameweapon");
        const std::string out_dir = TempPath("idasset/p1/gameweapon-out");
        const bool dirs_ok = ensure_directory(root + "/weapons") && ensure_directory(out_dir);
        const std::string sword_content = "blade:42";
        const bool fixtures_ok =
            write_text_file(root + "/weapons/sword.weapon", sword_content)
            && write_binary_file(root + "/weapons/conflict.weapon", "IDASconflict", 12)
            && write_text_file(out_dir + "/target.weapon", "OLD-CONTENT");
        Check(dirs_ok && fixtures_ok, "idasset.p1.gameweapon.fixtures_written",
              "前置：写入 game.weapon 文本夹具与旧目标文件");

        if (!begin_or_skip("idasset.p1.gameweapon.session"))
        {
            return;
        }
        AssetManager& assets = AssetManager::instance();
        RuntimeWeaponState state{};

        // 类型/布局/codec 校验反例
        CheckErrorOf(assets.register_type(TypeDesc{ .type_key = "id.blob", .default_layout_key = "default" }),
                     AssetError::InvalidData,
                     "idasset.p1.gameweapon.type_builtin_key_rejected", "重定义内置类型键 id.blob → InvalidData");
        CheckErrorOf(assets.register_type(TypeDesc{ .type_key = "bad.type", .type_code = 1,
                         .default_layout_key = "default" }),
                     AssetError::InvalidData,
                     "idasset.p1.gameweapon.type_builtin_code_rejected",
                     "显式占用内置编号区（type_code=1）→ InvalidData");
        Check(static_cast<bool>(assets.register_type(
                  TypeDesc{ .type_key = "game.weapon", .type_code = 0, .default_layout_key = "default" })),
              "idasset.p1.gameweapon.register_type_ok", "注册扩展类型 game.weapon（自动分配扩展 TypeCode）成功");
        CheckErrorOf(assets.register_type(TypeDesc{ .type_key = "game.weapon", .default_layout_key = "default" }),
                     AssetError::InvalidData,
                     "idasset.p1.gameweapon.type_duplicate_rejected", "重复注册 game.weapon → InvalidData");
        Check(static_cast<bool>(assets.register_layout(
                  LayoutDesc{ .type_key = "game.weapon", .layout_key = "default",
                              .view_version = 1, .alignment = 8 })),
              "idasset.p1.gameweapon.register_layout_ok", "注册默认布局（对齐 8）成功");
        Check(static_cast<bool>(assets.register_layout(
                  LayoutDesc{ .type_key = "game.weapon", .layout_key = "alt",
                              .view_version = 1, .alignment = 16 })),
              "idasset.p1.gameweapon.register_alt_layout_ok", "注册第二布局 alt（对齐 16）成功");
        CheckErrorOf(assets.register_layout(LayoutDesc{ .type_key = "game.weapon", .layout_key = "default",
                         .view_version = 1, .alignment = 8 }),
                     AssetError::InvalidData,
                     "idasset.p1.gameweapon.layout_duplicate_rejected", "重复布局键 → InvalidData");
        CheckErrorOf(assets.register_layout(LayoutDesc{ .type_key = "game.weapon", .layout_key = "bad",
                         .view_version = 1, .alignment = 3 }),
                     AssetError::InvalidData,
                     "idasset.p1.gameweapon.layout_bad_alignment_rejected", "布局对齐 3 非二次幂 → InvalidData");
        CheckErrorOf(assets.register_layout(LayoutDesc{ .type_key = "unknown.type", .layout_key = "default",
                         .view_version = 1, .alignment = 8 }),
                     AssetError::InvalidData,
                     "idasset.p1.gameweapon.layout_unknown_type_rejected", "未注册类型上注册布局 → InvalidData");

        CodecDesc codec{};
        codec.type_key = "game.weapon";
        codec.layout_key = "default";
        codec.format_key = "weapon.bin";
        codec.codec_id = "bench.weapon.bin";
        codec.extension = "weapon";
        codec.codec_version = 2;
        codec.schema_version = 1;
        codec.alignment = 16;
        codec.is_full_file = true;
        codec.user = &state;
        codec.parse = &runtime_weapon_parse;
        codec.validate = &runtime_weapon_validate;

        CodecDesc invalid = codec;
        invalid.is_full_file = false;
        CheckErrorOf(assets.register_codec(invalid), AssetError::UnsupportedOperation,
                     "idasset.p1.gameweapon.codec_payload_only_rejected",
                     "is_full_file=false（仅覆盖 IDAS 载荷）→ UnsupportedOperation");
        invalid = codec;
        invalid.format_key = "idas.v1";
        CheckErrorOf(assets.register_codec(invalid), AssetError::InvalidData,
                     "idasset.p1.gameweapon.codec_reserved_format_key",
                     "使用保留格式键 idas.v1 → InvalidData");
        invalid = codec;
        invalid.codec_id = "idasset.idas.v1";
        CheckErrorOf(assets.register_codec(invalid), AssetError::InvalidData,
                     "idasset.p1.gameweapon.codec_reserved_codec_id",
                     "使用保留 codec 身份 idasset.idas.v1 → InvalidData");
        invalid = codec;
        invalid.extension = "WEAPON";
        CheckErrorOf(assets.register_codec(invalid), AssetError::InvalidData,
                     "idasset.p1.gameweapon.codec_uppercase_extension",
                     "扩展名大写（非小写合法扩展名）→ InvalidData");
        invalid = codec;
        invalid.layout_key = "missing";
        CheckErrorOf(assets.register_codec(invalid), AssetError::InvalidData,
                     "idasset.p1.gameweapon.codec_layout_missing_rejected",
                     "未注册布局键上的 codec → InvalidData");
        invalid = codec;
        invalid.type_key = "unknown.type";
        CheckErrorOf(assets.register_codec(invalid), AssetError::InvalidData,
                     "idasset.p1.gameweapon.codec_unknown_type_rejected", "未注册类型上的 codec → InvalidData");
        invalid = codec;
        invalid.parse = nullptr;
        invalid.validate = nullptr;
        invalid.serialize = nullptr;
        CheckErrorOf(assets.register_codec(invalid), AssetError::InvalidData,
                     "idasset.p1.gameweapon.codec_no_callbacks_rejected", "没有任何可读/写回调 → InvalidData");
        invalid = codec;
        invalid.alignment = 3;
        CheckErrorOf(assets.register_codec(invalid), AssetError::InvalidData,
                     "idasset.p1.gameweapon.codec_bad_alignment_rejected", "codec 对齐 3 非法 → InvalidData");

        codec.serialize = &runtime_weapon_serialize;
        Check(static_cast<bool>(assets.register_codec(codec)), "idasset.p1.gameweapon.register_codec_ok",
              "注册自定义完整文件 codec（weapon.bin，对齐 16）成功");
        CheckErrorOf(assets.register_codec(codec), AssetError::InvalidData,
                     "idasset.p1.gameweapon.codec_duplicate_rejected",
                     "同一 (type,layout,format) 重复注册 → InvalidData");
        Check(static_cast<bool>(assets.mount(root)), "idasset.p1.gameweapon.mount_ok",
              "挂载 game.weapon 夹具根成功");

        // 文件加载（扩展名选路）+ 自定义 payload 与对齐
        auto file_loaded = assets.load_as("weapons/sword.weapon", "game.weapon", "default",
            SelectOptions{ .variant = "v1" }, LoadOptions{});
        Check(static_cast<bool>(file_loaded), "idasset.p1.gameweapon.file_load_ok",
              "load_as 按扩展名选路加载 game.weapon 文件成功");
        if (file_loaded)
        {
            ID::Asset::AssetByteLease lease = std::move(file_loaded).value();
            const std::span<const std::byte> view = lease.view();
            const std::string canonical = std::string("C|") + sword_content;
            const bool content_ok = view.size() == canonical.size()
                && std::memcmp(view.data(), canonical.data(), canonical.size()) == 0;
            Check(content_ok, "idasset.p1.gameweapon.file_payload_canonical",
                  "parse 回调把源文本转为 canonical payload（C|blade:42）并由租约返回");
            Check(reinterpret_cast<std::uintptr_t>(view.data()) % 16u == 0u,
                  "idasset.p1.gameweapon.payload_alignment_16",
                  "codec 对齐 16 与布局对齐 8 取较大者：payload 起址按 16 字节对齐");
            const ID::Asset::AssetHandle handle = lease.handle();
            Check(ID::Asset::is_builtin_type_code(ID::Asset::type_of(handle)) == false
                      && ID::Asset::is_valid_type_code(ID::Asset::type_of(handle)),
                  "idasset.p1.gameweapon.type_code_extension",
                  "冻结时为 game.weapon 分配的 TypeCode 位于扩展区 0x800..0xFFE");
            Check(state.parse_count.load() == 1 && state.parse_on_owner.load()
                      && state.saw_file_context.load() && state.saw_variant_v1.load()
                      && state.validate_count.load() == 1 && state.validate_on_owner.load(),
                  "idasset.p1.gameweapon.parse_validate_context_and_owner_thread",
                  "同步 parse/validate 在 owner 线程执行，上下文含 type/layout/format/codec/版本/源路径/variant");

            CheckErrorOf(assets.save_size(handle, SaveOptions{}), AssetError::UnknownFormat,
                         "idasset.p1.gameweapon.save_empty_format_rejected",
                         "自定义类型未给格式键 → UnknownFormat（不回退 IDAS）");
            CheckErrorOf(assets.save_size(handle, SaveOptions{ .format_key = "nope.v1" }),
                         AssetError::UnknownFormat,
                         "idasset.p1.gameweapon.save_unknown_format_rejected", "未注册格式键 → UnknownFormat");

            SaveOptions save{};
            save.format_key = "weapon.bin";
            save.revision = 7;
            save.variant = "v1";
            save.asset_id = AssetId{ { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 } };
            const std::string expected = std::string("WPN1")
                + std::string("\x07\x00\x00\x00", 4) + canonical;
            const int size_count_before = state.serialize_count.load(std::memory_order_relaxed);
            const auto saved_size = assets.save_size(handle, save);
            const int size_count_after = state.serialize_count.load(std::memory_order_relaxed);
            Check(static_cast<bool>(saved_size) && saved_size.value() == expected.size()
                      && size_count_after - size_count_before == 1 && state.serialize_on_owner.load()
                      && state.serialize_saw_context.load() && state.serialize_saw_revision7.load(),
                  "idasset.p1.gameweapon.save_size_serialize_once",
                  "save_size 前后 serialize 计数相差 1：在 owner 线程执行并收到 type/layout/format/codec/"
                  "格式键上下文与 revision=7");
            SavedBytes saved{};
            bool memory_serialize_once = false;
            if (saved_size)
            {
                std::vector<std::byte> buffer(saved_size.value());
                const int memory_count_before = state.serialize_count.load(std::memory_order_relaxed);
                const auto written = assets.save_to_memory(handle,
                    std::span<std::byte>(buffer.data(), buffer.size()), save);
                const int memory_count_after = state.serialize_count.load(std::memory_order_relaxed);
                saved.ok = static_cast<bool>(written) && written.value() == saved_size.value();
                if (written)
                {
                    saved.bytes.assign(reinterpret_cast<const char*>(buffer.data()), buffer.size());
                }
                memory_serialize_once = memory_count_after - memory_count_before == 1;
            }
            Check(saved.ok, "idasset.p1.gameweapon.save_to_memory_ok",
                  "自定义 codec serialize 写出到内存成功（写入长度与 save_size 一致）");
            if (saved.ok)
            {
                Check(saved.bytes == expected, "idasset.p1.gameweapon.custom_file_bytes",
                      "输出为自定义完整文件（WPN1 + revision + payload），不是 IDAS 包装");
                Check(saved.bytes.compare(0, 4, "IDAS") != 0,
                      "idasset.p1.gameweapon.not_idas_container",
                      "自定义完整文件字节不以 IDAS 魔数开头");
                Check(memory_serialize_once && state.serialize_on_owner.load()
                          && state.serialize_saw_context.load() && state.serialize_saw_revision7.load(),
                      "idasset.p1.gameweapon.serialize_context_and_owner_thread",
                      "save_to_memory 前后 serialize 计数相差 1：在 owner 线程执行并收到 type/layout/format/"
                      "codec/格式键上下文与 revision=7");

                // 失败保存保留旧文件：序列化失败与非法选项均在写盘前失败，已有目标保持原内容
                const std::string target_path = out_dir + "/target.weapon";
                state.fail_serialize = true;
                CheckErrorOf(assets.save_to_file(handle, target_path, save), AssetError::InvalidData,
                             "idasset.p1.gameweapon.save_serialize_failure",
                             "serialize 回调失败 → 保存返回 InvalidData");
                Check(read_file_bytes(target_path) == "OLD-CONTENT",
                      "idasset.p1.gameweapon.failed_save_preserves_old_file",
                      "失败保存后既有目标文件逐字节保持旧内容");
                state.fail_serialize = false;
                SaveOptions invalid_save = save;
                invalid_save.revision = 0;
                CheckErrorOf(assets.save_to_file(handle, target_path, invalid_save), AssetError::InvalidData,
                             "idasset.p1.gameweapon.save_invalid_options_before_write",
                             "revision=0 在写盘前被拒绝 → InvalidData");
                Check(read_file_bytes(target_path) == "OLD-CONTENT",
                      "idasset.p1.gameweapon.invalid_options_preserves_old_file",
                      "非法选项失败后既有目标文件仍为旧内容");
                Check(static_cast<bool>(assets.save_to_file(handle, target_path, save)),
                      "idasset.p1.gameweapon.save_to_file_ok", "修复后 save_to_file 原子写出成功");
                Check(read_file_bytes(target_path) == saved.bytes,
                      "idasset.p1.gameweapon.saved_file_bytes_match",
                      "写出的文件字节与 save_to_memory 结果逐字节一致");
            }
            lease.reset();
            if (static_cast<bool>(assets.unload(handle)))
            {
                Check(true, "idasset.p1.gameweapon.unload_ok", "卸载 game.weapon 槽位成功");
            }
            else
            {
                Check(false, "idasset.p1.gameweapon.unload_ok", "卸载 game.weapon 槽位失败");
            }
        }

        // 内存加载 + 错布局/错格式/歧义/校验失败反例
        const std::string memory_input = "mem:1";
        auto memory_loaded = assets.load_memory_as(as_bytes(memory_input.data(), memory_input.size()),
            "game.weapon", "default", SelectOptions{ .format_key = "weapon.bin" }, LoadOptions{});
        Check(static_cast<bool>(memory_loaded), "idasset.p1.gameweapon.memory_load_ok",
              "内存来源显式格式键加载 game.weapon 成功");
        if (memory_loaded)
        {
            const std::span<const std::byte> view = memory_loaded.value().view();
            const std::string expected = "C|" + memory_input;
            Check(view.size() == expected.size()
                      && std::memcmp(view.data(), expected.data(), expected.size()) == 0
                      && state.saw_memory_context.load(),
                  "idasset.p1.gameweapon.memory_context_and_payload",
                  "内存来源 parse 上下文 is_memory=true、source_path 为空，payload 正确");
            memory_loaded.value().reset();
        }

        CheckErrorOf(assets.load_as("weapons/sword.weapon", "game.weapon", "alt",
                         SelectOptions{ .format_key = "weapon.bin" }, LoadOptions{}),
                     AssetError::UnknownFormat,
                     "idasset.p1.gameweapon.wrong_layout_without_codec",
                     "已注册布局 alt 下没有 codec → UnknownFormat");
        CheckErrorOf(assets.load_as("weapons/sword.weapon", "game.weapon", "missing",
                         SelectOptions{ .format_key = "weapon.bin" }, LoadOptions{}),
                     AssetError::LayoutMismatch,
                     "idasset.p1.gameweapon.unregistered_layout", "未注册布局键 → LayoutMismatch");
        CheckErrorOf(assets.load_memory_as(as_bytes(memory_input.data(), memory_input.size()),
                         "unknown.type", "default", SelectOptions{ .format_key = "weapon.bin" }, LoadOptions{}),
                     AssetError::UnknownFormat,
                     "idasset.p1.gameweapon.unknown_type_rejected", "未注册类型键 → UnknownFormat");
        CheckErrorOf(assets.load_memory_as(as_bytes(memory_input.data(), memory_input.size()),
                         "game.weapon", "default", SelectOptions{ .format_key = "other.v1" }, LoadOptions{}),
                     AssetError::UnknownFormat,
                     "idasset.p1.gameweapon.wrong_format_key", "未注册格式键 → UnknownFormat");
        CheckErrorOf(assets.load_as("weapons/conflict.weapon", "game.weapon", "default",
                         SelectOptions{ .format_key = "weapon.bin" }, LoadOptions{}),
                     AssetError::AmbiguousFormat,
                     "idasset.p1.gameweapon.idas_magic_conflict",
                     "输入以 IDAS 魔数开头且显式请求自定义完整文件 codec → AmbiguousFormat");
        state.fail_validate = true;
        CheckErrorOf(assets.load_as("weapons/sword.weapon", "game.weapon", "default",
                         SelectOptions{ .format_key = "weapon.bin" }, LoadOptions{}),
                     AssetError::InvalidData,
                     "idasset.p1.gameweapon.validate_failure_rolls_back",
                     "validate 失败 → InvalidData 且不发布槽位");
        state.fail_validate = false;
        CheckErrorOf(assets.register_type(TypeDesc{ .type_key = "late.type", .default_layout_key = "default" }),
                     AssetError::Busy,
                     "idasset.p1.gameweapon.frozen_register_busy",
                     "冻结后新增类型 → Busy");

        end_session_checked("idasset.p1.gameweapon.session_end");
    }

    // ---- 用例：静态策略路径 ----

    void CaseStaticPolicy() noexcept
    {
        const std::string root = TempPath("idasset/p1/static");
        const std::string out_dir = TempPath("idasset/p1/static-out");
        const std::string out_path = out_dir + "/saved.weapon";
        const bool dirs_ok = ensure_directory(root + "/weapons") && ensure_directory(out_dir);
        const bool fixtures_ok = write_text_file(root + "/weapons/sword.weapon", "blade:99");
        Check(dirs_ok && fixtures_ok, "idasset.p1.static.fixtures_written",
              "前置：写入静态策略夹具文件");

        if (!begin_or_skip("idasset.p1.static.session"))
        {
            return;
        }
        g_policy_state.reset();
        AssetManager& assets = AssetManager::instance();
        Check(static_cast<bool>(assets.mount(root)), "idasset.p1.static.mount_ok", "挂载静态策略夹具根成功");

        auto loaded = assets.load<ID::Bench::P1WeaponDataTag, ID::Bench::P1::WeaponTextPolicy>(
            "weapons/sword.weapon");
        Check(static_cast<bool>(loaded), "idasset.p1.static.file_load_ok",
              "静态策略 load<T, Policy> 文件加载成功（不要求注册表登记）");
        if (loaded)
        {
            AssetLease<ID::Bench::P1WeaponDataTag> lease = std::move(loaded).value();
            const std::span<const std::byte> view = lease.view().bytes;
            Check(view.size() == 8 && std::memcmp(view.data(), "blade:99", 8) == 0,
                  "idasset.p1.static.payload_matches", "静态策略 parse 输出与源文件字节一致");
            Check(reinterpret_cast<std::uintptr_t>(view.data()) % 16u == 0u,
                  "idasset.p1.static.payload_alignment_16",
                  "kPayloadAlignment=16：set_payload 默认对齐复制到 16 字节边界");
            Check(ID::Asset::type_of(lease.handle()) == static_cast<ID::Asset::AssetTypeUINT>(0x8F0),
                  "idasset.p1.static.traits_type_code", "句柄类型编号取自消费者 AssetTraits 的 0x8F0");
            Check(g_policy_state.parse_count.load() == 1 && g_policy_state.parse_on_owner.load()
                      && g_policy_state.parse_saw_file_context.load()
                      && g_policy_state.validate_on_owner.load(),
                  "idasset.p1.static.parse_validate_context_and_owner",
                  "静态策略 parse/validate 在 owner 线程执行，ImportContext 的键/路径/版本与策略一致");

            auto cache_hit = assets.load<ID::Bench::P1WeaponDataTag, ID::Bench::P1::WeaponTextPolicy>(
                "weapons/sword.weapon");
            Check(static_cast<bool>(cache_hit) && g_policy_state.parse_count.load() == 1
                      && cache_hit.value().handle() == lease.handle(),
                  "idasset.p1.static.cache_hit_same_revision",
                  "同路径/内容/策略再次加载命中缓存：不重复 parse、同一句柄与修订");
            if (cache_hit)
            {
                cache_hit.value().reset();
            }

            auto alt = assets.load<ID::Bench::P1WeaponDataTag, ID::Bench::P1::WeaponAltPolicy>(
                "weapons/sword.weapon");
            Check(static_cast<bool>(alt), "idasset.p1.static.alt_policy_load_ok",
                  "同一文件换用不同静态策略可独立加载（策略身份进入缓存键）");
            if (alt)
            {
                AssetLease<ID::Bench::P1WeaponDataTag> alt_lease = std::move(alt).value();
                const std::span<const std::byte> alt_view = alt_lease.view().bytes;
                Check(alt_lease.handle() != lease.handle()
                          && alt_view.size() == 12
                          && std::memcmp(alt_view.data(), "ALT|blade:99", 12) == 0
                          && g_policy_state.parse_saw_alt.load(),
                      "idasset.p1.static.different_policy_no_cache_cross",
                      "相同源文件不同策略不串缓存：得到不同句柄与 ALT| 前缀的独立结果");
                CheckErrorOf(assets.reload(alt_lease.handle(), "weapons/sword.weapon"), AssetError::UnknownFormat,
                             "idasset.p1.static.reload_unknown_format",
                             "静态策略专用类型未在运行时注册表登记：reload → UnknownFormat");
                alt_lease.reset();
            }

            // 策略保存：长度/内存/文件写出；格式键错配返回 UnknownFormat
            SaveOptions save{};
            save.revision = 4;
            save.variant = "v";
            save.asset_id = AssetId{ { 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 1, 2, 3, 4, 5, 6 } };
            const int size_count_before = g_policy_state.serialize_count.load(std::memory_order_relaxed);
            const auto saved_size = assets.save_size<ID::Bench::P1WeaponDataTag, ID::Bench::P1::WeaponTextPolicy>(
                lease, save);
            const int size_count_after = g_policy_state.serialize_count.load(std::memory_order_relaxed);
            Check(static_cast<bool>(saved_size) && saved_size.value() == 8u + 8u,
                  "idasset.p1.static.save_size_ok", "策略 save_size 返回 8 字节头 + 8 字节 payload");
            Check(size_count_after - size_count_before == 1 && g_policy_state.serialize_on_owner.load()
                      && g_policy_state.serialize_saw_revision.load(),
                  "idasset.p1.static.save_size_serialize_once",
                  "save_size 前后 serialize 计数相差 1：owner 线程且收到 revision=4 与策略键上下文");
            std::vector<std::byte> buffer(saved_size ? saved_size.value() : 0u);
            const int memory_count_before = g_policy_state.serialize_count.load(std::memory_order_relaxed);
            const auto written = assets.save_to_memory<ID::Bench::P1WeaponDataTag,
                ID::Bench::P1::WeaponTextPolicy>(lease, std::span<std::byte>(buffer.data(), buffer.size()), save);
            const int memory_count_after = g_policy_state.serialize_count.load(std::memory_order_relaxed);
            std::string expected_saved("WPNT", 4);
            expected_saved.push_back('\x04');
            expected_saved.push_back('\0');
            expected_saved.push_back('\0');
            expected_saved.push_back('\0');
            expected_saved += "blade:99";
            Check(static_cast<bool>(written)
                      && buffer.size() == expected_saved.size()
                      && std::memcmp(buffer.data(), expected_saved.data(), expected_saved.size()) == 0,
                  "idasset.p1.static.save_to_memory_custom_file",
                  "静态策略 serialize 写出自定义完整文件（WPNT + revision + payload）");
            Check(memory_count_after - memory_count_before == 1 && g_policy_state.serialize_on_owner.load()
                      && g_policy_state.serialize_saw_revision.load(),
                  "idasset.p1.static.serialize_owner_and_context",
                  "save_to_memory 前后 serialize 计数相差 1：owner 线程且收到 revision=4 与策略键上下文");
            CheckErrorOf(assets.save_size<ID::Bench::P1WeaponDataTag, ID::Bench::P1::WeaponTextPolicy>(
                             lease, SaveOptions{ .format_key = "other.v1" }),
                         AssetError::UnknownFormat,
                         "idasset.p1.static.save_format_key_mismatch",
                         "策略 save_* 的 format_key 与策略不一致 → UnknownFormat");
            Check(static_cast<bool>(assets.save_to_file<ID::Bench::P1WeaponDataTag,
                      ID::Bench::P1::WeaponTextPolicy>(lease, out_path, save)),
                  "idasset.p1.static.save_to_file_ok", "静态策略 save_to_file 写出成功");
            Check(read_file_bytes(out_path) == expected_saved,
                  "idasset.p1.static.saved_file_bytes_match", "静态策略写出的文件字节与内存结果一致");
            lease.reset();
        }

        // 内存来源在静态策略路径下直接由策略处理（不查注册表/扩展名）
        g_policy_state.reset();
        const std::string probed = "weapon:probe";
        auto memory_loaded = assets.load_memory<ID::Bench::P1WeaponDataTag, ID::Bench::P1::WeaponTextPolicy>(
            as_bytes(probed.data(), probed.size()));
        Check(static_cast<bool>(memory_loaded), "idasset.p1.static.memory_load_ok",
              "内存来源静态策略 load_memory 成功（策略可见即直接选路）");
        if (memory_loaded)
        {
            Check(g_policy_state.parse_on_owner.load() && g_policy_state.parse_saw_memory_context.load()
                      && memory_loaded.value().view().bytes.size() == probed.size(),
                  "idasset.p1.static.memory_context_and_owner",
                  "静态策略内存解析在 owner 线程执行且 ImportContext.is_memory=true、source_path 为空");
            memory_loaded.value().reset();
        }

        // 静态策略是显式 opt-in：调用点不传 Policy 的运行时路径不得静默命中或登记静态策略
        {
            const int parse_before = g_policy_state.parse_count.load();
            const std::string opt_input = "weapon:optin";
            CheckErrorOf(assets.load<ID::Bench::P1WeaponDataTag>("weapons/sword.weapon"),
                         AssetError::UnknownFormat,
                         "idasset.p1.static.runtime_file_without_policy_rejected",
                         "未显式传 Policy 的 load<T> 不命中静态策略（类型编号未注册）→ UnknownFormat");
            CheckErrorOf(assets.load_memory<ID::Bench::P1WeaponDataTag>(
                             as_bytes(opt_input.data(), opt_input.size())),
                         AssetError::UnknownFormat,
                         "idasset.p1.static.runtime_memory_without_policy_rejected",
                         "未显式传 Policy 的 load_memory<T> 不命中静态策略 → UnknownFormat");
            CheckErrorOf(assets.load_as("weapons/sword.weapon", "game.weapon.static", "default"),
                         AssetError::UnknownFormat,
                         "idasset.p1.static.runtime_load_as_without_policy_rejected",
                         "运行时注册表路径加载仅存在于静态策略的类型键 → UnknownFormat");
            Check(g_policy_state.parse_count.load() == parse_before,
                  "idasset.p1.static.unopted_paths_never_invoke_policy",
                  "未显式传 Policy 的路径不调用静态策略回调（显式 opt-in，不静默回退）");
            auto explicit_again = assets.load<ID::Bench::P1WeaponDataTag, ID::Bench::P1::WeaponTextPolicy>(
                "weapons/sword.weapon");
            Check(static_cast<bool>(explicit_again) && g_policy_state.parse_count.load() == parse_before,
                  "idasset.p1.static.explicit_policy_still_hits_cache",
                  "显式传 Policy 仍命中同一缓存修订（与未 opt-in 路径隔离）");
            if (explicit_again)
            {
                explicit_again.value().reset();
            }
        }

        // 对齐与仅载荷策略反例
        const std::string align_input = "weapon:align";
        CheckErrorOf(assets.load_memory<ID::Bench::P1WeaponDataTag, ID::Bench::P1::WeaponBadAlignPolicy>(
                         as_bytes(align_input.data(), align_input.size()),
                         SelectOptions{ .format_key = "weapon.bad.v1" }),
                     AssetError::InvalidData,
                     "idasset.p1.static.set_payload_below_required_alignment",
                     "set_payload 对齐 4 低于策略/布局要求的 16 → InvalidData");
        CheckErrorOf(assets.load_memory<ID::Bench::P1WeaponDataTag, ID::Bench::P1::WeaponPayloadOnlyPolicy>(
                         as_bytes(align_input.data(), align_input.size()),
                         SelectOptions{ .format_key = "weapon.payload.v1" }),
                     AssetError::UnsupportedOperation,
                     "idasset.p1.static.payload_only_policy_rejected",
                     "kIsFullFile=false 的静态策略 → UnsupportedOperation");

        end_session_checked("idasset.p1.static.session_end");
    }

    // ---- 用例：外部 owner 释放计数、对齐与 owner 线程 ----

    void CaseOwnerAdoptAndCallbacks() noexcept
    {
        const std::string root = TempPath("idasset/p1/adopt");
        const bool dirs_ok = ensure_directory(root);
        Check(dirs_ok, "idasset.p1.adopt.fixtures_dir", "前置：创建 adopt 夹具目录");

        if (!begin_or_skip("idasset.p1.adopt.session"))
        {
            return;
        }
        AdoptState state{};
        AssetManager& assets = AssetManager::instance();

        CodecDesc codec{};
        codec.type_key = "id.blob";
        codec.layout_key = "default";
        codec.format_key = "adopt.bin";
        codec.codec_id = "bench.adopt";
        codec.extension = "adp";
        codec.codec_version = 1;
        codec.schema_version = 1;
        codec.alignment = 16;
        codec.is_full_file = true;
        codec.user = &state;
        codec.parse = &adopt_parse;
        codec.validate = &adopt_validate;
        codec.serialize = &adopt_serialize;
        Check(static_cast<bool>(assets.register_codec(codec)), "idasset.p1.adopt.register_codec_ok",
              "在 id.blob 默认布局下注册 adopt.bin codec（对齐 16）成功");

        const std::string input = "ADOPT";
        auto loaded = assets.load_memory_as(as_bytes(input.data(), input.size()),
            "id.blob", "default", SelectOptions{ .format_key = "adopt.bin" }, LoadOptions{});
        Check(static_cast<bool>(loaded), "idasset.p1.adopt.load_ok", "adopt_payload 加载成功");
        if (loaded)
        {
            ID::Asset::AssetByteLease lease = std::move(loaded).value();
            const ID::Asset::AssetHandle handle = lease.handle();
            const std::span<const std::byte> view = lease.view();
            Check(reinterpret_cast<std::uintptr_t>(view.data()) % 16u == 0u && view.size() == 16
                      && std::memcmp(view.data(), input.data(), input.size()) == 0,
                  "idasset.p1.adopt.aligned_payload_visible",
                  "adopt_payload 外部存储按 16 字节对齐并可经租约读出（16 字节载荷）");
            Check(state.parse_count.load() == 1 && state.validate_count.load() == 1
                      && state.parse_on_owner.load() && state.validate_on_owner.load(),
                  "idasset.p1.adopt.sync_callbacks_on_owner",
                  "同步 parse/validate 回调在 owner 线程执行");
            Check(state.destroy_count.load() == 0 && !state.destroy_on_owner.load()
                      && !state.destroy_off_owner.load(),
                  "idasset.p1.adopt.not_destroyed_while_live",
                  "租约与槽位存活期间 destroy 尚未调用");

            SaveOptions save{};
            save.format_key = "adopt.bin";
            save.revision = 1;
            const int size_count_before = state.serialize_count.load(std::memory_order_relaxed);
            const auto saved_size = assets.save_size(handle, save);
            const int size_count_after = state.serialize_count.load(std::memory_order_relaxed);
            Check(static_cast<bool>(saved_size) && saved_size.value() == view.size()
                      && size_count_after - size_count_before == 1 && state.serialize_on_owner.load(),
                  "idasset.p1.adopt.save_size_serialize_once",
                  "save_size 前后 serialize 计数相差 1：同步 serialize 在 owner 线程执行");
            if (saved_size)
            {
                std::vector<std::byte> buffer(saved_size.value());
                const int memory_count_before = state.serialize_count.load(std::memory_order_relaxed);
                const auto written = assets.save_to_memory(handle,
                    std::span<std::byte>(buffer.data(), buffer.size()), save);
                const int memory_count_after = state.serialize_count.load(std::memory_order_relaxed);
                const bool bytes_match = static_cast<bool>(written)
                    && written.value() == view.size() && buffer.size() == view.size()
                    && std::memcmp(buffer.data(), view.data(), view.size()) == 0;
                Check(bytes_match && memory_count_after - memory_count_before == 1
                          && state.serialize_on_owner.load() && state.destroy_count.load() == 0,
                      "idasset.p1.adopt.serialize_on_owner_roundtrip",
                      "save_to_memory 前后 serialize 计数相差 1：同步 serialize 在 owner 线程执行并把外部存储"
                      "原样写出，期间不触发外部 destroy");
            }
            else
            {
                Check(false, "idasset.p1.adopt.serialize_on_owner_roundtrip",
                      "前置 save_size 失败，未能验证 serialize 计数、外部存储原样写出与析构计数");
            }

            lease.reset();
            Check(state.destroy_count.load() == 0, "idasset.p1.adopt.lease_release_keeps_slot",
                  "仅释放租约（槽仍持有修订）不触发 destroy");
            Check(static_cast<bool>(assets.unload(handle)), "idasset.p1.adopt.unload_ok",
                  "卸载 adopt 槽位成功");
            Check(state.destroy_count.load() == 1 && state.destroy_on_owner.load()
                      && !state.destroy_off_owner.load(),
                  "idasset.p1.adopt.destroy_exactly_once_on_owner",
                  "卸载销毁修订时外部 destroy 恰好调用一次且在 owner 线程");
        }

        // 校验失败回滚：adopt 后 validate 失败 → destroy 恰好一次
        state.reset();
        state.fail_validate = true;
        CheckErrorOf(assets.load_memory_as(as_bytes(input.data(), input.size()),
                         "id.blob", "default", SelectOptions{ .format_key = "adopt.bin" }, LoadOptions{}),
                     AssetError::InvalidData,
                     "idasset.p1.adopt.validate_failure_rejected", "validate 失败 → InvalidData");
        Check(state.destroy_count.load() == 1 && state.destroy_on_owner.load(),
              "idasset.p1.adopt.validate_failure_destroy_once",
              "validate 失败回滚在 owner 线程恰好调用一次外部 destroy");

        // 错误对齐：adopt_payload 返回非 None 时所有权不转移，调用方自行释放，destroy 计数为 0
        state.reset();
        state.misalign_adopt = true;
        CheckErrorOf(assets.load_memory_as(as_bytes(input.data(), input.size()),
                         "id.blob", "default", SelectOptions{ .format_key = "adopt.bin" }, LoadOptions{}),
                     AssetError::InvalidData,
                     "idasset.p1.adopt.misaligned_adopt_rejected",
                     "adopt_payload 收到未按 16 字节对齐的数据 → InvalidData");
        Check(state.parse_count.load() == 1 && state.destroy_count.load() == 0,
              "idasset.p1.adopt.misaligned_ownership_not_transferred",
              "adopt_payload 返回非 None 时不接管所有权，destroy 回调未被调用");

        // set_payload 对齐低于要求同样拒绝，不触发任何 destroy
        state.reset();
        state.wrong_set_alignment = true;
        CheckErrorOf(assets.load_memory_as(as_bytes(input.data(), input.size()),
                         "id.blob", "default", SelectOptions{ .format_key = "adopt.bin" }, LoadOptions{}),
                     AssetError::InvalidData,
                     "idasset.p1.adopt.set_payload_low_alignment_rejected",
                     "set_payload 对齐低于请求默认对齐 → InvalidData");
        Check(state.destroy_count.load() == 0, "idasset.p1.adopt.set_payload_no_destroy",
              "set_payload 路径不涉及外部 destroy");

        // 提交失败回滚：adopt 成功后槽容量耗尽（提交失败）→ destroy 恰好一次且无槽位发布
        end_session_checked("idasset.p1.adopt.session_end");
        if (!begin_or_skip("idasset.p1.adopt.capacity.session"))
        {
            return;
        }
        AdoptState capacity_state{};
        AssetManager& capacity_assets = AssetManager::instance();
        ID::Asset::ManagerConfig config{};
        config.max_slots_per_type = 1;
        Check(static_cast<bool>(capacity_assets.configure(config)), "idasset.p1.adopt.capacity_configure_ok",
              "配置每类型槽上限 1");
        CodecDesc capacity_codec = codec;
        capacity_codec.user = &capacity_state;
        Check(static_cast<bool>(capacity_assets.register_codec(capacity_codec)),
              "idasset.p1.adopt.capacity_codec_ok", "干净会话注册 adopt codec 成功");
        auto first = capacity_assets.load_memory_as(as_bytes(input.data(), input.size()),
            "id.blob", "default", SelectOptions{ .format_key = "adopt.bin" }, LoadOptions{});
        Check(static_cast<bool>(first), "idasset.p1.adopt.capacity_first_load_ok",
              "前置：第一个 adopt 槽位占用唯一槽容量");
        if (first)
        {
            first.value().reset();
        }
        Check(capacity_state.destroy_count.load() == 0, "idasset.p1.adopt.capacity_first_live",
              "第一个槽位仍占用槽容量，其外部 owner 尚未释放");
        capacity_state.reset();     // 清计数不影响已发布槽位；该槽位将在本会话关闭时销毁
        CheckErrorOf(capacity_assets.load_memory_as(as_bytes(input.data(), input.size()),
                         "id.blob", "default", SelectOptions{ .format_key = "adopt.bin" }, LoadOptions{}),
                     AssetError::CapacityExceeded,
                     "idasset.p1.adopt.capacity_exceeded_rejected",
                     "槽容量耗尽 → CapacityExceeded");
        Check(capacity_state.parse_count.load() == 1 && capacity_state.destroy_count.load() == 1
                  && capacity_state.destroy_on_owner.load(),
              "idasset.p1.adopt.capacity_failure_destroy_once",
              "adopt 成功后提交失败回滚：外部 destroy 在 owner 线程恰好调用一次");
        // 源码预算拒绝 adopt 时不转移所有权：ManagerConfig.max_resident_bytes 限制单次来源预算
        end_session_checked("idasset.p1.adopt.capacity.session_end");
        if (!begin_or_skip("idasset.p1.adopt.source_budget.session"))
        {
            return;
        }
        AdoptState budget_state{};
        AssetManager& budget_assets = AssetManager::instance();
        ID::Asset::ManagerConfig small_config{};
        small_config.max_resident_bytes = 4;
        Check(static_cast<bool>(budget_assets.configure(small_config)),
              "idasset.p1.adopt.source_budget_configure_ok", "配置驻留上限 4 字节");
        CodecDesc budget_codec = codec;
        budget_codec.user = &budget_state;
        Check(static_cast<bool>(budget_assets.register_codec(budget_codec)),
              "idasset.p1.adopt.source_budget_codec_ok", "注册 adopt codec 成功");
        CheckErrorOf(budget_assets.load_memory_as(as_bytes(input.data(), 2),
                         "id.blob", "default", SelectOptions{ .format_key = "adopt.bin" }, LoadOptions{}),
                     AssetError::OutOfBudget,
                     "idasset.p1.adopt.source_budget_exceeded_rejected",
                     "单次来源预算 4 字节 < adopt 的 16 字节载荷 → OutOfBudget");
        Check(budget_state.parse_count.load() == 1 && budget_state.destroy_count.load() == 0,
              "idasset.p1.adopt.source_budget_ownership_not_transferred",
              "adopt_payload 因载荷超预算返回非 None：所有权不转移、destroy 计数为 0");
        end_session_checked("idasset.p1.adopt.source_budget.session_end");
    }
} // namespace

namespace ID::Bench
{
    void IdAssetP1CorrectnessTest() noexcept
    {
        ReportLine("config (IDAsset P1): 被测对象 = IDAS v1 黄金字节/CRC/损坏、运行时注册完整文件、静态策略、"
                   "通用 CPU 负载 owner/destroy 与对齐；只经公开接口断言，夹具在构建临时目录运行时生成");
        ReportLine("config (IDAsset P1): 覆盖 = 黄金字节逐字节比对 + CRC-32 标准向量 + 头/块表/CRC/版本/保留位/"
                   "未知必需块/类型与布局错配反例 + game.weapon 运行时注册校验与自定义完整文件（非 IDAS）+ "
                   "错布局/格式冲突 + 静态策略 probe/缓存分离/对齐负例 + owner destroy 计数/失败回滚 + "
                   "失败保存保留旧文件");
        ReportLine("config (IDAsset P1): 未实现能力（仅覆盖 IDAS 载荷的 codec、压缩块、持久 AssetId/依赖图）"
                   "不设用例、不记 Skip/Uncovered");

        CaseIdasGoldenAndCorruption();
        CaseRuntimeGameWeapon();
        CaseStaticPolicy();
        CaseOwnerAdoptAndCallbacks();
    }
} // namespace ID::Bench
