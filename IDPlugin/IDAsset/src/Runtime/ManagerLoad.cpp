#include "IDAsset/Runtime/AssetManager.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <span>
#include <string_view>

#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Runtime/AssetByteLease.hpp"
#include "Registry/BuiltinFormats.hpp"
#include "Registry/CodecBridge.hpp"
#include "Registry/MediaBuiltins.hpp"
#include "Registry/Registry.hpp"
#include "Runtime/Async/StageApi.hpp"
#include "Runtime/Cache.hpp"
#include "Runtime/HandleBits.hpp"
#include "Runtime/ManagerState.hpp"
#include "Storage/FileSource.hpp"
#include "Storage/Idas.hpp"
#include "Storage/PathPolicy.hpp"
#include "Types/TextValidate.hpp"

/**
 *  IDAsset 内部：配置、挂载、冻结与加载（文件 / 内存两条来源共用同一受检提交路径）。
 *
 *  不变量：
 *  1. 生命周期检查顺序固定：未初始化 → NotInitialized；Draining → Busy；之后才冻结注册表与检查参数；
 *  2. `configure` / `mount` / `register_*` 只在 `start()` 之前允许；`load` / `load_memory` / `load_as`
 *     进入时隐式执行冻结步骤（与 `start()` 同一步骤，无论该次加载成功与否）；
 *  3. 选路顺序固定：显式 format_key → IDAS 容器标识 → 扩展名候选 + 有界前缀探测 → 唯一匹配；
 *     内置格式的探测把有界前缀与输入总长度交给私有判定：结构/强标识证据优先于 glTF JSON 的弱 `{` 标识，
 *     带 `.obj`/`.stl` 的唯一内置默认候选在前缀不足时交给完整解析器，有反证或多候选时不回退；
 *     内置 Blob/Text 在既非 IDAS 也无注册 codec 匹配时回退到原样源读取；明确标识冲突返回
 *     AmbiguousFormat，不偷偷回退；
 *  4. 文件来源按 (规范绝对路径, 输入指纹, 类型/布局/格式/variant/完整 LoadOptions/codec 身份与版本)
 *     缓存；命中时校验槽仍存活且代数一致后直接追加强引用；内存来源不去重；
 *  5. 成功路径经 `Detail::commit_revision` 一次提交；失败路径释放输入缓冲、暂存载荷与外部 owner，
 *     不产生可见槽位。
 */

namespace ID::Asset
{
    namespace
    {
        // 生效的单次来源字节上限：配置上限、剩余驻留预算与请求选项取最小
        std::size_t effective_source_budget(const Detail::ManagerState& state, std::size_t option_max_bytes) noexcept
        {
            std::size_t cap = state.max_source_bytes;
            const std::size_t remaining = (state.resident_bytes <= state.max_resident_bytes)
                ? (state.max_resident_bytes - state.resident_bytes)
                : 0;
            if (remaining < cap)
            {
                cap = remaining;
            }
            if (option_max_bytes != 0 && option_max_bytes < cap)
            {
                cap = option_max_bytes;
            }
            return cap;
        }

        void set_commit_error_text(const char* capacity_message, const char* budget_message, AssetError error) noexcept
        {
            if (error == AssetError::CapacityExceeded)
            {
                Detail::set_error_text(capacity_message);
            }
            else if (error == AssetError::InvalidData)
            {
                Detail::set_error_text("ID::Asset::AssetManager: 类型编号或数据非法");
            }
            else
            {
                Detail::set_error_text(budget_message);
            }
        }

        void set_selection_error_text(AssetError error, const char* context) noexcept
        {
            if (error == AssetError::UnknownFormat)
            {
                Detail::set_error_text("ID::Asset::AssetManager: 没有可用格式（UnknownFormat）");
            }
            else if (error == AssetError::AmbiguousFormat)
            {
                Detail::set_error_text("ID::Asset::AssetManager: 格式匹配歧义或明确标识冲突（AmbiguousFormat）");
            }
            else if (error == AssetError::UnsupportedOperation)
            {
                Detail::set_error_text("ID::Asset::AssetManager: 该格式/操作当前不支持（UnsupportedOperation）");
            }
            else if (error == AssetError::UnsupportedVersion)
            {
                Detail::set_error_text("ID::Asset::AssetManager: 格式或载荷版本不受支持（UnsupportedVersion）");
            }
            else if (error == AssetError::TypeMismatch)
            {
                Detail::set_error_text("ID::Asset::AssetManager: 数据类型与请求不一致（TypeMismatch）");
            }
            else if (error == AssetError::LayoutMismatch)
            {
                Detail::set_error_text("ID::Asset::AssetManager: 数据布局与请求不一致（LayoutMismatch）");
            }
            else
            {
                Detail::set_error_text(context);
            }
        }

        struct FileBufferGuard
        {
            std::byte* bytes = nullptr;

            ~FileBufferGuard()
            {
                delete[] bytes;
            }
        };

        std::uint64_t compute_fingerprint(ByteView input) noexcept
        {
            std::uint64_t hash = 14695981039346656037ull;
            if (input.data != nullptr)
            {
                for (std::size_t index = 0; index < input.size; ++index)
                {
                    hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(input.data[index]));
                    hash *= 1099511628211ull;
                }
            }
            return hash;
        }

        // 取最后一个路径组件的扩展名并归一为小写；非法字符或超长时视为无扩展名
        std::string_view extract_extension(std::string_view relative_path, char* out, std::size_t capacity) noexcept
        {
            if (out == nullptr || capacity == 0)
            {
                return {};
            }
            std::size_t segment_begin = 0;
            for (std::size_t index = 0; index < relative_path.size(); ++index)
            {
                const char ch = relative_path[index];
                if (ch == '/' || ch == '\\')
                {
                    segment_begin = index + 1u;
                }
            }
            if (segment_begin >= relative_path.size())
            {
                return {};
            }
            std::size_t dot_index = relative_path.size();
            for (std::size_t index = relative_path.size(); index > segment_begin; --index)
            {
                if (relative_path[index - 1u] == '.')
                {
                    dot_index = index - 1u;
                    break;
                }
            }
            if (dot_index == relative_path.size() || dot_index == segment_begin)
            {
                return {};
            }
            const std::string_view extension = relative_path.substr(dot_index + 1u);
            if (extension.empty() || extension.size() >= capacity || extension.size() > kMaxExtensionBytes)
            {
                return {};
            }
            for (const char ch : extension)
            {
                const bool is_alnum = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
                    || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
                if (!is_alnum)
                {
                    return {};
                }
            }
            for (std::size_t index = 0; index < extension.size(); ++index)
            {
                char ch = extension[index];
                if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
                out[index] = ch;
            }
            out[extension.size()] = '\0';
            return std::string_view(out, extension.size());
        }

        std::string_view build_canonical_source_path(const Detail::MountEntry& mount, std::string_view relative_path,
                                                     char* out, std::size_t capacity) noexcept
        {
            if (out == nullptr || capacity == 0)
            {
                return {};
            }
            const std::size_t root_length = mount.length;
            const bool need_separator = root_length == 0 || (mount.path[root_length - 1u] != '/'
                && mount.path[root_length - 1u] != '\\');
            if (root_length + (need_separator ? 1u : 0u) + relative_path.size() >= capacity)
            {
                return {};
            }
            std::memcpy(out, mount.path, root_length);
            std::size_t cursor = root_length;
            if (need_separator)
            {
                out[cursor] = '/';
                ++cursor;
            }
            for (const char ch : relative_path)
            {
                out[cursor] = ch == '\\' ? '/' : ch;
                ++cursor;
            }
            out[cursor] = '\0';
            return std::string_view(out, cursor);
        }

        bool is_builtin_type_key(std::string_view type_key) noexcept
        {
            return type_key == kTypeKeyBlob || type_key == kTypeKeyText;
        }

