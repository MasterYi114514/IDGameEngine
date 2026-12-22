#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "IDAssetCore.hpp"
#include "IDAsset/Codec/AssetCodec.hpp"
#include "IDAsset/Codec/AssetPolicy.hpp"
#include "IDAsset/Codec/AssetRegistry.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Core/AssetTraits.hpp"
#include "IDAsset/Core/AssetType.hpp"
#include "IDAsset/Runtime/AssetByteLease.hpp"
#include "IDAsset/Runtime/AssetGroup.hpp"
#include "IDAsset/Runtime/AssetLease.hpp"
#include "IDAsset/Runtime/AssetReadBatch.hpp"
#include "IDAsset/Runtime/AssetRequest.hpp"
#include "IDAsset/Runtime/LoadOptions.hpp"
#include "IDAsset/Runtime/SaveOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"

/**
 *  全局唯一的资源管理器（`ID::Asset::AssetManager`）。
 *
 *  就绪与生命周期：
 *  - 唯一入口 `instance()`：返回模块内的唯一管理器，**不隐式初始化**；未初始化时业务调用返回
 *    `NotInitialized`，不隐式创建资源。
 *  - 生命周期由 `ID::Asset::init()` / `shutdown()` 驱动（见 `IDAsset.hpp`）：`init()` 建立空状态并
 *    预注册内置类型（`id.blob` / `id.text`）与默认布局；`configure` / `mount` / `register_*` 只在
 *    `start()` 之前允许；`start()` 冻结配置与注册表（自动分配扩展 TypeCode），未显式调用时首次
 *    `load` / `load_memory` 执行同一步骤（无论该次加载是否成功，进入加载即冻结）。
 *  - `shutdown()` 在仍有外部租约时进入 Draining：`is_initialized()` 仍为 true，新的
 *    `load` / `load_memory` / `acquire` / `clone` 与 `configure` / `mount` / `register_*` / `start`
 *    返回 `Busy`；租约释放后重试 `shutdown()` 才会完成关闭并释放全部槽页与修订。
 *
 *  线程模型：
 *  - 所有 Manager 成员操作与 `init` / `shutdown` 由同一所有者线程串行调用，不加内部锁；
 *  - `AssetLease` / `AssetByteLease` 的析构与 `reset()` 可在任意线程调用（只做一次原子递减）；
 *  - `AssetRequest` 除析构外的成员函数、`AssetReadBatch` 及其 `resolve` / `resolve_batch` 由所有者
 *    线程调用；票据析构可在任意线程调用（只做原子引用递减与退订，不触碰管理器状态）；
 *  - 只有 `is_initialized()` 是原子读，可在其它线程查询；异步工作线程只做 I/O、选路与解码暂存，
 *    不访问槽表、缓存与预算计数，仅由所有者 `pump_completions` 发布；
 *  - 回调线程例外：异步请求的 `parse` / `deserialize` / `validate` 在 IDAsset 工作线程执行（必须
 *    线程安全且不得重入 Manager）；同步加载与写出回调仍在所有者线程执行。
 *
 *  选路与缓存（P1）：
 *  - 选路顺序：显式 `SelectOptions::format_key` → IDAS 容器标识 → 扩展名候选 + 有界探测 → 唯一匹配；
 *    内置 `Blob` / `Text` 在既非 IDAS 也无自定义 codec 匹配时回退到原样源读取；明确标识冲突返回
 *    `AmbiguousFormat`，不偷偷回退；无匹配返回 `UnknownFormat`；
 *  - 文件来源按 `(解析后的绝对路径, TypeKey, LayoutKey, FormatKey, variant, 完整 LoadOptions, codec 身份与版本)`
 *    缓存；同一键命中直接返回指向同一不可变修订的租约（不重复解析、不占用新槽位）；不同 codec 或
 *    不同选项/布局不会串缓存；内存来源与无稳定来源的输入不跨调用去重；
 *  - `Blob` / `Text` 的默认持久格式是 IDAS v1（`.idasset`）；读取 IDAS 时会校验容器头、块表、CRC、
 *    META 类型/格式/布局/版本与 DESC 类型描述，提取负载后再按类型策略校验，不把 IDAS 当作任意文件包装；
 *  - 自定义类型通过静态策略（`load<T, Policy>` / `save_*<T, Policy>`）或运行时注册
 *    （`register_type` / `register_layout` / `register_codec` + `load_as` / `save_*`）完成完整文件读写，
 *    无需修改本库。
 *
 *  资源与错误语义：
 *  - `load<T>` / `load_memory<T>` / `load_as` / `load_memory_as` 同步读取并在成功时发布不可变修订；
 *  - 任何失败路径都回滚已取得的暂存、预算、外部 owner 释放责任与槽位，不留下可见的半成品；
 *  - 失败只由 `Result` / `AssetError` 表达，诊断文本走 `ID::Asset::last_error()`。
 *
 *  容量与代数耗尽的可重复验证：
 *  - `configure` 可在 `start` 前把每类槽容量与槽代数上限下调到编码上限以内，同一分配算法与
 *    退役规则直接执行这些上限；不提供伪造句柄或把代数计数重置为小值的测试后门；
 *  - 达到代数上限的槽在卸载时永久退役；`shutdown` / 重新 `init` 后新会话的代数为本模块装载期
 *    已发出最大值加一，绝不回绕；若无法推进则以 `CapacityExceeded` 拒绝重新发号。
 *
 *  异步、读批次、热重载与资源组（P3）：
 *  - `configure_async` 在 `start` 前配置工作线程数、在途作业上限与暂存字节上限；
 *    `request<T>` 提交文件来源的异步加载并返回独立票据 `AssetRequest<T>`；工作线程只做 I/O、选路与
 *    解码暂存，所有者 `pump_completions` 在安全点非阻塞发布；同来源+完整逻辑键（选项与策略身份，
 *    **不含组**）的并发请求合并为一次读取/解析并共享同一发布修订与句柄，提交先后与工作序号不改
 *    结果；单票取消不影响其它票据与其它组；
 *  - `begin_read` 开启帧内只读批次，`resolve<T>` / `resolve_batch<T>` 在批次内只借用已就绪视图，
 *    不分配、不加锁、不增减引用；批次活动期间结构性变化（发布、重载、卸载、清空、回收、按组释放、
 *    同步加载入口）返回 `Busy`；
 *  - `reload` 对同一槽位热替换修订：逻辑句柄与代数不变，旧租约继续持有旧修订，旧修订在仍被借用时
 *    不销毁且仍计入驻留与组预算，最后一个引用释放后由所有者安全点回收；
 *  - `create_group` / `assign_group` / `release_group` / `group_stats` 提供按组记账与释放；一个修订
 *    可同时是多个具名组的成员（有界位集合保存在修订上，不为槽位配容器），跨组同键合并/复用的每个
 *    参与组都成为成员并计入该组配额；全局驻留按数据计一次，组驻留按成员组逻辑各计一次（各组之和
 *    可大于物理驻留）；`release_group` 只撤本组成员关系，最后一位具名组成员释放时才卸载槽位；
 *    `assign_group` 对单归属/默认组做真实迁移与预算检查，多成员修订返回 `Busy`；
 *    `trim_to_budget` 按固定扫描顺序回收无外部租约的槽位与待回收旧修订；
 *  - 异步子系统未覆盖：预留句柄（提交即占槽）、依赖图与等待图、异步内存来源请求；`reload` 只支持
 *    运行时注册表可解析的来源（静态策略专用类型返回 `UnknownFormat`）。
 */

