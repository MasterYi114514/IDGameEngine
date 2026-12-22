#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetPayload.hpp"

/**
 *  消费者自定义编解码契约：解析/反序列化回调、序列化回调、受检暂存构造器与写出器。
 *
 *  生命周期与边界：
 *  - 回调只在本次同步 load / save / reload 调用或异步暂存期间执行；`ImportContext` /
 *    `SerializeContext` / `ByteView` / `PayloadView` 只在回调期间有效，回调不得长期保存其指针或引用；
 *  - 线程模式默认 `OwnerThreadOnly`（`CodecDesc::is_thread_safe = false`）：同步 load / save /
 *    reload 与消费方 safe point 释放都在所有者线程执行；异步工作线程只做文件读取与库内置格式处理，
 *    不会调用 `OwnerThreadOnly` 自定义 codec 的 `probe` / `parse` / `deserialize` / `validate` /
 *    `serialize` 或交给 `adopt_payload` 的 `destroy`，此类异步请求以 `UnsupportedOperation` 显式拒绝；
 *    只有 `is_thread_safe = true` 显式 opt-in 的 codec 才可在线程上执行全部回调与 `destroy`；
 *    回调不得把异常抛出模块边界，不得直接发布槽位；
 *  - 回调通过 `AssetBuilder` 交出一个 canonical CPU 负载：要么请求库内受检对齐复制
 *    （`set_payload`），要么把模块自有存储连同 owner 与释放回调一起交给库（`adopt_payload`）；
 *    Builder 以本次加载请求的单次来源字节预算（`ManagerState` 快照上限与 `LoadOptions::max_bytes`
 *    的较小值）作为单次载荷字节上限，在分配或接管前检查，超出返回 `OutOfBudget`；
 *    每个失败路径都由库释放已取得的暂存或调用一次外部释放回调，不留下部分可见对象；
 *  - 回调通过 `AssetWriter` 追加目标格式字节（可多次 `write`），Writer 以 Manager 配置的
 *    `ManagerConfig::max_source_bytes` 作为单次输出字节上限，在扩容/分配前检查，超出返回
 *    `OutOfBudget` 并进入粘性失败状态；库负责把完整结果写临时文件并原子替换、或复制进
 *    调用方内存缓冲；
 *  - 回调的 `user` 上下文与函数指针由注册者保证在注册表有效期内（含遗留修订销毁前）有效；
 *    跨 DLL 只传不透明上下文、定宽字段与指针+长度，所有分配在原模块释放。
 */

namespace ID::Asset
{
    namespace Detail
    {
        struct CodecBridgeAccess;
    } // namespace Detail

    /**
     *  @brief 有界前缀探测结果
     */
    enum class ProbeResult : std::uint8_t
    {
        NoMatch = 0,
        Match   = 1,
    };

    /**
     *  导入/反序列化回调的只读上下文（跨模块 POD，只在回调期间有效）。
     */
    struct ImportContext
    {
        ByteView            input{};                // 整个输入字节（文件内容或调用方内存）
        std::string_view    source_path{};          // 文件来源为相对路径；内存来源为空
        std::string_view    type_key{};             // 语义类型键
        std::string_view    layout_key{};           // 目标布局键
        std::string_view    format_key{};           // 选中的载荷格式键
        std::string_view    variant{};              // 目标变体（空 = 默认）
        std::string_view    codec_id{};             // 稳定实现身份（进入缓存键，不是函数地址）
        std::uint32_t       codec_version   = 0;    // 实现版本（进入缓存键）
        std::uint32_t       schema_version  = 0;    // 持久载荷版本（IDAS schema_version / 自定义格式版本）
        bool                is_memory       = false;
    };