        struct ResolvedSelection
        {
            enum class Source : std::uint8_t
            {
                None = 0,
                Policy,
                Registered,
                BuiltinIdas,
                BuiltinRaw,
            };

            Source              source          = Source::None;
            std::string_view    type_key{};
            std::string_view    layout_key{};
            std::string_view    format_key{};
            std::string_view    codec_id{};
            std::string_view    extension{};
            std::uint32_t       codec_version   = 0;
            std::uint32_t       schema_version  = 0;
            std::size_t         codec_alignment = 1;
            bool                is_full_file    = true;
            bool                is_thread_safe  = false;
            void*               user            = nullptr;
            ProbeFn             probe           = nullptr;
            ParseFn             parse           = nullptr;
            DeserializeFn       deserialize     = nullptr;
            SerializeFn         serialize       = nullptr;
            ValidateFn          validate        = nullptr;
        };

        struct SelectionInput
        {
            std::string_view    relative_path{};
            std::string_view    extension{};
            ByteView            input{};
            std::uint32_t       type_code       = 0;
            std::uint16_t       layout_index    = 0;
            std::uint32_t       view_version    = 0;
            std::string_view    type_key{};
            std::string_view    layout_key{};
            const CodecDesc*    policy_codec    = nullptr;
            SelectOptions       select{};
            bool                is_memory       = false;
            bool                allow_owner_only_callbacks = true;
        };

        AssetError validate_policy_codec(const CodecDesc& desc) noexcept
        {
            if (!is_valid_key(desc.type_key) || !is_valid_key(desc.layout_key) || !is_valid_key(desc.format_key)
                || !is_valid_key(desc.codec_id))
            {
                return AssetError::InvalidData;
            }
            if (desc.codec_version == 0 || desc.schema_version == 0
                || !is_valid_payload_alignment(desc.alignment))
            {
                return AssetError::InvalidData;
            }
            if (!desc.is_full_file)
            {
                return AssetError::UnsupportedOperation;
            }
            if (desc.format_key == kFormatKeyIdasV1 || desc.format_key == kFormatKeyRawV1
                || desc.codec_id == kBuiltinIdasCodecId || desc.codec_id == kBuiltinRawCodecId)
            {
                return AssetError::InvalidData;
            }
            if (!desc.extension.empty() && !is_valid_extension(desc.extension))
            {
                return AssetError::InvalidData;
            }
            if (desc.probe == nullptr && desc.parse == nullptr && desc.deserialize == nullptr
                && desc.serialize == nullptr)
            {
                return AssetError::InvalidData;
            }
            return AssetError::None;
        }

        void fill_from_codec_desc(ResolvedSelection& out, const CodecDesc& desc, ResolvedSelection::Source source) noexcept
        {
            out.source = source;
            out.type_key = desc.type_key;
            out.layout_key = desc.layout_key;
            out.format_key = desc.format_key;
            out.codec_id = desc.codec_id;
            out.extension = desc.extension;
            out.codec_version = desc.codec_version;
            out.schema_version = desc.schema_version;
            out.codec_alignment = desc.alignment;
            out.is_full_file = desc.is_full_file;
            out.is_thread_safe = desc.is_thread_safe;
            out.user = desc.user;
            out.probe = desc.probe;
            out.parse = desc.parse;
            out.deserialize = desc.deserialize;
            out.serialize = desc.serialize;
            out.validate = desc.validate;
        }

        void fill_from_codec_record(ResolvedSelection& out, const Detail::CodecRecord& record) noexcept
        {
            out.source = ResolvedSelection::Source::Registered;
            out.type_key = Detail::record_text(record.type_key);
            out.layout_key = Detail::record_text(record.layout_key);
            out.format_key = Detail::record_text(record.format_key);
            out.codec_id = Detail::record_text(record.codec_id);
            out.extension = Detail::record_text(record.extension);
            out.codec_version = record.codec_version;
            out.schema_version = record.schema_version;
            out.codec_alignment = record.alignment;
            out.is_full_file = record.is_full_file;
            out.is_thread_safe = record.is_thread_safe;
            out.user = record.user;
            out.probe = record.probe;
            out.parse = record.parse;
            out.deserialize = record.deserialize;
            out.serialize = record.serialize;
            out.validate = record.validate;
        }