namespace ID::Asset
{
    class AssetManager;

    namespace Detail
    {
        class ManagerOwner;
        struct ManagerAccess;
        struct ManagerState;
        struct LoadOutcome;
        struct AsyncAccess;
    } // namespace Detail

    class ID_ASSET_API AssetManager
    {
    public:
        AssetManager(const AssetManager&) = delete;
        AssetManager& operator=(const AssetManager&) = delete;
        AssetManager(AssetManager&&) = delete;
        AssetManager& operator=(AssetManager&&) = delete;

        /**
         *  @brief 取得模块内唯一的管理器
         *  @return 管理器引用；不隐式初始化，也不创建任何资源
         *  @note 不依赖进程退出时的静态析构完成清理；清理只由 `ID::Asset::shutdown()` 显式完成
         */
        static AssetManager& instance() noexcept;

        /**
         *  @brief 配置容量与预算上限（仅 `start` 之前）
         *  @param config 上限取值；字段为 0 表示使用编码上限或默认预算
         *  @return 成功返回总上限生效；失败时：未初始化 → `NotInitialized`；Draining 或已 `start` →
         *          `Busy`；取值超过编码上限或非法 → `InvalidData`
         *  @note 只在 `start` 之前可重复调用，后一次整体覆盖前一次（0 字段回到默认值）；
         *        全部校验在写入前完成，失败不改变现有配置
         *  @note 不提供伪造句柄、重置代数计数或绕过编码范围的接口
         */
        Result<void> configure(const ManagerConfig& config) noexcept;

        /**
         *  @brief 挂载一个只读挂载根（仅 `start` 之前）
         *  @param root_path 绝对路径（Windows 为盘符绝对或 UNC 前缀，其它平台以 `/` 开头），**UTF-8 编码**；
         *                   长度（含 NUL）必须小于 1024 字节；非 ASCII 路径在 Windows 上按 UTF-8 转宽字符
         *                   交给宽字符 API，其它平台按 UTF-8 字节直接使用
         *  @return 成功返回挂载根已加入；失败时：未初始化 → `NotInitialized`；Draining 或已 `start` →
         *          `Busy`；语法非法、非 UTF-8、为空或过长 → `InvalidData`；数量达到 8 个 →
         *          `CapacityExceeded`；根目录不存在或不是目录 → `IoError`
         *  @note 多次挂载按调用顺序解析：`load` 取第一个存在该文件的挂载根；
         *        任一根下存在路径但违反策略（重解析点等）立即失败，不继续尝试后续挂载根
         */
        Result<void> mount(std::string_view root_path) noexcept;

        /**
         *  @brief 冻结配置与注册表（配置、挂载与注册自此不可变更；自动分配尚未指定的扩展 TypeCode）
         *  @return 成功（已冻结时幂等）；未初始化 → `NotInitialized`；Draining → `Busy`；
         *          扩展 TypeCode 耗尽 → `CapacityExceeded`
         *  @note 首次 `load` / `load_memory` / `load_as` / `load_memory_as` 会隐式执行同一步骤
         */
        Result<void> start() noexcept;

        /**
         *  @brief 注册一个语义类型（仅 `start` 之前；`type_code = 0` 在冻结时按注册顺序分配扩展编号）
         *  @param desc 类型键、可选 TypeCode 与默认布局键
         *  @return 成功返回类型已登记；未初始化 → `NotInitialized`；Draining 或已冻结 → `Busy`；
         *          键非法、TypeCode 非法/冲突/占用内置区、默认布局键非法、内置类型键被重定义 →
         *          `InvalidData`；类型数量达到上限 → `CapacityExceeded`
         */
        Result<void> register_type(const TypeDesc& desc) noexcept;