    static_assert(std::is_trivially_copyable_v<ImportContext>, "ImportContext 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<ImportContext>, "ImportContext 必须标准布局");

    /**
     *  序列化回调的只读上下文（跨模块 POD，只在回调期间有效）。
     */
    struct SerializeContext
    {
        std::string_view    type_key{};
        std::string_view    layout_key{};
        std::string_view    format_key{};
        std::string_view    variant{};
        std::string_view    codec_id{};
        std::uint32_t       codec_version   = 0;
        std::uint32_t       schema_version  = 0;
        std::uint32_t       revision        = 0;    // 调用方指定写入 META / 头部的修订号
        AssetId             asset_id{};             // 规范 128 位资产 ID（可为全零）
        bool                is_full_file    = true;
    };

    static_assert(std::is_trivially_copyable_v<SerializeContext>, "SerializeContext 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<SerializeContext>, "SerializeContext 必须标准布局");

    class ID_ASSET_API AssetBuilder
    {
    public:
        AssetBuilder() = delete;
        AssetBuilder(const AssetBuilder&) = delete;
        AssetBuilder& operator=(const AssetBuilder&) = delete;

        /**
         *  @brief 请求库内受检对齐复制一份 canonical bytes
         *  @param data 源字节；size 为 0 时允许为 nullptr
         *  @param size 字节数
         *  @param alignment 目标载荷对齐；0 表示使用本次请求的默认对齐（layout/codec 对齐）；
         *                   非 0 时必须为 1..4096 的二次幂且不低于本次请求的默认对齐
         *  @return 成功返回 None；重复设置、对齐非法、长度非法返回 InvalidData；size 超过本次请求的
         *          单次载荷字节预算或分配失败返回 OutOfBudget
         *  @note 预算检查先于分配；成功后源内存仍归调用方所有；长度 0 且 alignment 合法时得到空载荷
         */
        AssetError set_payload(const void* data, std::size_t size, std::size_t alignment = 0) noexcept;

        /**
         *  @brief 把模块自有存储连同释放责任交给库（owner + destroy 恰好一次）
         *  @param owner 不透明所有者指针；必须非空
         *  @param data 只读数据起址；必须按本次请求的默认对齐对齐（size 为 0 时可为 nullptr）
         *  @param size 字节数
         *  @param alignment 载荷对齐；0 表示本次请求的默认对齐；非 0 时必须为 1..4096 的二次幂且不低于默认对齐
         *  @param destroy 释放回调；必须非空；库在成功提交或失败回滚时恰好调用一次 `destroy(owner)`；
         *                `is_thread_safe = false` 时只在所有者线程调用，`is_thread_safe = true` 时可能在任何
         *                IDAsset 线程调用，回调必须自行线程安全
         *  @return 成功返回 None，此时所有权已转移给库；返回非 None 时所有权未转移，调用方仍须自行释放；
         *          size 超过本次请求的单次载荷字节预算返回 OutOfBudget
         *  @note 预算检查先于接管；库不复制外部存储；回调返回后库仍可能读取该存储，调用方不得在
         *        租约/修订有效期内修改或释放
         */
        AssetError adopt_payload(void* owner, const void* data, std::size_t size, std::size_t alignment,
                                 AssetDestroyFn destroy) noexcept;

    private:
        friend struct Detail::CodecBridgeAccess;

        explicit AssetBuilder(void* impl) noexcept
            : m_impl(impl)
        {
        }

        void* m_impl = nullptr;     // 指向库内暂存状态；只在回调期间有效
    };

    class ID_ASSET_API AssetWriter
    {
    public:
        AssetWriter() = delete;
        AssetWriter(const AssetWriter&) = delete;
        AssetWriter& operator=(const AssetWriter&) = delete;

        /**
         *  @brief 追加一段输出字节
         *  @param data 待写字节；size 为 0 时允许为 nullptr
         *  @param size 字节数
         *  @return 成功返回 None；累计长度超过单次输出字节上限（ManagerConfig::max_source_bytes）、
         *          长度溢出或分配失败返回 OutOfBudget；data 为空且 size 非 0 返回 InvalidData
         *  @note 上限检查先于扩容与分配；多次调用按调用顺序连续追加；不写部分字节（失败时本次不追加），
         *        失败后该 Writer 进入粘性失败状态，后续 write 继续返回 OutOfBudget
         */
        AssetError write(const void* data, std::size_t size) noexcept;

        /**
         *  @brief 已追加的字节数
         */
        [[nodiscard]] std::size_t written() const noexcept;

    private:
        friend struct Detail::CodecBridgeAccess;

        explicit AssetWriter(void* impl) noexcept
            : m_impl(impl)
        {
        }

        void* m_impl = nullptr;     // 指向库内输出状态；只在回调期间有效
    };

    /**
     *  消费者编解码回调函数族（跨模块 ABI：C 风格函数指针 + 不透明上下文）。
     *
     *  - `probe` 只读取有界前缀（最多 512 字节），用于扩展名候选的消歧；
     *  - `parse` 从外部源格式字节构造 canonical CPU 负载；`deserialize` 从该格式持久文件读回；
     *    两者签名相同，注册时分别给出；入口按 "优先 deserialize，其次 parse" 选择；
     *  - `serialize` 把指定修订的 canonical 负载写成完整目标文件；没有 `serialize` 表示只读能力；
     *  - `validate` 可选：在提交前检查 canonical 负载语义，返回非 None 则拒绝发布。
     */
    using ProbeFn = ProbeResult (*)(void* user, ByteView prefix) noexcept;
    using ParseFn = AssetError (*)(void* user, const ImportContext& context, AssetBuilder& builder) noexcept;
    using DeserializeFn = AssetError (*)(void* user, const ImportContext& context, AssetBuilder& builder) noexcept;
    using SerializeFn = AssetError (*)(void* user, const SerializeContext& context, PayloadView payload,
                                       AssetWriter& writer) noexcept;
    using ValidateFn = AssetError (*)(void* user, PayloadView payload) noexcept;

    /**
     *  CodecDesc 的 ABI 版本：描述符字段布局变化（含新增字段）时递增，与 ID_ASSET_API_VERSION 同步。
     *  `register_codec` 在读取任何其它字段前先校验 `abi_version` 与 `struct_size`，不匹配返回
     *  UnsupportedVersion，避免按新布局读取旧描述符越界。
     */
    inline constexpr std::uint32_t kCodecDescAbiVersion = 3;

    /**
     *  单个编解码器的注册描述（跨模块 POD；字符串在注册调用期间被库复制）。
     *
     *  - `abi_version` / `struct_size` 是 ABI 校验字段，必须留在偏移 0 且使用默认值（构造时由库填写）；
     *    用旧版头构造的描述符传给当前库时 `register_codec` 返回 `UnsupportedVersion`，不读取其它字段；
     *  - `format_key` 是载荷格式键（不是 TypeCode）；`extension` 为空表示不参与扩展名候选，只按显式格式或探测选择；
     *  - `is_full_file = true` 表示完整自定义文件（库不套 IDAS 包装）；
     *    `is_full_file = false`（仅覆盖 IDAS 类型载荷）当前阶段不具备实现，注册返回 UnsupportedOperation；
     *  - 内置默认格式键 `idas.v1` 与内置 codec 身份是保留值，注册使用它们返回 InvalidData；
     *  - 同一 (type_key, layout_key, format_key) 只能注册一个 codec；冲突返回 InvalidData；
     *  - `is_thread_safe = false`（默认）表示全部回调与 `adopt_payload` 的 `destroy` 都是 OwnerThreadOnly：
     *    只在所有者线程执行，异步请求命中此类 codec 时以 `UnsupportedOperation` 显式拒绝，不默认为线程安全；
     *    `is_thread_safe = true` 是调用方对全部回调（含 probe/parse/deserialize/validate/serialize 与
     *    destroy）线程安全的显式承诺，异步工作线程可直接调用。
     */
    struct CodecDesc
    {
        std::uint32_t       abi_version    = kCodecDescAbiVersion;     // ABI 校验：必须位于偏移 0
        std::uint32_t       struct_size    = static_cast<std::uint32_t>(sizeof(CodecDesc));    // ABI 校验：必须等于 sizeof(CodecDesc)
        std::string_view    type_key{};
        std::string_view    layout_key{};
        std::string_view    format_key{};
        std::string_view    codec_id{};             // 稳定实现身份（进入缓存键）
        std::string_view    extension{};            // 小写、不带点；空 = 不按扩展名匹配
        std::uint32_t       codec_version   = 1;
        std::uint32_t       schema_version  = 1;
        std::size_t         alignment       = 1;    // 1..4096 的二次幂
        bool                is_full_file    = true;
        void*               user            = nullptr;
        ProbeFn             probe           = nullptr;
        ParseFn             parse           = nullptr;
        DeserializeFn       deserialize     = nullptr;
        SerializeFn         serialize       = nullptr;
        ValidateFn          validate        = nullptr;
        bool                is_thread_safe  = false;    // 显式线程安全 opt-in：false = OwnerThreadOnly（默认）
    };

    static_assert(std::is_trivially_copyable_v<CodecDesc>, "CodecDesc 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<CodecDesc>, "CodecDesc 必须标准布局");
    static_assert(offsetof(CodecDesc, abi_version) == 0,
                  "CodecDesc 的 abi_version 必须在偏移 0，register_codec 才能在不读取其它字段的前提下拒绝旧布局描述符");
    static_assert(offsetof(CodecDesc, struct_size) == sizeof(std::uint32_t),
                  "CodecDesc 的 struct_size 必须紧随 abi_version");
    static_assert(offsetof(CodecDesc, type_key) == 2 * sizeof(std::uint32_t),
                  "CodecDesc 的 ABI 前置字段必须紧邻 type_key，否则旧描述符的校验读数会落到其它字段");
} // namespace ID::Asset