        AssetError resolve_codec(const Detail::ManagerState& state, const SelectionInput& input,
                                 ResolvedSelection& out) noexcept
        {
            out = ResolvedSelection{};
            if (!is_valid_variant(input.select.variant))
            {
                return AssetError::InvalidData;
            }
            if (!input.select.format_key.empty() && !is_valid_key(input.select.format_key))
            {
                return AssetError::InvalidData;
            }

            // 静态策略路径：不查注册表，直接按策略描述与显式格式校验
            if (input.policy_codec != nullptr)
            {
                const CodecDesc& policy = *input.policy_codec;
                const AssetError policy_error = validate_policy_codec(policy);
                if (policy_error != AssetError::None)
                {
                    return policy_error;
                }
                if (!input.allow_owner_only_callbacks && !policy.is_thread_safe)
                {
                    return AssetError::UnsupportedOperation;    // 默认 OwnerThreadOnly：工作线程显式拒绝
                }
                if (!input.select.format_key.empty() && input.select.format_key != policy.format_key)
                {
                    return AssetError::UnknownFormat;
                }
                if (Detail::has_idas_magic(input.input))
                {
                    return AssetError::AmbiguousFormat;     // 明确 IDAS 标识与自定义完整格式冲突
                }
                fill_from_codec_desc(out, policy, ResolvedSelection::Source::Policy);
                return AssetError::None;
            }

            if (input.type_key.empty() || input.layout_key.empty())
            {
                return AssetError::UnknownFormat;
            }

            // 显式格式请求优先
            if (!input.select.format_key.empty())
            {
                if (input.select.format_key == kFormatKeyIdasV1)
                {
                    const std::string_view builtin_format = Detail::builtin_idas_format_key(input.type_key);
                    if (!builtin_format.empty())
                    {
                        // Mesh / Model / Material：默认与显式 idas.v1 都走内置载荷 codec（从数据模型重编码）
                        if (input.layout_key != kLayoutKeyDefault)
                        {
                            return AssetError::LayoutMismatch;
                        }
                        if (!Detail::has_idas_magic(input.input))
                        {
                            return AssetError::InvalidData;     // 显式要求 IDAS 但输入没有 IDAS 标识
                        }
                        const Detail::CodecRecord* record = state.registry != nullptr
                            ? Detail::find_codec(*state.registry, input.type_key, input.layout_key, builtin_format)
                            : nullptr;
                        if (record == nullptr || (record->deserialize == nullptr && record->parse == nullptr))
                        {
                            return AssetError::UnknownFormat;
                        }
                        fill_from_codec_record(out, *record);
                        return AssetError::None;
                    }
                    if (!is_builtin_type_key(input.type_key) && !Detail::is_media_type_key(input.type_key))
                    {
                        return AssetError::UnsupportedOperation;
                    }
                    if (!Detail::has_idas_magic(input.input))
                    {
                        return AssetError::InvalidData;         // 显式要求 IDAS 但输入没有 IDAS 标识
                    }
                    out.source = ResolvedSelection::Source::BuiltinIdas;
                    out.type_key = input.type_key;
                    out.layout_key = input.layout_key;
                    out.format_key = kFormatKeyIdasV1;
                    out.codec_id = kBuiltinIdasCodecId;
                    out.codec_version = kBuiltinIdasCodecVersion;
                    out.schema_version = kBuiltinSchemaVersion;
                    out.codec_alignment = 1;
                    out.is_full_file = false;
                    out.is_thread_safe = true;
                    return AssetError::None;
                }
                if (input.select.format_key == kFormatKeyRawV1)
                {
                    if (!(input.type_key == kTypeKeyBlob || input.type_key == kTypeKeyText)
                        || input.layout_key != kLayoutKeyDefault)
                    {
                        return AssetError::UnsupportedOperation;    // 原始读取只覆盖 Blob/Text 的默认布局
                    }
                    if (Detail::has_idas_magic(input.input))
                    {
                        return AssetError::AmbiguousFormat;     // 显式 raw.v1 与 IDAS 标识冲突
                    }
                    out.source = ResolvedSelection::Source::BuiltinRaw;
                    out.type_key = input.type_key;
                    out.layout_key = input.layout_key;
                    out.format_key = kFormatKeyRawV1;
                    out.codec_id = kBuiltinRawCodecId;
                    out.codec_version = kBuiltinRawCodecVersion;
                    out.schema_version = kBuiltinSchemaVersion;
                    out.codec_alignment = 1;
                    out.is_full_file = false;
                    out.is_thread_safe = true;
                    return AssetError::None;
                }

                const Detail::CodecRecord* record = state.registry != nullptr
                    ? Detail::find_codec(*state.registry, input.type_key, input.layout_key, input.select.format_key)
                    : nullptr;
                if (record == nullptr)
                {
                    return AssetError::UnknownFormat;
                }
                if (Detail::has_idas_magic(input.input)
                    && !Detail::is_builtin_idas_codec(Detail::record_text(record->codec_id)))
                {
                    return AssetError::AmbiguousFormat;     // 自定义完整文件格式与 IDAS 标识冲突
                }
                fill_from_codec_record(out, *record);
                if (out.parse == nullptr && out.deserialize == nullptr)
                {
                    return AssetError::UnsupportedOperation;
                }
                return AssetError::None;
            }

            // 无显式格式：IDAS 容器标识优先
            if (Detail::has_idas_magic(input.input))
            {
                // 扩展名候选若命中自定义 codec，则与 IDAS 标识冲突
                if (!input.extension.empty() && state.registry != nullptr)
                {
                    for (std::uint32_t index = 0; index < state.registry->codec_count; ++index)
                    {
                        const Detail::CodecRecord& record = state.registry->codecs[index];
                        if (!record.used)
                        {
                            continue;
                        }
                        if (Detail::record_text(record.type_key) != input.type_key
                            || Detail::record_text(record.layout_key) != input.layout_key)
                        {
                            continue;
                        }
                        if (!Detail::record_text(record.extension).empty()
                            && Detail::record_text(record.extension) == input.extension)
                        {
                            return AssetError::AmbiguousFormat;
                        }
                    }
                }

                // 内置 Mesh / Model / Material 的默认持久格式是 IDAS 容器封装的载荷格式，由对应内置 codec 解码
                const std::string_view builtin_format = Detail::builtin_idas_format_key(input.type_key);
                if (!builtin_format.empty())
                {
                    if (input.layout_key != kLayoutKeyDefault || state.registry == nullptr)
                    {
                        return AssetError::LayoutMismatch;
                    }
                    const Detail::CodecRecord* record = Detail::find_codec(*state.registry, input.type_key,
                                                                           input.layout_key, builtin_format);
                    if (record == nullptr || (record->deserialize == nullptr && record->parse == nullptr))
                    {
                        return AssetError::UnknownFormat;
                    }
                    fill_from_codec_record(out, *record);
                    return AssetError::None;
                }

                out.source = ResolvedSelection::Source::BuiltinIdas;
                out.type_key = input.type_key;
                out.layout_key = input.layout_key;
                out.format_key = kFormatKeyIdasV1;
                out.codec_id = kBuiltinIdasCodecId;
                out.codec_version = kBuiltinIdasCodecVersion;
                out.schema_version = kBuiltinSchemaVersion;
                out.codec_alignment = 1;
                out.is_full_file = false;
                out.is_thread_safe = true;
                return AssetError::None;
            }

            // 扩展名候选 + 有界探测
            const Detail::CodecRecord* candidates[kMaxRegisteredCodecs] = {};
            std::uint32_t candidate_count = 0;
            bool is_extension_candidate = false;
            if (state.registry != nullptr)
            {
                for (std::uint32_t index = 0; index < state.registry->codec_count; ++index)
                {
                    const Detail::CodecRecord& record = state.registry->codecs[index];
                    if (!record.used)
                    {
                        continue;
                    }
                    if (Detail::record_text(record.type_key) != input.type_key
                        || Detail::record_text(record.layout_key) != input.layout_key)
                    {
                        continue;
                    }
                    const std::string_view record_extension = Detail::record_text(record.extension);
                    if (!input.extension.empty() && !record_extension.empty() && record_extension == input.extension)
                    {
                        if (candidate_count < kMaxRegisteredCodecs)
                        {
                            candidates[candidate_count] = &record;
                            ++candidate_count;
                        }
                    }
                }
                is_extension_candidate = candidate_count > 0;
                if (candidate_count == 0)
                {
                    const bool allow_any_extension = input.extension.empty();
                    for (std::uint32_t index = 0; index < state.registry->codec_count; ++index)
                    {
                        const Detail::CodecRecord& record = state.registry->codecs[index];
                        if (!record.used)
                        {
                            continue;
                        }
                        if (Detail::record_text(record.type_key) != input.type_key
                            || Detail::record_text(record.layout_key) != input.layout_key)
                        {
                            continue;
                        }
                        const bool probe_only = Detail::record_text(record.extension).empty()
                            || allow_any_extension;
                        if (probe_only && record.probe != nullptr)
                        {
                            if (candidate_count < kMaxRegisteredCodecs)
                            {
                                candidates[candidate_count] = &record;
                                ++candidate_count;
                            }
                        }
                    }
                }
                if (candidate_count == 0)
                {
                    // 无扩展名匹配、无探测候选时：该类型/布局下唯一可读 codec 视为唯一匹配
                    const Detail::CodecRecord* unique = nullptr;
                    std::uint32_t readable_count = 0;
                    for (std::uint32_t index = 0; index < state.registry->codec_count; ++index)
                    {
                        const Detail::CodecRecord& record = state.registry->codecs[index];
                        if (!record.used)
                        {
                            continue;
                        }
                        if (Detail::record_text(record.type_key) != input.type_key
                            || Detail::record_text(record.layout_key) != input.layout_key)
                        {
                            continue;
                        }
                        if (record.parse == nullptr && record.deserialize == nullptr)
                        {
                            continue;
                        }
                        unique = &record;
                        ++readable_count;
                    }
                    if (readable_count == 1 && unique != nullptr)
                    {
                        if (candidate_count < kMaxRegisteredCodecs)
                        {
                            candidates[candidate_count] = unique;
                            ++candidate_count;
                        }
                    }
                    else if (readable_count > 1)
                    {
                        return AssetError::AmbiguousFormat;
                    }
                }
            }

            if (candidate_count > 0)
            {
                const std::size_t prefix_size = input.input.size < 512u ? input.input.size : 512u;
                const ByteView prefix{ input.input.data, prefix_size };
                const Detail::CodecRecord* strong_match = nullptr;
                std::uint32_t strong_match_count = 0;
                bool strong_match_is_builtin = false;
                const Detail::CodecRecord* weak_match = nullptr;
                std::uint32_t weak_match_count = 0;
                const Detail::CodecRecord* insufficient = nullptr;
                for (std::uint32_t index = 0; index < candidate_count; ++index)
                {
                    const Detail::CodecRecord* record = candidates[index];
                    const std::string_view codec_id = Detail::record_text(record->codec_id);
                    const bool is_builtin_codec = Detail::is_builtin_format_codec_id(codec_id);
                    Detail::BuiltinProbeVerdict verdict = Detail::BuiltinProbeVerdict::Match;
                    if (record->probe != nullptr)
                    {
                        if (!input.allow_owner_only_callbacks && !record->is_thread_safe)
                        {
                            return AssetError::UnsupportedOperation;    // 不在工作线程调用 OwnerThreadOnly probe
                        }
                        // 内置格式走带总长度的私有判定（公开 ProbeFn / CodecDesc ABI 不变）
                        verdict = is_builtin_codec
                            ? Detail::probe_builtin_format_prefix(codec_id, record->probe, prefix, input.input.size)
                            : (record->probe(record->user, prefix) == ProbeResult::Match
                                ? Detail::BuiltinProbeVerdict::Match : Detail::BuiltinProbeVerdict::None);
                    }
                    if (verdict == Detail::BuiltinProbeVerdict::Match)
                    {
                        if (strong_match_count == 0)
                        {
                            strong_match_is_builtin = is_builtin_codec;
                        }
                        strong_match = record;
                        ++strong_match_count;
                    }
                    else if (verdict == Detail::BuiltinProbeVerdict::WeakMatch)
                    {
                        weak_match = record;
                        ++weak_match_count;
                    }
                    else if (verdict == Detail::BuiltinProbeVerdict::None && insufficient == nullptr)
                    {
                        insufficient = record;      // 前缀不足：仅扩展名唯一内置默认候选可交给完整解析器
                    }
                }
                if (strong_match_count > 1)
                {
                    return AssetError::AmbiguousFormat;
                }
                const Detail::CodecRecord* matched = nullptr;
                if (strong_match_count == 1)
                {
                    if (weak_match_count > 0 && !strong_match_is_builtin)
                    {
                        return AssetError::AmbiguousFormat;     // 消费者 probe 与 glTF JSON 的真实声明同时匹配
                    }
                    matched = strong_match;                     // 内置结构证据优先于 glTF JSON 的弱 `{` 标识
                }
                else if (weak_match_count > 1)
                {
                    return AssetError::AmbiguousFormat;
                }
                else if (weak_match_count == 1)
                {
                    matched = weak_match;
                }
                else if (candidate_count == 1 && is_extension_candidate && insufficient != nullptr)
                {
                    // 带 `.obj` / `.stl` 且唯一内置默认候选：前缀不足不拒绝，交给其完整解析器判定；
                    // 有反证（Reject）或多候选时不回退
                    const std::string_view only_codec_id = Detail::record_text(insufficient->codec_id);
                    if (only_codec_id == Detail::kCodecObjV1 || only_codec_id == Detail::kCodecModelObjV1
                        || only_codec_id == Detail::kCodecStlV1)
                    {
                        matched = insufficient;
                    }
                }
                if (matched == nullptr)
                {
                    return AssetError::UnknownFormat;
                }
                fill_from_codec_record(out, *matched);
                if (out.parse == nullptr && out.deserialize == nullptr)
                {
                    return AssetError::UnsupportedOperation;
                }
                return AssetError::None;
            }

            // 内置原始读取回退：仅 Blob/Text 的默认布局
            if (is_builtin_type_key(input.type_key) && input.layout_key == kLayoutKeyDefault)
            {
                out.source = ResolvedSelection::Source::BuiltinRaw;
                out.type_key = input.type_key;
                out.layout_key = input.layout_key;
                out.format_key = kFormatKeyRawV1;
                out.codec_id = kBuiltinRawCodecId;
                out.codec_version = kBuiltinRawCodecVersion;
                out.schema_version = kBuiltinSchemaVersion;
                out.codec_alignment = 1;
                out.is_full_file = false;
                out.is_thread_safe = true;
                return AssetError::None;
            }
            return AssetError::UnknownFormat;
        }

