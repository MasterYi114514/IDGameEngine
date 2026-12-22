#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Codec/AssetRegistry.hpp"

/**
 *  静态策略路径（`load<T, Policy>` / `save_to_file<T, Policy>` 等模板重载）的策略契约。
 *
 *  策略类型完全位于消费者模块：编译器可见时直接实例化适配函数，不要求先在注册表登记；
 *  结果仍由同一个 Manager 发布并纳入同一缓存键（身份取自策略的稳定字符串，不取函数地址）。
 *
 *  必需成员（全部为 `static inline constexpr`）：
 *      kTypeKey / kLayoutKey / kFormatKey / kCodecId：稳定字符串键；
 *      kCodecVersion / kSchemaVersion：实现版本与持久载荷版本；
 *      kPayloadAlignment：1..4096 的二次幂；
 *      kIsFullFile：true = 完整自定义文件；false（仅覆盖 IDAS 类型载荷）当前阶段不支持。
 *  可选成员：
 *      kExtension：静态策略的默认扩展名（小写、不带点）；
 *      kIsThreadSafe：线程安全显式 opt-in；省略或 false 表示 OwnerThreadOnly（默认），
 *      异步工作线程命中时以 UnsupportedOperation 拒绝；显式 true 表示策略承诺全部回调与
 *      `adopt_payload` 的 destroy 可在线程上执行（对应 CodecDesc::is_thread_safe）；
 *      静态成员函数 `parse(const ImportContext&, AssetBuilder&)`、
 *      `deserialize(const ImportContext&, AssetBuilder&)`、
 *      `serialize(const SerializeContext&, PayloadView, AssetWriter&)`、
 *      `probe(ByteView)`、`validate(PayloadView)`，签名与对应回调类型一致（无 user 参数）。
 *
 *  静态策略路径只做 concept 签名检查；缺少某个操作时该方向返回 UnsupportedOperation。
 */

namespace ID::Asset
{
    template <typename Policy>
    concept IsAssetPolicy = requires {
        { Policy::kTypeKey } -> std::convertible_to<std::string_view>;
        { Policy::kLayoutKey } -> std::convertible_to<std::string_view>;
        { Policy::kFormatKey } -> std::convertible_to<std::string_view>;
        { Policy::kCodecId } -> std::convertible_to<std::string_view>;
        { Policy::kCodecVersion } -> std::convertible_to<std::uint32_t>;
        { Policy::kSchemaVersion } -> std::convertible_to<std::uint32_t>;
        { Policy::kPayloadAlignment } -> std::convertible_to<std::size_t>;
        { Policy::kIsFullFile } -> std::convertible_to<bool>;
    };

    namespace Detail
    {
        template <typename Policy>
        AssetError policy_parse(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            return Policy::parse(context, builder);
        }

        template <typename Policy>
        AssetError policy_deserialize(void* user, const ImportContext& context, AssetBuilder& builder) noexcept
        {
            (void)user;
            return Policy::deserialize(context, builder);
        }

        template <typename Policy>
        AssetError policy_serialize(void* user, const SerializeContext& context, PayloadView payload,
                                    AssetWriter& writer) noexcept
        {
            (void)user;
            return Policy::serialize(context, payload, writer);
        }

        template <typename Policy>
        ProbeResult policy_probe(void* user, ByteView prefix) noexcept
        {
            (void)user;
            return Policy::probe(prefix);
        }

        template <typename Policy>
        AssetError policy_validate(void* user, PayloadView payload) noexcept
        {
            (void)user;
            return Policy::validate(payload);
        }

        template <typename Policy>
        constexpr CodecDesc make_policy_codec_desc() noexcept
        {
            CodecDesc desc{};
            desc.type_key       = Policy::kTypeKey;
            desc.layout_key     = Policy::kLayoutKey;
            desc.format_key     = Policy::kFormatKey;
            desc.codec_id       = Policy::kCodecId;
            desc.codec_version  = static_cast<std::uint32_t>(Policy::kCodecVersion);
            desc.schema_version = static_cast<std::uint32_t>(Policy::kSchemaVersion);
            desc.alignment      = static_cast<std::size_t>(Policy::kPayloadAlignment);
            desc.is_full_file   = static_cast<bool>(Policy::kIsFullFile);
            desc.is_thread_safe = false;    // 默认 OwnerThreadOnly；只有策略显式声明 kIsThreadSafe=true 才 opt-in

            if constexpr (requires { { Policy::kIsThreadSafe } -> std::convertible_to<bool>; })
            {
                desc.is_thread_safe = static_cast<bool>(Policy::kIsThreadSafe);
            }
            if constexpr (requires { { Policy::kExtension } -> std::convertible_to<std::string_view>; })
            {
                desc.extension = static_cast<std::string_view>(Policy::kExtension);
            }
            if constexpr (requires(const ImportContext& context, AssetBuilder& builder) {
                              { Policy::parse(context, builder) } -> std::convertible_to<AssetError>;
                          })
            {
                desc.parse = &policy_parse<Policy>;
            }
            if constexpr (requires(const ImportContext& context, AssetBuilder& builder) {
                              { Policy::deserialize(context, builder) } -> std::convertible_to<AssetError>;
                          })
            {
                desc.deserialize = &policy_deserialize<Policy>;
            }
            if constexpr (requires(const SerializeContext& context, PayloadView payload, AssetWriter& writer) {
                              { Policy::serialize(context, payload, writer) } -> std::convertible_to<AssetError>;
                          })
            {
                desc.serialize = &policy_serialize<Policy>;
            }
            if constexpr (requires(ByteView prefix) {
                              { Policy::probe(prefix) } -> std::convertible_to<ProbeResult>;
                          })
            {
                desc.probe = &policy_probe<Policy>;
            }
            if constexpr (requires(PayloadView payload) {
                              { Policy::validate(payload) } -> std::convertible_to<AssetError>;
                          })
            {
                desc.validate = &policy_validate<Policy>;
            }
            return desc;
        }
    } // namespace Detail
} // namespace ID::Asset