        /**
         *  @brief 为一个已注册类型注册布局（仅 `start` 之前；布局索引按注册顺序从 0 分配）
         *  @param desc 类型键、布局键、视图版本（>= 1）与载荷对齐（1..4096 二次幂）
         *  @return 成功返回布局已登记；未初始化 → `NotInitialized`；Draining 或已冻结 → `Busy`；
         *          类型键未注册、键非法、布局重复、view_version 为 0、对齐非法 → `InvalidData`；
         *          该类型布局数量达到上限 → `CapacityExceeded`
         */
        Result<void> register_layout(const LayoutDesc& desc) noexcept;

        /**
         *  @brief 注册一个编解码器（仅 `start` 之前）
         *  @param desc 编解码器描述；校验与冲突规则见 `CodecDesc` 文档
         *  @return 成功返回 codec 已登记；未初始化 → `NotInitialized`；Draining 或已冻结 → `Busy`；
         *          键/对齐/扩展名非法、类型或布局未注册、格式键或 codec 身份与内置保留值冲突、
         *          同一 (TypeKey, LayoutKey, FormatKey) 重复、没有可用的读或写回调 → `InvalidData`；
         *          `is_full_file = false`（仅覆盖 IDAS 载荷未实现）→ `UnsupportedOperation`；
         *          codec 数量达到上限 → `CapacityExceeded`
         */
        Result<void> register_codec(const CodecDesc& desc) noexcept;

        /**
         *  @brief 从挂载根下的相对路径同步加载资源（按 `T` 的 TypeCode 从注册表选 codec/默认格式）
         *  @tparam T 已由 `AssetTraits<T>` 接入的资源类型
         *  @param relative_path 挂载根内的相对路径（UTF-8）：`/` 或 `\` 分隔，组件非空、不得为 `.`/`..`、
         *                       不得含 `:`、不得绝对、不得含 NUL；解析后的完整路径不超过 4096 字节；途径组件不得是重解析点
         *  @param options 单次加载选项（字节上限等）
         *  @return 成功返回持有不可变修订的租约；失败返回错误码：`NotInitialized`、`Busy`（Draining）、
         *          `InvalidData`（路径策略/非法 UTF-8/格式内容非法）、`IoError`（未挂载或找不到文件/读失败）、
         *          `UnknownFormat`、`AmbiguousFormat`、`UnsupportedOperation`、`UnsupportedVersion`、
         *          `TypeMismatch` / `LayoutMismatch`（IDAS 元数据与请求不一致）、
         *          `OutOfBudget`（超过字节预算或内存分配失败）、`CapacityExceeded`（槽容量或代数耗尽）
         *  @note 所有者线程调用，同步阻塞；`Blob` 原样字节，`Text` 校验 UTF-8 并去除单个首部 BOM、保留换行；
         *        相同逻辑键与 codec/选项身份命中缓存时返回指向同一修订的新租约
         */
        template <IsAssetType T>
        Result<AssetLease<T>> load(std::string_view relative_path, LoadOptions options = {}) noexcept
        {
            return load_selected<T>(relative_path, SelectOptions{}, options, nullptr);
        }

        /**
         *  @brief 带显式选路选项的文件加载（语义同 `load<T>`，可由 `SelectOptions` 指定格式键与变体）
         */
        template <IsAssetType T>
        Result<AssetLease<T>> load(std::string_view relative_path, SelectOptions select, LoadOptions options = {}) noexcept
        {
            return load_selected<T>(relative_path, select, options, nullptr);
        }

        /**
         *  @brief 静态策略路径的文件加载：不要求先注册类型/布局/codec，策略可见即直接参与选路与缓存键
         *  @tparam T 已由 `AssetTraits<T>` 接入的资源类型
         *  @tparam Policy 满足 `IsAssetPolicy` 的静态策略
         *  @note 策略的 `kIsFullFile = false`（仅覆盖 IDAS 类型载荷）当前阶段返回 `UnsupportedOperation`
         */
        template <IsAssetType T, typename Policy>
        requires IsAssetPolicy<Policy>
        Result<AssetLease<T>> load(std::string_view relative_path, LoadOptions options = {}) noexcept
        {
            const CodecDesc policy_codec = Detail::make_policy_codec_desc<Policy>();
            return load_selected<T>(relative_path, SelectOptions{}, options, &policy_codec);
        }

        template <IsAssetType T, typename Policy>
        requires IsAssetPolicy<Policy>
        Result<AssetLease<T>> load(std::string_view relative_path, SelectOptions select, LoadOptions options = {}) noexcept
        {
            const CodecDesc policy_codec = Detail::make_policy_codec_desc<Policy>();
            return load_selected<T>(relative_path, select, options, &policy_codec);
        }

        /**
         *  @brief 从调用方内存字节同步加载资源（复制/接管为独立修订，不借用调用方缓冲）
         *  @tparam T 已由 `AssetTraits<T>` 接入的资源类型
         *  @param bytes 输入字节范围；空范围是合法的空资源，非空范围的数据指针不得为空
         *  @param options 单次加载选项（字节上限等）
         *  @return 成功返回持有不可变修订的租约；失败与 `load` 相同（不产生 `IoError`）
         *  @note 内存来源默认不跨调用去重（每次成功加载产生独立槽位与修订）
         */
        template <IsAssetType T>
        Result<AssetLease<T>> load_memory(std::span<const std::byte> bytes, LoadOptions options = {}) noexcept
        {
            return load_memory_selected<T>(bytes, SelectOptions{}, options, nullptr);
        }