        // 把 canonical 载荷按内置类型策略处理（Blob 原样；Text 校验 UTF-8 并去除单个首部 BOM）
        AssetError apply_builtin_content_policy(std::uint32_t type_code, Detail::PayloadStorage& storage) noexcept
        {
            if (type_code == to_asset_type_uint(AssetType::Text))
            {
                const std::byte* bytes = static_cast<const std::byte*>(storage.data);
                if (!Types::is_valid_utf8(bytes, storage.size))
                {
                    return AssetError::InvalidData;
                }
                const std::size_t bom_length = Types::utf8_bom_length(bytes, storage.size);
                if (bom_length != 0)
                {
                    storage.data = bytes + bom_length;
                    storage.size -= bom_length;
                }
            }
            return AssetError::None;
        }

        AssetError materialize_payload(const ResolvedSelection& codec, ByteView input, bool is_memory,
            std::string_view relative_path, SelectOptions select, std::uint32_t type_code,
            std::string_view layout_key, std::size_t layout_alignment, std::size_t payload_budget,
            bool allow_owner_only_callbacks, Detail::PayloadStorage& out) noexcept
        {
            out = Detail::PayloadStorage{};
            const std::size_t required_alignment = layout_alignment > codec.codec_alignment
                ? layout_alignment : codec.codec_alignment;
            if (!is_valid_payload_alignment(required_alignment))
            {
                return AssetError::InvalidData;
            }

            if (codec.source == ResolvedSelection::Source::BuiltinRaw)
            {
                const std::byte* data = input.data;
                std::size_t size = input.size;
                if (type_code == to_asset_type_uint(AssetType::Text))
                {
                    if (!Types::is_valid_utf8(data, size))
                    {
                        return AssetError::InvalidData;
                    }
                    const std::size_t bom_length = Types::utf8_bom_length(data, size);
                    if (bom_length != 0)
                    {
                        data += bom_length;
                        size -= bom_length;
                    }
                }
                if (size == 0)
                {
                    data = nullptr;
                }
                return Detail::copy_payload_storage(data, size, required_alignment, out);
            }

            if (codec.source == ResolvedSelection::Source::BuiltinIdas)
            {
                Detail::IdasDecoded decoded{};
                const AssetError decode_error = Detail::decode_idas_default_file(input, decoded);
                if (decode_error != AssetError::None)
                {
                    return decode_error;
                }
                if (Detail::meta_text(decoded.meta.type_key) != codec.type_key)
                {
                    return AssetError::TypeMismatch;
                }
                if (Detail::meta_text(decoded.meta.layout_key) != layout_key)
                {
                    return AssetError::LayoutMismatch;
                }
                if (Detail::meta_text(decoded.meta.format_key) != codec.format_key)
                {
                    return AssetError::UnknownFormat;
                }
                if (codec.type_key != kTypeKeyBlob && codec.type_key != kTypeKeyText
                    && !Detail::is_media_type_key(codec.type_key))
                {
                    return AssetError::UnsupportedOperation;
                }
                if (layout_key != kLayoutKeyDefault)
                {
                    return AssetError::UnsupportedOperation;
                }
                if (codec.type_key != kTypeKeyBlob && codec.type_key != kTypeKeyText)
                {
                    // 媒体类型：IDAS 读路径与媒体 codec 的 validate 共用同一严格规范载荷校验
                    const AssetError payload_error = Detail::media_validate_canonical_payload(type_code,
                                                                                               decoded.payload);
                    if (payload_error != AssetError::None)
                    {
                        return payload_error;
                    }
                }
                Detail::PayloadStorage copied{};
                const std::byte* payload_data = decoded.payload.size > 0 ? decoded.payload.data : nullptr;
                AssetError error = Detail::copy_payload_storage(payload_data, decoded.payload.size,
                    required_alignment, copied);
                if (error != AssetError::None)
                {
                    return error;
                }
                error = apply_builtin_content_policy(type_code, copied);
                if (error != AssetError::None)
                {
                    Detail::release_payload_storage(copied);
                    return error;
                }
                out = copied;
                return AssetError::None;
            }

            // 静态策略 / 运行时注册 codec 的完整文件回调
            const bool can_deserialize = codec.deserialize != nullptr;
            const bool can_parse = codec.parse != nullptr;
            if (!can_deserialize && !can_parse)
            {
                return AssetError::UnsupportedOperation;
            }
            if (!allow_owner_only_callbacks && !codec.is_thread_safe)
            {
                return AssetError::UnsupportedOperation;    // 默认 OwnerThreadOnly：工作线程显式拒绝
            }

            ImportContext context{};
            context.input = input;
            context.source_path = is_memory ? std::string_view{} : relative_path;
            context.type_key = codec.type_key;
            context.layout_key = codec.layout_key;
            context.format_key = codec.format_key;
            context.variant = select.variant;
            context.codec_id = codec.codec_id;
            context.codec_version = codec.codec_version;
            context.schema_version = codec.schema_version;
            context.is_memory = is_memory;

            Detail::BuilderState builder_state{};
            builder_state.required_alignment = required_alignment;
            builder_state.max_payload_bytes = payload_budget;       // 先限额再分配
            AssetBuilder builder = Detail::CodecBridgeAccess::make_builder(builder_state);
            const AssetError callback_error = can_deserialize
                ? codec.deserialize(codec.user, context, builder)
                : codec.parse(codec.user, context, builder);
            if (callback_error != AssetError::None)
            {
                if (builder_state.has_payload)
                {
                    Detail::release_payload_storage(builder_state.storage);
                }
                return callback_error;
            }
            if (!builder_state.has_payload)
            {
                return AssetError::InvalidData;
            }
            if (builder_state.storage.size > 0 && builder_state.storage.data == nullptr)
            {
                Detail::release_payload_storage(builder_state.storage);
                return AssetError::InvalidData;
            }
            if (codec.validate != nullptr)
            {
                const AssetError validate_error = codec.validate(codec.user,
                    PayloadView{ builder_state.storage.data, builder_state.storage.size });
                if (validate_error != AssetError::None)
                {
                    Detail::release_payload_storage(builder_state.storage);
                    return validate_error;
                }
            }
            const AssetError content_error = apply_builtin_content_policy(type_code, builder_state.storage);
            if (content_error != AssetError::None)
            {
                Detail::release_payload_storage(builder_state.storage);
                return content_error;
            }
            out = builder_state.storage;
            builder_state.storage = Detail::PayloadStorage{};
            builder_state.has_payload = false;
            return AssetError::None;
        }

        bool resolve_registry_keys(const Detail::ManagerState& state, std::uint32_t type_code,
            std::uint16_t layout_index, std::string_view& out_type_key, std::string_view& out_layout_key,
            std::size_t& out_layout_alignment, AssetError& out_error) noexcept
        {
            out_error = AssetError::None;
            out_type_key = {};
            out_layout_key = {};
            out_layout_alignment = 1;
            if (state.registry == nullptr)
            {
                out_error = AssetError::UnknownFormat;
                return false;
            }
            const Detail::TypeRecord* type = Detail::find_type_by_code(*state.registry, type_code);
            if (type == nullptr)
            {
                out_error = AssetError::UnknownFormat;
                return false;
            }
            const Detail::LayoutRecord* layout = Detail::find_layout_by_index(*type, layout_index);
            if (layout == nullptr)
            {
                out_error = AssetError::LayoutMismatch;
                return false;
            }
            out_type_key = Detail::record_text(type->type_key);
            out_layout_key = Detail::record_text(layout->layout_key);
            out_layout_alignment = layout->alignment;
            return true;
        }

        void copy_text_fixed(char* destination, std::size_t capacity, std::string_view text) noexcept
        {
            if (destination == nullptr || capacity == 0)
            {
                return;
            }
            const std::size_t length = text.size() < capacity - 1u ? text.size() : capacity - 1u;
            if (length > 0 && text.data() != nullptr)
            {
                std::memcpy(destination, text.data(), length);
            }
            destination[length] = '\0';
        }

        // 读取并选路的结果：持有已读入的文件缓冲（析构释放），供同步 load 与 stage_file_payload 共用
        struct FileSelection
        {
            std::byte*          bytes               = nullptr;
            std::size_t         size                = 0;
            std::uint32_t       matched_mount       = 0;
            std::string_view    type_key{};
            std::string_view    layout_key{};
            std::size_t         layout_alignment    = 1;
            ResolvedSelection   codec{};
            char                canonical_path[Storage::kMaxResolvedPathBytes + 2] = {};
            std::uint32_t       canonical_path_length = 0;

            FileSelection() noexcept = default;
            ~FileSelection()
            {
                delete[] bytes;
            }

            FileSelection(const FileSelection&) = delete;
            FileSelection& operator=(const FileSelection&) = delete;
        };