        template <IsAssetType T>
        Result<AssetLease<T>> load_memory(std::span<const std::byte> bytes, SelectOptions select,
                                          LoadOptions options = {}) noexcept
        {
            return load_memory_selected<T>(bytes, select, options, nullptr);
        }

        template <IsAssetType T, typename Policy>
        requires IsAssetPolicy<Policy>
        Result<AssetLease<T>> load_memory(std::span<const std::byte> bytes, LoadOptions options = {}) noexcept
        {
            const CodecDesc policy_codec = Detail::make_policy_codec_desc<Policy>();
            return load_memory_selected<T>(bytes, SelectOptions{}, options, &policy_codec);
        }

        template <IsAssetType T, typename Policy>
        requires IsAssetPolicy<Policy>
        Result<AssetLease<T>> load_memory(std::span<const std::byte> bytes, SelectOptions select,
                                          LoadOptions options = {}) noexcept
        {
            const CodecDesc policy_codec = Detail::make_policy_codec_desc<Policy>();
            return load_memory_selected<T>(bytes, select, options, &policy_codec);
        }

        /**
         *  @brief 运行时注册路径的文件加载：以键选择类型/布局/格式，返回无类型只读字节租约
         *  @param relative_path 挂载根内相对路径（规则同 `load<T>`）
         *  @param type_key 已注册的 TypeKey
         *  @param layout_key 布局键；空 = 该类型默认布局键
         *  @param select 显式格式键与变体
         *  @param options 单次加载选项
         *  @return 成功返回固定修订的字节租约；失败错误码同 `load<T>` 并额外含 `UnknownFormat`、
         *          `AmbiguousFormat`、`UnsupportedOperation`、`TypeMismatch`、`LayoutMismatch`
         *  @note 所有者线程调用；缓存键含解析后的类型/布局/格式键与 codec 身份
         */
        Result<AssetByteLease> load_as(std::string_view relative_path, std::string_view type_key,
            std::string_view layout_key = {}, SelectOptions select = {}, LoadOptions options = {}) noexcept;

        /**
         *  @brief 运行时注册路径的内存加载（不跨调用去重）
         */
        Result<AssetByteLease> load_memory_as(std::span<const std::byte> bytes, std::string_view type_key,
            std::string_view layout_key = {}, SelectOptions select = {}, LoadOptions options = {}) noexcept;

        /**
         *  @brief 句柄是否指向一个存活槽位（不读文件、不增加持有）
         *  @return Manager 未初始化、哨兵、保留类型、未分配页/越界、未存活或代数不符返回 false
         *  @note 只查已发布槽表；不隐式加载
         */
        [[nodiscard]] bool contains(AssetHandle handle) const noexcept;

        /**
         *  @brief 句柄是否指向一个就绪槽位
         *  @return 与 `contains` 同口径；当前只有 Ready 一种存活状态，后续阶段的预留/读取中状态另查
         */
        [[nodiscard]] bool is_ready(AssetHandle handle) const noexcept;

        /**
         *  @brief 对已就绪槽位取得一份新租约（不读文件、不在缺页时发起加载）
         *  @tparam T 期望的资源类型
         *  @param handle 目标句柄
         *  @return 成功返回持有固定修订的新租约；失败：未初始化 → `NotInitialized`；Draining → `Busy`；
         *          哨兵/保留类型/槽位未存活/代数不符 → `InvalidHandle`；句柄类型与 T 不一致 →
         *          `TypeMismatch`；布局索引或视图版本不一致 → `LayoutMismatch`
         *  @note 类型不匹配的判定先于槽位存活检查；所有者线程调用
         */
        template <IsAssetType T>
        [[nodiscard]] Result<AssetLease<T>> acquire(AssetHandle handle) noexcept
        {
            const Detail::LeaseOutcome outcome = Detail::retain_lease(handle, nullptr,
                to_asset_type_uint(AssetTraits<T>::kType), AssetTraits<T>::kLayoutIndex, AssetTraits<T>::kViewVersion);
            if (outcome.error != AssetError::None)
            {
                return outcome.error;
            }
            return AssetLease<T>(handle, outcome.payload);
        }

        /**
         *  @brief 对已就绪槽位取得无类型字节租约（不校验编译期类型/布局，仍校验存活、代数与哨兵）
         *  @return 成功返回固定修订的字节租约；失败：`NotInitialized` / `Busy` / `InvalidHandle`
         *  @note 供运行时注册路径使用；类型/布局/版本的期望检查由 `acquire<T>` 或加载时的键选择承担
         */
        Result<AssetByteLease> acquire_bytes(AssetHandle handle) noexcept;

        /**
         *  @brief 把句柄当前修订序列化为目标格式的字节长度（只读，不写文件）
         *  @param handle 目标资源句柄
         *  @param options 写出选项（格式键、变体、AssetId、revision、依赖）
         *  @return 成功返回完整输出字节数；失败：`NotInitialized` / `InvalidHandle` / `UnknownFormat` /
         *          `UnsupportedOperation` / `InvalidData` / `OutOfBudget`
         *  @note 格式键为空时使用该类型/布局的默认持久格式（内置 `Blob`/`Text` 为 `idas.v1`）
         */
        Result<std::size_t> save_size(AssetHandle handle, const SaveOptions& options = {}) noexcept;

        /**
         *  @brief 把指定修订序列化并原子写入绝对路径文件
         *  @param handle 目标资源句柄（写盘期间固定当前修订）
         *  @param absolute_path 目标文件绝对路径（UTF-8；Windows 上转宽字符 API）；路径不得位于任一只读挂载根下
         *  @param options 写出选项
         *  @return 成功返回新文件已原子替换；失败：`NotInitialized` / `InvalidHandle` / `UnknownFormat` /
         *          `UnsupportedOperation` / `InvalidData`（路径非法、位于只读挂载根下、内容非法）/
         *          `IoError`（创建临时文件、写入、刷新或替换失败；既有文件保持不变）/ `OutOfBudget`
         *  @note 写临时路径（同目录唯一名）→ 写满并刷新 → 原子替换；失败清理临时文件并保留既有文件
         */
        Result<void> save_to_file(AssetHandle handle, std::string_view absolute_path,
                                  const SaveOptions& options = {}) noexcept;

        /**
         *  @brief 把指定修订序列化到调用方提供的内存缓冲
         *  @param handle 目标资源句柄
         *  @param out 输出缓冲；容量不足时不写入并返回 `OutOfBudget`
         *  @param options 写出选项
         *  @return 成功返回写入字节数；失败同 `save_size`，`OutOfBudget` 表示缓冲容量不足或分配失败
         */
        Result<std::size_t> save_to_memory(AssetHandle handle, std::span<std::byte> out,
                                           const SaveOptions& options = {}) noexcept;

        /**
         *  @brief 静态策略路径的写出长度（格式键空或等于 `Policy::kFormatKey`；其它返回 `UnknownFormat`）
         */
        template <IsAssetType T, typename Policy>
        requires IsAssetPolicy<Policy>
        Result<std::size_t> save_size(const AssetLease<T>& lease, const SaveOptions& options = {}) noexcept
        {
            const CodecDesc policy_codec = Detail::make_policy_codec_desc<Policy>();
            return save_size_impl(lease.handle(), options, &policy_codec);
        }

        template <IsAssetType T, typename Policy>
        requires IsAssetPolicy<Policy>
        Result<void> save_to_file(const AssetLease<T>& lease, std::string_view absolute_path,
                                  const SaveOptions& options = {}) noexcept
        {
            const CodecDesc policy_codec = Detail::make_policy_codec_desc<Policy>();
            return save_to_file_impl(lease.handle(), absolute_path, options, &policy_codec);
        }

        template <IsAssetType T, typename Policy>
        requires IsAssetPolicy<Policy>
        Result<std::size_t> save_to_memory(const AssetLease<T>& lease, std::span<std::byte> out,
                                           const SaveOptions& options = {}) noexcept
        {
            const CodecDesc policy_codec = Detail::make_policy_codec_desc<Policy>();
            return save_to_memory_impl(lease.handle(), out, options, &policy_codec);
        }

        /**
         *  @brief 卸载一个槽位并销毁其修订（同时移除指向该槽的缓存条目）
         *  @param handle 目标句柄
         *  @return 成功返回槽位已解除映射、代数推进（或槽已退役）并释放修订；失败：未初始化 →
         *          `NotInitialized`；句柄无效/已释放/代数不符 → `InvalidHandle`；仍有外部租约 →
         *          `Busy`（槽位与修订保持不变）
         *  @note 所有者线程调用；对同一句柄重复调用返回 `InvalidHandle`；Draining 期间允许调用
         */
        Result<void> unload(AssetHandle handle) noexcept;

        /**
         *  @brief 清空全部槽位（按普通卸载语义：代数推进、达到上限的槽退役，槽页保留；清空缓存条目）
         *  @return 成功返回全部槽位已卸载且不再命中旧句柄；未初始化 → `NotInitialized`；
         *          任一槽位仍有外部租约 → `Busy`（不产生部分清空）
         *  @note 所有者线程调用；Draining 期间允许调用
         */
        Result<void> clear() noexcept;

        /**
         *  @brief 配置异步请求子系统（仅 `start` 之前；字段为 0 使用默认值）
         *  @param config 工作线程数、在途作业上限与暂存字节上限
         *  @return 成功返回配置生效；未初始化 → `NotInitialized`；Draining 或已 `start` → `Busy`；
         *          取值越界（`worker_threads` 超过 8、`max_inflight_jobs` 超过 1024）→ `InvalidData`
         *  @note 所有者线程冷路径；可重复调用，后一次整体覆盖前一次；工作线程在第一次 `request` 时
         *        才创建（不依赖静态初始化启动线程）
         */
        Result<void> configure_async(const AsyncConfig& config) noexcept;