        AssetError read_and_select_file(const Detail::ManagerState& state, std::string_view relative_path,
            SelectOptions select, std::uint32_t type_code, std::uint16_t layout_index, std::uint32_t view_version,
            const CodecDesc* policy_codec, std::size_t source_budget, bool allow_owner_only_callbacks,
            FileSelection& out) noexcept
        {
            if (state.mount_count == 0u)
            {
                return AssetError::IoError;
            }

            Storage::FileReadResult file{};
            std::uint32_t matched_mount = 0;
            bool has_file = false;
            for (std::uint32_t index = 0; index < state.mount_count; ++index)
            {
                const Storage::FileReadResult attempt = Storage::read_bounded_file(state.mounts[index].path,
                                                                                   relative_path, source_budget);
                if (attempt.status == Storage::FileReadStatus::Ok)
                {
                    file = attempt;
                    matched_mount = index;
                    has_file = true;
                    break;
                }
                if (attempt.status == Storage::FileReadStatus::Missing)
                {
                    continue;       // 该挂载根下不存在：继续尝试下一个根
                }
                if (attempt.status == Storage::FileReadStatus::Rejected)
                {
                    return AssetError::InvalidData;
                }
                if (attempt.status == Storage::FileReadStatus::OutOfBudget
                    || attempt.status == Storage::FileReadStatus::OutOfMemory)
                {
                    return AssetError::OutOfBudget;
                }
                return AssetError::IoError;
            }
            if (!has_file)
            {
                return AssetError::IoError;
            }
            out.bytes = file.bytes;
            out.size = file.size;
            out.matched_mount = matched_mount;

            std::string_view type_key{};
            std::string_view layout_key{};
            std::size_t layout_alignment = 1;
            if (policy_codec != nullptr)
            {
                if (!is_valid_type_code(static_cast<AssetTypeUINT>(type_code)))
                {
                    return AssetError::InvalidData;
                }
                type_key = policy_codec->type_key;
                layout_key = policy_codec->layout_key;
                layout_alignment = policy_codec->alignment;
                if (!is_valid_payload_alignment(layout_alignment))
                {
                    return AssetError::InvalidData;
                }
            }
            else
            {
                AssetError key_error = AssetError::None;
                if (!resolve_registry_keys(state, type_code, layout_index, type_key, layout_key, layout_alignment,
                                           key_error))
                {
                    return key_error;
                }
            }
            out.type_key = type_key;
            out.layout_key = layout_key;
            out.layout_alignment = layout_alignment;

            char extension_buffer[64] = {};
            const std::string_view extension = extract_extension(relative_path, extension_buffer,
                                                                 sizeof(extension_buffer));
            SelectionInput selection_input{};
            selection_input.relative_path = relative_path;
            selection_input.extension = extension;
            selection_input.input = ByteView{ out.bytes, out.size };
            selection_input.type_code = type_code;
            selection_input.layout_index = layout_index;
            selection_input.view_version = view_version;
            selection_input.type_key = type_key;
            selection_input.layout_key = layout_key;
            selection_input.policy_codec = policy_codec;
            selection_input.select = select;
            selection_input.is_memory = false;
            selection_input.allow_owner_only_callbacks = allow_owner_only_callbacks;

            ResolvedSelection codec{};
            const AssetError selection_error = resolve_codec(state, selection_input, codec);
            if (selection_error != AssetError::None)
            {
                return selection_error;
            }
            out.codec = codec;

            char canonical_buffer[Storage::kMaxResolvedPathBytes + 2] = {};
            const std::string_view canonical_path = build_canonical_source_path(state.mounts[matched_mount],
                relative_path, canonical_buffer, sizeof(canonical_buffer));
            if (!canonical_path.empty())
            {
                std::memcpy(out.canonical_path, canonical_path.data(), canonical_path.size());
                out.canonical_path[canonical_path.size()] = '\0';
                out.canonical_path_length = static_cast<std::uint32_t>(canonical_path.size());
            }
            return AssetError::None;
        }
    } // namespace

    Result<void> AssetManager::configure(const ManagerConfig& config) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::configure: Manager 未初始化");
            return AssetError::NotInitialized;
        }

        Detail::ManagerState& state = *m_state;
        if (state.is_draining)
        {
            Detail::set_error_text("ID::Asset::AssetManager::configure: 关停进行中（Draining），拒绝配置变更");
            return AssetError::Busy;
        }
        if (state.is_started)
        {
            Detail::set_error_text("ID::Asset::AssetManager::configure: 配置已冻结（start 之后不可变更）");
            return AssetError::Busy;
        }

        const std::uint32_t max_slots = (config.max_slots_per_type == 0)
            ? Detail::kMaxSlotsPerType
            : config.max_slots_per_type;
        if (max_slots > Detail::kMaxSlotsPerType)
        {
            Detail::set_error_text("ID::Asset::AssetManager::configure: max_slots_per_type 超过编码上限");
            return AssetError::InvalidData;
        }

        const std::uint32_t max_generation = (config.max_generation == 0)
            ? kAssetHandleMaxGeneration
            : config.max_generation;
        if (max_generation == 0 || max_generation > kAssetHandleMaxGeneration)
        {
            Detail::set_error_text("ID::Asset::AssetManager::configure: max_generation 超过编码上限");
            return AssetError::InvalidData;
        }

        const std::size_t max_source_bytes = (config.max_source_bytes == 0)
            ? kDefaultMaxSourceBytes
            : config.max_source_bytes;
        const std::size_t max_resident_bytes = (config.max_resident_bytes == 0)
            ? kDefaultMaxResidentBytes
            : config.max_resident_bytes;

        // 全部校验通过后一次写入：没有失败点，重复配置整体覆盖
        state.max_slots_per_type = max_slots;
        state.max_generation = max_generation;
        state.max_source_bytes = max_source_bytes;
        state.max_resident_bytes = max_resident_bytes;
        return Result<void>::success();
    }

    Result<void> AssetManager::mount(std::string_view root_path) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::mount: Manager 未初始化");
            return AssetError::NotInitialized;
        }

        Detail::ManagerState& state = *m_state;
        if (state.is_draining)
        {
            Detail::set_error_text("ID::Asset::AssetManager::mount: 关停进行中（Draining），拒绝挂载");
            return AssetError::Busy;
        }
        if (state.is_started)
        {
            Detail::set_error_text("ID::Asset::AssetManager::mount: 配置已冻结（start 之后不可挂载）");
            return AssetError::Busy;
        }

        if (!Storage::is_valid_mount_root(root_path))
        {
            Detail::set_error_text("ID::Asset::AssetManager::mount: 挂载根必须是非空绝对 UTF-8 路径、不含 NUL 且短于 1024 字节");
            return AssetError::InvalidData;
        }
        if (state.mount_count >= Storage::kMaxMountCount)
        {
            Detail::set_error_text("ID::Asset::AssetManager::mount: 挂载根数量已达上限");
            return AssetError::CapacityExceeded;
        }
        if (!Storage::is_existing_directory(root_path))
        {
            Detail::set_error_text("ID::Asset::AssetManager::mount: 挂载根不存在或不是目录");
            return AssetError::IoError;
        }

        // 长度已校验 (< kMaxMountPathBytes)，一次拷贝入槽位，无失败点
        Detail::MountEntry& entry = state.mounts[state.mount_count];
        std::memcpy(entry.path, root_path.data(), root_path.size());
        entry.path[root_path.size()] = '\0';
        entry.length = static_cast<std::uint32_t>(root_path.size());
        ++state.mount_count;
        return Result<void>::success();
    }

    Result<void> AssetManager::start() noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::start: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        if (m_state->is_draining)
        {
            Detail::set_error_text("ID::Asset::AssetManager::start: 关停进行中（Draining），拒绝启动");
            return AssetError::Busy;
        }

        const AssetError error = Detail::ensure_started_frozen(*m_state);
        if (error != AssetError::None)
        {
            Detail::set_error_text("ID::Asset::AssetManager::start: 注册表冻结失败（扩展 TypeCode 耗尽）");
            return error;
        }
        return Result<void>::success();
    }

    Detail::LoadOutcome AssetManager::load_file(std::string_view relative_path, LoadOptions options,
        SelectOptions select, std::uint32_t type_code, std::uint16_t layout_index, std::uint32_t view_version,
        const CodecDesc* policy_codec) noexcept
    {
        Detail::LoadOutcome outcome{};
        if (m_state == nullptr)
        {
            outcome.error = AssetError::NotInitialized;
            Detail::set_error_text("ID::Asset::AssetManager::load: Manager 未初始化");
            return outcome;
        }

        Detail::ManagerState& state = *m_state;
        if (state.is_draining)
        {
            outcome.error = AssetError::Busy;
            Detail::set_error_text("ID::Asset::AssetManager::load: 关停进行中（Draining），拒绝新加载");
            return outcome;
        }
        if (Detail::is_structural_change_blocked(state))
        {
            outcome.error = AssetError::Busy;
            Detail::set_error_text("ID::Asset::AssetManager::load: 读批次进行中，拒绝结构性变化（同步加载发布）");
            return outcome;
        }

        // 首次加载由所有者线程执行与 start() 相同的冻结步骤（无论本次加载是否成功）
        const AssetError freeze_error = Detail::ensure_started_frozen(state);
        if (freeze_error != AssetError::None)
        {
            outcome.error = freeze_error;
            Detail::set_error_text("ID::Asset::AssetManager::load: 注册表冻结失败（扩展 TypeCode 耗尽）");
            return outcome;
        }

        if (!Storage::is_valid_relative_path(relative_path))
        {
            outcome.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::load: 相对路径违反路径策略或不是合法 UTF-8");
            return outcome;
        }
        if (!is_valid_variant(select.variant))
        {
            outcome.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::load: variant 键非法");
            return outcome;
        }
        if (!select.format_key.empty() && !is_valid_key(select.format_key))
        {
            outcome.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::load: format_key 键非法");
            return outcome;
        }
        if (state.mount_count == 0)
        {
            outcome.error = AssetError::IoError;
            Detail::set_error_text("ID::Asset::AssetManager::load: 尚未挂载任何挂载根");
            return outcome;
        }

        const std::size_t budget = effective_source_budget(state, options.max_bytes);

        // 读取、选路与规范化路径由与 stage_file_payload / reload / 异步共用的同一实现完成
        FileSelection selection;
        const AssetError read_error = read_and_select_file(state, relative_path, select, type_code, layout_index,
            view_version, policy_codec, budget, true, selection);
        if (read_error != AssetError::None)
        {
            outcome.error = read_error;
            if (read_error == AssetError::InvalidData)
            {
                Detail::set_error_text("ID::Asset::AssetManager::load: 路径被策略拒绝或数据非法（InvalidData）");
            }
            else if (read_error == AssetError::IoError)
            {
                Detail::set_error_text("ID::Asset::AssetManager::load: 尚未挂载、文件不存在或读取失败（IoError）");
            }
            else if (read_error == AssetError::OutOfBudget)
            {
                Detail::set_error_text("ID::Asset::AssetManager::load: 文件大小超过单次或驻留字节预算或分配失败（OutOfBudget）");
            }
            else
            {
                set_selection_error_text(read_error, "ID::Asset::AssetManager::load: 类型或布局未注册/没有可用格式");
            }
            return outcome;
        }

        const ByteView input{ selection.bytes, selection.size };
        const std::string_view canonical_path(selection.canonical_path, selection.canonical_path_length);

        Detail::CacheKey cache_key{};
        cache_key.source_path = canonical_path;
        cache_key.type_key = selection.codec.type_key;
        cache_key.layout_key = selection.codec.layout_key;
        cache_key.format_key = selection.codec.format_key;
        cache_key.variant = select.variant;
        cache_key.codec_id = selection.codec.codec_id;
        cache_key.codec_version = selection.codec.codec_version;
        cache_key.type_code = type_code;
        cache_key.layout_index = layout_index;
        cache_key.view_version = view_version;
        cache_key.source_fingerprint = compute_fingerprint(input);
        cache_key.source_size = input.size;
        cache_key.options = options;

        if (!canonical_path.empty())
        {
            const Detail::CacheEntry* hit = Detail::cache_find(state.cache, cache_key);
            if (hit != nullptr)
            {
                Detail::TypePool* pool = (type_code < kTypeCodeCount) ? state.pools[type_code] : nullptr;
                Detail::HotSlot* slot = pool != nullptr ? pool->try_find(hit->slot, hit->generation) : nullptr;
                if (slot != nullptr && slot->revision != nullptr
                    && slot->layout_index == layout_index
                    && slot->revision->view_version == view_version
                    && slot->revision->type_code == type_code)
                {
                    Detail::Revision* revision = slot->revision;
                    revision->strong_count.fetch_add(1u, std::memory_order_relaxed);
                    outcome.handle = AssetHandle{ Detail::pack_handle_bits(type_code, hit->generation, hit->slot) };
                    outcome.payload.revision = revision;
                    outcome.payload.data = revision->data;
                    outcome.payload.size = revision->size;
                    outcome.error = AssetError::None;
                    return outcome;
                }
                Detail::cache_remove_entry(state.cache, hit);
            }
        }

        Detail::PayloadStorage storage{};
        const AssetError materialize_error = materialize_payload(selection.codec, input, false, relative_path, select,
            type_code, selection.layout_key, selection.layout_alignment, budget, true, storage);
        if (materialize_error != AssetError::None)
        {
            outcome.error = materialize_error;
            set_selection_error_text(materialize_error, "ID::Asset::AssetManager::load: 格式内容非法");
            return outcome;
        }

        const Detail::CommitOutcome committed = Detail::commit_revision(state, type_code, layout_index,
            view_version, storage);
        if (committed.error != AssetError::None)
        {
            outcome.error = committed.error;
            set_commit_error_text("ID::Asset::AssetManager::load: 槽容量或代数上限耗尽",
                "ID::Asset::AssetManager::load: 超过字节预算或内部内存分配失败", committed.error);
            return outcome;
        }

        outcome.handle = AssetHandle{ Detail::pack_handle_bits(type_code, committed.generation, committed.slot) };
        outcome.payload = committed.payload;
        outcome.error = AssetError::None;

        if (!canonical_path.empty())
        {
            (void)Detail::cache_insert(state.cache, cache_key, type_code, layout_index, view_version,
                committed.slot, committed.generation);
        }
        return outcome;
    }

    Detail::LoadOutcome AssetManager::load_memory_bytes(std::span<const std::byte> bytes, LoadOptions options,
        SelectOptions select, std::uint32_t type_code, std::uint16_t layout_index, std::uint32_t view_version,
        const CodecDesc* policy_codec) noexcept
    {
        Detail::LoadOutcome outcome{};
        if (m_state == nullptr)
        {
            outcome.error = AssetError::NotInitialized;
            Detail::set_error_text("ID::Asset::AssetManager::load_memory: Manager 未初始化");
            return outcome;
        }

        Detail::ManagerState& state = *m_state;
        if (state.is_draining)
        {
            outcome.error = AssetError::Busy;
            Detail::set_error_text("ID::Asset::AssetManager::load_memory: 关停进行中（Draining），拒绝新加载");
            return outcome;
        }
        if (Detail::is_structural_change_blocked(state))
        {
            outcome.error = AssetError::Busy;
            Detail::set_error_text("ID::Asset::AssetManager::load_memory: 读批次进行中，拒绝结构性变化（发布）");
            return outcome;
        }

        const AssetError freeze_error = Detail::ensure_started_frozen(state);
        if (freeze_error != AssetError::None)
        {
            outcome.error = freeze_error;
            Detail::set_error_text("ID::Asset::AssetManager::load_memory: 注册表冻结失败（扩展 TypeCode 耗尽）");
            return outcome;
        }

        if (!is_valid_variant(select.variant))
        {
            outcome.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::load_memory: variant 键非法");
            return outcome;
        }
        if (!select.format_key.empty() && !is_valid_key(select.format_key))
        {
            outcome.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::load_memory: format_key 键非法");
            return outcome;
        }

        const std::size_t budget = effective_source_budget(state, options.max_bytes);
        if (bytes.size() > budget)
        {
            outcome.error = AssetError::OutOfBudget;
            Detail::set_error_text("ID::Asset::AssetManager::load_memory: 输入字节数超过单次或驻留字节预算");
            return outcome;
        }
        if (bytes.size() > 0 && bytes.data() == nullptr)
        {
            outcome.error = AssetError::InvalidData;
            Detail::set_error_text("ID::Asset::AssetManager::load_memory: 非空长度但数据指针为空");
            return outcome;
        }

        const ByteView input{ bytes.data(), bytes.size() };

        std::string_view type_key{};
        std::string_view layout_key{};
        std::size_t layout_alignment = 1;
        if (policy_codec != nullptr)
        {
            if (!is_valid_type_code(static_cast<AssetTypeUINT>(type_code)))
            {
                outcome.error = AssetError::InvalidData;
                Detail::set_error_text("ID::Asset::AssetManager::load_memory: 静态策略路径的类型编号非法");
                return outcome;
            }
            type_key = policy_codec->type_key;
            layout_key = policy_codec->layout_key;
            layout_alignment = policy_codec->alignment;
            if (!is_valid_payload_alignment(layout_alignment))
            {
                outcome.error = AssetError::InvalidData;
                Detail::set_error_text("ID::Asset::AssetManager::load_memory: 静态策略载荷对齐非法");
                return outcome;
            }
        }
        else
        {
            AssetError key_error = AssetError::None;
            if (!resolve_registry_keys(state, type_code, layout_index, type_key, layout_key, layout_alignment, key_error))
            {
                outcome.error = key_error;
                set_selection_error_text(key_error, "ID::Asset::AssetManager::load_memory: 类型或布局未注册");
                return outcome;
            }
        }

        SelectionInput selection_input{};
        selection_input.relative_path = {};
        selection_input.extension = {};
        selection_input.input = input;
        selection_input.type_code = type_code;
        selection_input.layout_index = layout_index;
        selection_input.view_version = view_version;
        selection_input.type_key = type_key;
        selection_input.layout_key = layout_key;
        selection_input.policy_codec = policy_codec;
        selection_input.select = select;
        selection_input.is_memory = true;
        selection_input.allow_owner_only_callbacks = true;

        ResolvedSelection codec{};
        const AssetError selection_error = resolve_codec(state, selection_input, codec);
        if (selection_error != AssetError::None)
        {
            outcome.error = selection_error;
            set_selection_error_text(selection_error, "ID::Asset::AssetManager::load_memory: 没有可用格式（UnknownFormat）");
            return outcome;
        }

        Detail::PayloadStorage storage{};
        const AssetError materialize_error = materialize_payload(codec, input, true, {}, select,
            type_code, layout_key, layout_alignment, budget, true, storage);
        if (materialize_error != AssetError::None)
        {
            outcome.error = materialize_error;
            set_selection_error_text(materialize_error, "ID::Asset::AssetManager::load_memory: 格式内容非法");
            return outcome;
        }

        const Detail::CommitOutcome committed = Detail::commit_revision(state, type_code, layout_index,
            view_version, storage);
        if (committed.error != AssetError::None)
        {
            outcome.error = committed.error;
            set_commit_error_text("ID::Asset::AssetManager::load_memory: 槽容量或代数上限耗尽",
                "ID::Asset::AssetManager::load_memory: 超过字节预算或内部内存分配失败", committed.error);
            return outcome;
        }

        outcome.handle = AssetHandle{ Detail::pack_handle_bits(type_code, committed.generation, committed.slot) };
        outcome.payload = committed.payload;
        outcome.error = AssetError::None;
        return outcome;
    }

    Result<AssetByteLease> AssetManager::load_as(std::string_view relative_path, std::string_view type_key,
        std::string_view layout_key, SelectOptions select, LoadOptions options) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_as: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (state.is_draining)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_as: 关停进行中（Draining），拒绝新加载");
            return AssetError::Busy;
        }
        if (Detail::is_structural_change_blocked(state))
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_as: 读批次进行中，拒绝结构性变化（发布）");
            return AssetError::Busy;
        }
        const AssetError freeze_error = Detail::ensure_started_frozen(state);
        if (freeze_error != AssetError::None)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_as: 注册表冻结失败（扩展 TypeCode 耗尽）");
            return freeze_error;
        }
        if (!is_valid_key(type_key) || (!layout_key.empty() && !is_valid_key(layout_key)))
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_as: 类型键或布局键非法");
            return AssetError::InvalidData;
        }
        const Detail::TypeRecord* type = state.registry != nullptr
            ? Detail::find_type_by_key(*state.registry, type_key) : nullptr;
        if (type == nullptr || type->type_code == 0)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_as: 类型键未注册");
            return AssetError::UnknownFormat;
        }
        const std::string_view resolved_layout = layout_key.empty()
            ? Detail::record_text(type->default_layout_key) : layout_key;
        const Detail::LayoutRecord* layout = Detail::find_layout_by_key(*type, resolved_layout);
        if (layout == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_as: 布局键未注册或未分配布局索引");
            return AssetError::LayoutMismatch;
        }
        const Detail::LoadOutcome outcome = load_file(relative_path, options, select,
            static_cast<std::uint32_t>(type->type_code), layout->layout_index, layout->view_version, nullptr);
        if (outcome.error != AssetError::None)
        {
            return outcome.error;
        }
        return AssetByteLease(outcome.handle, outcome.payload);
    }

    Result<AssetByteLease> AssetManager::load_memory_as(std::span<const std::byte> bytes,
        std::string_view type_key, std::string_view layout_key, SelectOptions select, LoadOptions options) noexcept
    {
        if (m_state == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_memory_as: Manager 未初始化");
            return AssetError::NotInitialized;
        }
        Detail::ManagerState& state = *m_state;
        if (state.is_draining)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_memory_as: 关停进行中（Draining），拒绝新加载");
            return AssetError::Busy;
        }
        if (Detail::is_structural_change_blocked(state))
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_memory_as: 读批次进行中，拒绝结构性变化（发布）");
            return AssetError::Busy;
        }
        const AssetError freeze_error = Detail::ensure_started_frozen(state);
        if (freeze_error != AssetError::None)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_memory_as: 注册表冻结失败（扩展 TypeCode 耗尽）");
            return freeze_error;
        }
        if (!is_valid_key(type_key) || (!layout_key.empty() && !is_valid_key(layout_key)))
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_memory_as: 类型键或布局键非法");
            return AssetError::InvalidData;
        }
        const Detail::TypeRecord* type = state.registry != nullptr
            ? Detail::find_type_by_key(*state.registry, type_key) : nullptr;
        if (type == nullptr || type->type_code == 0)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_memory_as: 类型键未注册");
            return AssetError::UnknownFormat;
        }
        const std::string_view resolved_layout = layout_key.empty()
            ? Detail::record_text(type->default_layout_key) : layout_key;
        const Detail::LayoutRecord* layout = Detail::find_layout_by_key(*type, resolved_layout);
        if (layout == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetManager::load_memory_as: 布局键未注册或未分配布局索引");
            return AssetError::LayoutMismatch;
        }
        const Detail::LoadOutcome outcome = load_memory_bytes(bytes, options, select,
            static_cast<std::uint32_t>(type->type_code), layout->layout_index, layout->view_version, nullptr);
        if (outcome.error != AssetError::None)
        {
            return outcome.error;
        }
        return AssetByteLease(outcome.handle, outcome.payload);
    }

    namespace Detail
    {
        AssetError stage_file_payload(const ManagerState& state, const StageInput& input, StageResult& out) noexcept
        {
            out = StageResult{};
            out.error = AssetError::InvalidData;
            if (state.registry == nullptr || !state.is_started || input.relative_path == nullptr)
            {
                return AssetError::InvalidData;
            }
            const std::string_view relative_path(input.relative_path);
            if (!Storage::is_valid_relative_path(relative_path)
                || relative_path.size() > Storage::kMaxResolvedPathBytes)
            {
                return AssetError::InvalidData;
            }
            const std::string_view variant = (input.variant != nullptr)
                ? std::string_view(input.variant) : std::string_view{};
            const std::string_view explicit_format = (input.format_key != nullptr)
                ? std::string_view(input.format_key) : std::string_view{};
            if (!is_valid_variant(variant) || (!explicit_format.empty() && !is_valid_key(explicit_format)))
            {
                return AssetError::InvalidData;
            }

            SelectOptions select{};
            select.variant = variant;
            select.format_key = explicit_format;

            FileSelection selection;
            const AssetError read_error = read_and_select_file(state, relative_path, select, input.type_code,
                input.layout_index, input.view_version, input.policy_codec, input.source_budget,
                input.allow_owner_only_callbacks, selection);
            if (read_error != AssetError::None)
            {
                out.error = read_error;
                return read_error;
            }

            copy_text_fixed(out.source_path, sizeof(out.source_path),
                std::string_view(selection.canonical_path, selection.canonical_path_length));
            out.source_path_length = selection.canonical_path_length;
            copy_text_fixed(out.type_key, sizeof(out.type_key), selection.codec.type_key);
            copy_text_fixed(out.layout_key, sizeof(out.layout_key), selection.codec.layout_key);
            copy_text_fixed(out.format_key, sizeof(out.format_key), selection.codec.format_key);
            copy_text_fixed(out.codec_id, sizeof(out.codec_id), selection.codec.codec_id);
            out.codec_version = selection.codec.codec_version;
            out.source_size = selection.size;
            out.source_fingerprint = compute_fingerprint(ByteView{ selection.bytes, selection.size });
            out.matched_mount = selection.matched_mount;

            PayloadStorage storage{};
            const AssetError materialize_error = materialize_payload(selection.codec,
                ByteView{ selection.bytes, selection.size }, false, relative_path, select, input.type_code,
                selection.layout_key, selection.layout_alignment, input.source_budget,
                input.allow_owner_only_callbacks, storage);
            if (materialize_error != AssetError::None)
            {
                out.error = materialize_error;
                return materialize_error;
            }
            out.storage = storage;
            out.error = AssetError::None;
            return AssetError::None;
        }
    } // namespace Detail
} // namespace ID::Asset