        /**
         *  @brief 提交一个文件来源的异步加载请求并返回独立票据
         *  @tparam T 已由 `AssetTraits<T>` 接入的资源类型
         *  @param relative_path 挂载根内相对路径（规则同 `load<T>`）
         *  @param options 选路、单次字节上限与资源组
         *  @return 成功返回票据（`Pending`）；失败时：未初始化 → `NotInitialized`；Draining → `Busy`；
         *          路径/键/组非法 → `InvalidData`；尚未挂载 → `IoError`；在途作业数达到上限或组在途
         *          作业数达到上限 → `CapacityExceeded`；内部内存或工作线程创建失败 → `OutOfBudget`
         *  @note 所有者线程调用，不阻塞 I/O；首次调用隐式执行 `start` 的冻结步骤，并绑定内置格式上下文；
         *        同一 `(相对路径, TypeCode, layout_index, view_version, variant, 请求格式键, 静态策略身份,
         *        LoadOptions::max_bytes)` 的未完成请求合并为一个作业（**组不进入合并键**：不同组的同键
         *        在途请求合并为一次读取/解析，共享同一发布修订与句柄），各票据独立持有结果；组只影响
         *        记账、组配额与按组释放：发布时按存活票据的请求组各自检查并计入组驻留配额，某组配额
         *        不足时该组票据以 `OutOfBudget` 失败，不影响达到额度的其它组；组在途请求数按该组尚未
         *        结算的作业数计（同键合并的票据共享一个作业）；
         *        文件不存在、选路/解码失败等在 `pump_completions` 结算后经票据 `error()` 报告
         */
        template <IsAssetType T>
        Result<AssetRequest<T>> request(std::string_view relative_path, RequestOptions options = {}) noexcept
        {
            const Detail::RequestSubmission submission = request_file(relative_path, options,
                to_asset_type_uint(AssetTraits<T>::kType), AssetTraits<T>::kLayoutIndex,
                AssetTraits<T>::kViewVersion, nullptr);
            if (submission.error != AssetError::None)
            {
                return submission.error;
            }
            return AssetRequest<T>(submission.record);
        }

        /**
         *  @brief 静态策略路径的异步请求：策略在消费者模块可见即参与去重键与选路（语义同 `request<T>`）
         */
        template <IsAssetType T, typename Policy>
        requires IsAssetPolicy<Policy>
        Result<AssetRequest<T>> request(std::string_view relative_path, RequestOptions options = {}) noexcept
        {
            const CodecDesc policy_codec = Detail::make_policy_codec_desc<Policy>();
            const Detail::RequestSubmission submission = request_file(relative_path, options,
                to_asset_type_uint(AssetTraits<T>::kType), AssetTraits<T>::kLayoutIndex,
                AssetTraits<T>::kViewVersion, &policy_codec);
            if (submission.error != AssetError::None)
            {
                return submission.error;
            }
            return AssetRequest<T>(submission.record);
        }

        /**
         *  @brief 所有者线程排空完成队列并在安全点发布/结算（非阻塞：不等待工作线程、不做 I/O）
         *  @param max_items 本次最多处理的完成数；0 表示处理当前队列中的全部完成
         *  @return 成功返回本次处理的完成数（发布 + 失败 + 取消）；未初始化 → `NotInitialized`；
         *          存在活动读批次 → `Busy`（不取走任何完成）
         *  @note 所有者线程调用；发布前校验缓存命中、新版本序与组/全局预算，失败/取消/关闭中的结果
         *        在所有者线程释放暂存；同时回收强引用为 0 的待回收旧修订
         */
        Result<std::size_t> pump_completions(std::size_t max_items = 0) noexcept;

        /**
         *  @brief 开启帧内只读批次（`start` 之后，同一时刻只允许一个活动批次）
         *  @return 成功返回只移批次令牌（析构即结束）；未初始化 → `NotInitialized`；尚未 `start` →
         *          `Busy`；已有活动批次 → `Busy`
         *  @note 所有者线程调用；批次活动期间结构性变化入口返回 `Busy`；Draining 期间允许开启只读批次
         */
        Result<AssetReadBatch> begin_read() noexcept;

        /**
         *  @brief 在活动读批次内解析一个已就绪槽位的只读视图（不分配、不加锁、不增减引用）
         *  @tparam T 期望的资源类型
         *  @param batch 活动读批次令牌
         *  @param handle 目标句柄
         *  @return 成功返回借用视图（寿命 = 批次生命期内所有者不再发布/修改）；失败：未初始化 →
         *          `NotInitialized`；令牌不属于当前活动批次 → `InvalidData`；哨兵/保留类型/代数为 0/
         *          未分配页/未存活/代数不符 → `InvalidHandle`；类型不一致 → `TypeMismatch`（先于槽位
         *          存活检查）；布局索引或视图版本不一致 → `LayoutMismatch`
         *  @note 所有者线程调用；失败不写日志、不格式化字符串
         */
        template <IsAssetType T>
        [[nodiscard]] Result<typename AssetTraits<T>::View> resolve(const AssetReadBatch& batch,
            AssetHandle handle) const noexcept
        {
            const Detail::ResolvePayload payload = Detail::resolve_read(batch, handle,
                to_asset_type_uint(AssetTraits<T>::kType), AssetTraits<T>::kLayoutIndex,
                AssetTraits<T>::kViewVersion);
            if (payload.error != AssetError::None)
            {
                return payload.error;
            }
            return AssetTraits<T>::make_view(payload.data, payload.size);
        }

        /**
         *  @brief 在活动读批次内批量解析（批量接口，保持输入顺序并逐项标错）
         *  @tparam T 期望的资源类型
         *  @param batch 活动读批次令牌
         *  @param handles 输入句柄序列（不修改）
         *  @param out_views 调用方提供的输出视图缓冲；长度必须 >= `handles.size()`；失败项写默认视图
         *  @param out_errors 调用方提供的逐项错误码缓冲；长度必须 >= `handles.size()`；成功项写 `None`
         *  @return 成功解析的项数（业务计数；失败项由 `out_errors` 逐项给出）
         *  @note 所有者线程调用；不为每项分配、不增减引用计数、不加锁、不写日志；
         *        参数缓冲长度不足是调用方违约：只写落在缓冲范围内的项，不越界（不抛异常）；
         *        逐项错误码集合同 `resolve<T>`
         */
        template <IsAssetType T>
        std::size_t resolve_batch(const AssetReadBatch& batch, std::span<const AssetHandle> handles,
            std::span<typename AssetTraits<T>::View> out_views, std::span<AssetError> out_errors) const noexcept
        {
            using View = typename AssetTraits<T>::View;
            const std::size_t count = handles.size();
            const std::size_t view_capacity = out_views.size();
            const std::size_t error_capacity = out_errors.size();
            std::size_t successes = 0;
            for (std::size_t index = 0; index < count; ++index)
            {
                const Detail::ResolvePayload payload = Detail::resolve_read(batch, handles[index],
                    to_asset_type_uint(AssetTraits<T>::kType), AssetTraits<T>::kLayoutIndex,
                    AssetTraits<T>::kViewVersion);
                if (payload.error != AssetError::None)
                {
                    if (index < error_capacity)
                    {
                        out_errors[index] = payload.error;
                    }
                    if (index < view_capacity)
                    {
                        out_views[index] = View{};
                    }
                    continue;
                }
                if (index < view_capacity)
                {
                    out_views[index] = AssetTraits<T>::make_view(payload.data, payload.size);
                }
                if (index < error_capacity)
                {
                    out_errors[index] = AssetError::None;
                }
                ++successes;
            }
            return successes;
        }

        /**
         *  @brief 同步热替换一个已发布槽位的修订（不换逻辑句柄与代数）
         *  @param handle 目标资源句柄（必须存活）
         *  @param relative_path 源文件在挂载根内的相对路径（规则同 `load<T>`）
         *  @param options 单次来源字节上限
         *  @param select 显式格式键与变体
         *  @return 成功返回槽位已切换到新修订；失败：未初始化 → `NotInitialized`；Draining / 读批次活动 →
         *          `Busy`；路径或键非法 → `InvalidData`；未挂载 → `IoError`；句柄无效/已释放/代数不符 →
         *          `InvalidHandle`；类型/布局来源无法解析（未注册类型）→ `UnknownFormat`；选路/解码错误
         *          同 `load<T>`；驻留或组预算不足 → `OutOfBudget`
         *  @note 所有者线程同步阻塞（读文件与解码在所有者线程）；成功时旧修订的槽引用被替换，旧租约继续
         *        持有旧修订；旧修订仍计入驻留与组预算，最后一个引用释放后由安全点回收；失败保留旧修订；
         *        替换同时移除并重建该槽的缓存条目（旧指纹条目不再命中）；新修订的工作序号递增，能阻止
         *        已完成但尚未发布的更早异步作业覆盖新修订
         */
        Result<void> reload(AssetHandle handle, std::string_view relative_path, LoadOptions options = {},
            SelectOptions select = {}) noexcept;

        /**
         *  @brief 按预算回收：卸载无外部租约的槽位并回收待回收旧修订，直到驻留字节不超过目标
         *  @param target_resident_bytes 目标驻留字节上限（含待回收旧修订）
         *  @return 达到目标返回成功；未初始化 → `NotInitialized`；读批次活动 → `Busy`；回收所有可回收项后
         *          仍高于目标（剩余项仍有外部租约）→ `OutOfBudget`
         *  @note 所有者线程调用；按类型编号升序、槽号升序扫描并卸载无外部租约的槽位（不记录访问热度、
         *        不做 LRU；不强删有租约的数据）；Draining 期间允许调用
         */
        Result<void> trim_to_budget(std::size_t target_resident_bytes) noexcept;

        /**
         *  @brief 创建一个资源组（`start` 前后均可；Draining 期间返回 `Busy`）
         *  @param desc 组名（合法键、1..63 字节、同管理器唯一）与可选组级预算
         *  @return 成功返回组 id（1..16，不复用）；未初始化 → `NotInitialized`；Draining → `Busy`；
         *          组名非法或重复 → `InvalidData`；组数达到 `kMaxAssetGroups` → `CapacityExceeded`
         *  @note 所有者线程冷路径；组只影响记账、组配额与按组释放，不做容量预留
         */
        Result<AssetGroupId> create_group(const AssetGroupDesc& desc) noexcept;

        /**
         *  @brief 撤销该组的成员关系并回收其待回收旧修订（无其它具名组成员时卸载成员槽位）
         *  @param group 组 id（`kAssetGroupDefault` 不可按组释放）
         *  @return 成功返回该组的成员关系已撤销（仅该组成员且无其它组成员时槽位同时卸载）；未初始化 →
         *          `NotInitialized`；读批次活动 → `Busy`；组 id 非法/未创建或为默认组 → `InvalidData`；
         *          任一成员仍有外部租约、任一组内旧修订仍被借用或该组仍有在途异步作业 → `Busy`
         *          （不产生部分释放）
         *  @note 所有者线程调用；先检查后动手；只撤本组的成员关系并扣减该组记账：修订仍属其它具名组时
         *        槽位与数据保留（`contains`/`acquire` 可读），最后一位具名组成员被释放时才卸载槽位；
         *        不触碰其它组或仅属默认组的资源
         */
        Result<void> release_group(AssetGroupId group) noexcept;

        /**
         *  @brief 把一个已发布修订的组归属改为指定组（调整组驻留记账）
         *  @param handle 目标句柄
         *  @param group 目标组（`kAssetGroupDefault` 表示移回默认组）
         *  @return 成功返回归属已更新（同组为幂等成功）；未初始化 → `NotInitialized`；句柄无效/代数不符 →
         *          `InvalidHandle`；组 id 非法/未创建 → `InvalidData`；修订同时归属多个具名组 →
         *          `Busy`（不隐式迁移其它组的成员关系，记账不变）；目标组驻留预算不足 → `OutOfBudget`
         *  @note 所有者线程调用；真实迁移：默认组或单具名组归属的修订迁到目标组，检查目标组驻留预算后
         *        扣减原组记账并计入目标组；不改修订、不影响借用；只读批次期间允许
         */
        Result<void> assign_group(AssetHandle handle, AssetGroupId group) noexcept;

        /**
         *  @brief 查询一个组的记账快照
         *  @return 成功返回驻留字节（按成员组逻辑计费，含待回收旧修订）与在途作业数；未初始化 →
         *          `NotInitialized`；组 id 非法/未创建/默认组 → `InvalidData`
         *  @note 所有者线程调用；同一修订是多个成员组时各组各计一次字节，各组之和可大于物理驻留
         */
        Result<AssetGroupStats> group_stats(AssetGroupId group) const noexcept;

    private:
        friend class Detail::ManagerOwner;
        friend struct Detail::ManagerAccess;
        friend struct Detail::AsyncAccess;
        template <IsAssetType T>
        friend class AssetRequest;

        AssetManager() noexcept = default;      // 只由私有 ManagerOwner 构造与析构，消费者不可直接构造或析构
        ~AssetManager() noexcept = default;

        // 由原始位构造句柄（AssetHandle 的构造只对 Factory = AssetManager 开放；定义在 AssetManager.cpp）
        static AssetHandle make_handle(std::uint32_t type_code, std::uint32_t generation, std::uint32_t slot) noexcept;

        // 异步请求提交（实现位于 src/Runtime/Async/AsyncOwner.cpp）
        Detail::RequestSubmission request_file(std::string_view relative_path, const RequestOptions& options,
            std::uint32_t type_code, std::uint16_t layout_index, std::uint32_t view_version,
            const CodecDesc* policy_codec) noexcept;

        // 由已转移的载荷与句柄构造租约（AssetRequest<T>::take 使用；AssetLease 的构造只对 AssetManager 开放）
        template <IsAssetType T>
        static Result<AssetLease<T>> wrap_lease(AssetHandle handle, const Detail::LeasePayload& payload) noexcept
        {
            return AssetLease<T>(handle, payload);
        }

        template <IsAssetType T>
        Result<AssetLease<T>> load_selected(std::string_view relative_path, SelectOptions select,
            LoadOptions options, const CodecDesc* policy_codec) noexcept
        {
            const Detail::LoadOutcome outcome = load_file(relative_path, options, select,
                to_asset_type_uint(AssetTraits<T>::kType), AssetTraits<T>::kLayoutIndex,
                AssetTraits<T>::kViewVersion, policy_codec);
            if (outcome.error != AssetError::None)
            {
                return outcome.error;
            }
            return AssetLease<T>(outcome.handle, outcome.payload);
        }

        template <IsAssetType T>
        Result<AssetLease<T>> load_memory_selected(std::span<const std::byte> bytes, SelectOptions select,
            LoadOptions options, const CodecDesc* policy_codec) noexcept
        {
            const Detail::LoadOutcome outcome = load_memory_bytes(bytes, options, select,
                to_asset_type_uint(AssetTraits<T>::kType), AssetTraits<T>::kLayoutIndex,
                AssetTraits<T>::kViewVersion, policy_codec);
            if (outcome.error != AssetError::None)
            {
                return outcome.error;
            }
            return AssetLease<T>(outcome.handle, outcome.payload);
        }

        Detail::LoadOutcome load_file(std::string_view relative_path, LoadOptions options, SelectOptions select,
            std::uint32_t type_code, std::uint16_t layout_index, std::uint32_t view_version,
            const CodecDesc* policy_codec) noexcept;
        Detail::LoadOutcome load_memory_bytes(std::span<const std::byte> bytes, LoadOptions options,
            SelectOptions select, std::uint32_t type_code, std::uint16_t layout_index,
            std::uint32_t view_version, const CodecDesc* policy_codec) noexcept;

        Result<std::size_t> save_size_impl(AssetHandle handle, const SaveOptions& options,
            const CodecDesc* policy_codec) noexcept;
        Result<void> save_to_file_impl(AssetHandle handle, std::string_view absolute_path,
            const SaveOptions& options, const CodecDesc* policy_codec) noexcept;
        Result<std::size_t> save_to_memory_impl(AssetHandle handle, std::span<std::byte> out,
            const SaveOptions& options, const CodecDesc* policy_codec) noexcept;

        Detail::ManagerState*   m_state                 = nullptr;     // init 建立、shutdown 完成后为空
        std::uint32_t           m_max_generation_issued = 0;           // 本模块装载期已发出代数最大值；跨 shutdown/init 保留
    };

    template <IsAssetType T>
    Result<AssetLease<T>> AssetRequest<T>::take() noexcept
    {
        if (m_record == nullptr)
        {
            return AssetError::InvalidHandle;
        }
        const Detail::RequestTake taken = Detail::request_take(m_record);
        if (taken.error != AssetError::None)
        {
            return taken.error;
        }
        return AssetManager::wrap_lease<T>(taken.handle, taken.payload);
    }
} // namespace ID::Asset
