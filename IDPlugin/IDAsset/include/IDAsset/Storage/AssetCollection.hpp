#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetHandle.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Runtime/AssetByteLease.hpp"
#include "IDAsset/Storage/AssetCatalog.hpp"
#include "IDAsset/Storage/AssetPackage.hpp"

/**
 *  资产集合桥（`AssetCollection`）：原子导出依赖集合、按根 ID 读回硬依赖闭包、打包 `.idpak`。
 *
 *  能力与边界：
 *  - 导出：调用方给出显式条目（句柄 + 元数据 + 可选稳定 ID）、显式引用（硬/软）与显式根；
 *    导出器把临时键登记为持久 128 位稳定 ID（未指定时按内容确定性派生），按稳定 ID 去重，
 *    用 `AssetManager::save_size` / `save_to_memory` 写出各项文件，最后以 `catalog.json` 原子发布
 *    一个新目录快照。既有快照的条目文件与目录条目不会被覆盖或删除；冲突一律失败并回滚本次新写出的
 *    文件；失败路径不留下可见的半成品目录；
 *  - 引用只重写目录级（以及内置默认 IDAS 路径的 META 级）引用；载荷内嵌的 ID 引用（例如网格材质槽、
 *    模型节点绑定这类写在业务载荷字节里的引用）当前**不支持重写**：条目声明
 *    `has_embedded_references = true` 或引用声明 `CollectionReferenceKind::Embedded` 时导出返回
 *    `UnsupportedOperation`，不假装成功；
 *  - 读回：可仅打开导出目录或仅打开由导出目录打成的 `.idpak` 包（`catalog.json` 是包内一个条目）。
 *    `load_collection_closure` 以根 ID 计算硬依赖闭包，逐项读字节并经 `AssetManager::load_memory_as`
 *    加载为独立修订，由闭包对象强持有全部 `AssetByteLease`；软依赖只保留 ID（不加载、不校验存在），
 *    硬依赖成环返回 `DependencyCycle`（诊断文本给出环路径），缺失硬依赖返回 `MissingDependency`，
 *    目录声明的类型与文件内容类型不符时返回 `TypeMismatch`（由 Manager 的加载路径判定）；
 *  - 失败回滚：导出失败删除本次新写出的条目文件、不改既有 `catalog.json`；闭包加载失败释放已取得的
 *    租约并尽力卸载已发布的槽位，不留下半成品闭包；
 *  - 不负责：运行期热更新、补丁覆盖优先级、语言/平台回退（目录层只提供 `open_overlay` 与 tombstone），
 *    以及内嵌 ID 的载荷级重写。
 *
 *  线程与生命周期：
 *  - 全部入口由所有者线程串行调用（与 `AssetManager` 同一线程契约），不加内部锁；
 *  - 导出的句柄必须仍然存活；导出期间持有每个输入句柄的一份额外字节租约，返回前全部释放；
 *  - `AssetCollectionMount` 与 `AssetCollectionClosure` 只移不可拷贝；成员/目录视图指向对象内部存储，
 *    在 `close()` 或对象析构后失效；`AssetCollectionClosure::acquire` 返回的新租约独立持有修订，
 *    可在任意线程析构或 `reset()`；
 *  - 闭包加载的成员会占用 Manager 槽位与驻留预算：闭包存活期间占用，闭包析构只释放租约，槽位与修订
 *    仍按 `load_memory` 的既有语义留在 Manager 中，直到 `unload` / `clear` / `shutdown`。
 */

namespace ID::Asset
{
    namespace Detail
    {
        struct CollectionAccess;
    } // namespace Detail

    inline constexpr std::size_t    kCollectionMaxItems                 = 256;                      // 单次导出显式条目上限
    inline constexpr std::size_t    kCollectionMaxReferences            = 1024;                     // 单次导出显式引用上限
    inline constexpr std::size_t    kCollectionMaxRoots                 = 64;                       // 单次导出或读回的根数上限
    inline constexpr std::size_t    kCollectionMaxEntryBytes            = 128u * 1024u * 1024u;      // 单个条目文件字节上限
    inline constexpr std::size_t    kCollectionDefaultMaxEntryBytes     = 64u * 1024u * 1024u;       // 闭包读回默认单条目上限
    inline constexpr std::size_t    kCollectionDefaultMaxPackageBytes   = 256u * 1024u * 1024u;      // 默认包文件长度上限

    /**
     *  引用种类：目录/META 级引用受支持；载荷内嵌引用当前不支持重写。
     */
    enum class CollectionReferenceKind : std::uint8_t
    {
        Meta        = 0,    // 目录级引用（内置默认 IDAS 路径同时写入 META）：重写为稳定 ID
        Embedded    = 1,    // 载荷字节内嵌的 ID 引用：不支持重写，导出返回 UnsupportedOperation
    };

    /**
     *  导出的显式条目输入（只在本次 `export_collection` 调用期间有效，字符串按视图借用）。
     */
    struct CollectionExportItem
    {
        std::string_view    temp_key{};                         // 调用方临时键（合法键、1..63 字节、同批唯一）
        AssetHandle         handle{};                           // 已发布资源句柄（必须存活）
        std::string_view    type_key{};                         // 记录的类型键；必须与句柄实际类型一致（否则 TypeMismatch）
        std::string_view    layout_key{};                       // 布局键；空 = `default`；必须与句柄实际布局一致
        std::string_view    format_key{};                       // 持久格式键；空 = 仅内置 Blob/Text 取 `idas.v1`，其它类型返回 InvalidData
        std::string_view    variant{};                          // 变体键（空 = 默认变体）
        std::uint32_t       revision                = 1;        // 修订号（>= 1）
        AssetId             stable_id{};                        // 可空；非空 = 调用方指定的持久稳定 ID（冲突即失败）
        bool                has_embedded_references = false;    // true = 载荷内嵌了需要重写的 ID：导出返回 UnsupportedOperation
    };

    static_assert(std::is_trivially_copyable_v<CollectionExportItem>, "CollectionExportItem 必须可平凡复制");
    static_assert(std::is_standard_layout_v<CollectionExportItem>, "CollectionExportItem 必须标准布局");

    /**
     *  导出的显式引用输入（只在本次 `export_collection` 调用期间有效）。
     *
     *  目标二选一：`target_temp_key` 指向同批条目（引用被重写为该条目的稳定 ID）；或 `target_id`
     *  指向本批之外的外部目标（只允许软依赖，硬依赖外部目标返回 `MissingDependency`）。
     */
    struct CollectionReference
    {
        std::string_view        owner_temp_key{};                   // 引用方临时键（必须是同批条目）
        std::string_view        target_temp_key{};                  // 目标临时键（同批条目）
        AssetId                 target_id{};                        // 目标持久 ID（本批之外的外部目标）
        std::string_view        target_type_key{};                  // 目标期望类型键（必填合法键）
        bool                    is_hard             = true;         // 硬依赖 = true；软依赖 = false
        CollectionReferenceKind kind                = CollectionReferenceKind::Meta;
    };

    static_assert(std::is_trivially_copyable_v<CollectionReference>, "CollectionReference 必须可平凡复制");
    static_assert(std::is_standard_layout_v<CollectionReference>, "CollectionReference 必须标准布局");

    /**
     *  导出结果中的一个持久条目（跨模块 POD；字符串字段以 NUL 结尾）。
     */
    struct CollectionExportedEntry
    {
        char            temp_key[kMaxKeyBytes + 1]                      = {};   // 该条目首个输入临时键（仅本次会话）
        AssetId         asset_id{};
        char            relative_path[kAssetRelativePathMaxBytes + 1]   = {};   // 导出目录内的规范相对路径
        char            type_key[kMaxKeyBytes + 1]                      = {};
        char            format_key[kMaxKeyBytes + 1]                    = {};
        char            layout_key[kMaxKeyBytes + 1]                    = {};
        char            variant[kMaxVariantBytes + 1]                   = {};
        std::uint32_t   revision                                        = 1;
        bool            is_root                                         = false;
    };

    static_assert(std::is_trivially_copyable_v<CollectionExportedEntry>, "CollectionExportedEntry 必须可平凡复制");
    static_assert(std::is_standard_layout_v<CollectionExportedEntry>, "CollectionExportedEntry 必须标准布局");

    /**
     *  导出摘要（业务计数，不是错误码）。
     */
    struct CollectionExportSummary
    {
        std::uint32_t   written_entry_count         = 0;    // 本次新写出的条目文件数
        std::uint32_t   reused_entry_count          = 0;    // 复用既有同内容文件的条目数
        std::uint32_t   deduplicated_item_count     = 0;    // 被去重合并的输入条目数（相同稳定 ID 合并）
        std::uint32_t   published_entry_count       = 0;    // 发布后的目录条目总数（既有 + 本次新增）
        std::size_t     written_bytes               = 0;    // 本次新写出的条目文件字节合计
    };

    /**
     *  @brief 原子导出一个依赖集合：写出条目文件并以 `catalog.json` 快照发布
     *  @param directory 目标目录绝对路径（UTF-8；必须已存在且是目录）
     *  @param items 显式条目数组（1..`kCollectionMaxItems` 项；临时键唯一、键与句柄元数据必须一致）
     *  @param references 显式引用数组（0..`kCollectionMaxReferences` 项）
     *  @param root_temp_keys 显式根临时键数组（1..`kCollectionMaxRoots` 项）
     *  @param out_entries 调用方提供的条目输出缓冲；容量必须 >= 导出集合的唯一条目数，失败时不写入
     *  @return 成功返回摘要；失败：`NotInitialized`（Manager 未初始化）、`Busy`（Draining）、
     *          `InvalidData`（目录/键/条目/引用/根非法、稳定 ID 冲突、既有目录冲突、文件内容冲突）、
     *          `TypeMismatch` / `LayoutMismatch`（条目元数据与句柄实际类型/布局不一致，或同批引用的
     *          目标类型与目标条目不一致）、`MissingDependency`（根或引用目标缺失、外部硬依赖）、
     *          `DependencyCycle`（硬依赖成环）、`UnsupportedOperation`（载荷内嵌引用）、
     *          `InvalidHandle`（句柄无效或已卸载）、`IoError`（目录/文件读写失败）、
     *          `OutOfBudget`（超过单条目/缓冲/内存限制）、`CapacityExceeded`（导出条目或目录条目超过上限）
     *  @note 只导出从显式根经硬引用可达的条目闭包；软引用只写入目录（以及内置默认 IDAS 路径的 META），
     *        不作为导出可达条件；未指定稳定 ID 的条目按内容确定性派生 128 位 ID，碰撞以完整内容比较
     *        判定并确定性重选；稳定 ID 相同的同内容条目合并为一个条目；
     *        写出的条目文件路径固定为 `<稳定 ID 的 32 位小写十六进制>.idasset`；
     *        既有文件内容不同即失败，不覆盖旧快照内容；发布失败或中途失败时删除本次新写出的文件；
     *        写入 `catalog.json` 是唯一可见提交点，既有 `catalog.json` 的条目被保留（同 ID 且字段与依赖
     *        完全一致视为复用）；内置 `Mesh`/`Model`/`Material` 等既有 codec 的 IDAS META 不写依赖字段，
     *        这些类型的依赖拓扑由目录条目承担
     */
    ID_ASSET_API Result<CollectionExportSummary> export_collection(
        std::string_view directory,
        std::span<const CollectionExportItem> items,
        std::span<const CollectionReference> references,
        std::span<const std::string_view> root_temp_keys,
        std::span<CollectionExportedEntry> out_entries) noexcept;

    /**
     *  @brief 把导出目录打成 `.idpak` v1 资源包（`catalog.json` 与全部非 tombstone 条目文件）
     *  @param directory 导出目录绝对路径（UTF-8；必须已存在且含合法 `catalog.json`）
     *  @param absolute_package_path 目标包文件绝对路径（UTF-8）
     *  @return 成功返回包文件已原子替换；失败：`InvalidData`（目录/路径/目录条目非法）、
     *          `IoError`（目录或文件缺失、读失败、包写出失败；既有包文件不变）、
     *          `OutOfBudget`（单条目/包大小或内存超过限制）、`CapacityExceeded`（包条目数超限）
     *  @note 包内 `catalog.json` 条目与目录 `catalog.json` 字节完全一致；包条目按目录相对路径存放，
     *        资产 ID 与目录条目一致；写出确定性由 `write_package_file` 保证
     */
    ID_ASSET_API Result<void> write_collection_package(
        std::string_view directory,
        std::string_view absolute_package_path) noexcept;

    /**
     *  集合存放大类。
     */
    enum class CollectionStorage : std::uint8_t
    {
        Directory   = 0,    // 只挂载导出目录（`catalog.json` + 散文件条目）
        Package     = 1,    // 只挂载 `.idpak` 包（包内 `catalog.json` 条目 + 条目文件）
    };

    /**
     *  读取集合闭包的选项。
     */
    struct CollectionClosureOptions
    {
        std::size_t max_entry_bytes         = kCollectionDefaultMaxEntryBytes;      // 单条目字节上限；0 = 默认值
        std::size_t max_total_entry_bytes   = 0;                                    // 已读条目字节合计上限；0 = 不另设上限
    };

    /**
     *  闭包成员视图（字符串指向所属 `AssetCollectionClosure` 内部存储，关闭后失效）。
     */
    struct CollectionClosureMember
    {
        AssetId             asset_id{};
        AssetHandle         handle{};
        std::string_view    type_key{};
        std::string_view    format_key{};
        std::string_view    layout_key{};
        std::string_view    variant{};
        std::string_view    relative_path{};
        std::uint32_t       revision            = 1;
        bool                is_root             = false;
        bool                is_fully_resident   = true;     // 经 load_memory_as 加载：单个不可变修订整体驻留
    };

    /**
     *  强持有硬依赖闭包的只读句柄集合。
     *
     *  - 每个成员持有一份 `AssetByteLease`（强持有固定修订）；成员顺序与目录硬依赖闭包顺序一致
     *    （根在前，根内按硬依赖 ID 升序深度优先）；
     *  - 只移不可拷贝；`close()` 或析构释放全部租约并释放内部存储（不卸载 Manager 槽位）；
     *  - `acquire()` 只允许所有者线程调用，返回的新租约可独立持有并跨线程释放。
     */
    class ID_ASSET_API AssetCollectionClosure
    {
    public:
        AssetCollectionClosure() noexcept = default;

        ~AssetCollectionClosure() noexcept;

        AssetCollectionClosure(const AssetCollectionClosure&) = delete;
        AssetCollectionClosure& operator=(const AssetCollectionClosure&) = delete;

        AssetCollectionClosure(AssetCollectionClosure&& other) noexcept;
        AssetCollectionClosure& operator=(AssetCollectionClosure&& other) noexcept;

        /**
         *  @brief 闭包是否持有成员
         */
        [[nodiscard]] bool is_open() const noexcept;

        /**
         *  @brief 闭包成员数
         */
        [[nodiscard]] std::size_t member_count() const noexcept;

        /**
         *  @brief 全部成员视图（顺序同目录硬依赖闭包）
         *  @return 视图区间；未打开时为空 span；视图在 `close()` 或析构后失效
         */
        [[nodiscard]] std::span<const CollectionClosureMember> members() const noexcept;

        /**
         *  @brief 按持久 ID 查找闭包成员
         *  @return 找到返回成员视图指针；未找到、ID 为空或已关闭返回 nullptr
         */
        [[nodiscard]] const CollectionClosureMember* find(const AssetId& asset_id) const noexcept;

        /**
         *  @brief 对闭包成员取得一份新租约（指向同一不可变修订）
         *  @param asset_id 闭包成员的持久 ID
         *  @return 成功返回新租约；失败：未打开或 ID 不在闭包 → `InvalidHandle`；Manager 拒绝
         *          （未初始化 `NotInitialized`、Draining `Busy`、槽位失效 `InvalidHandle`）
         *  @note 所有者线程调用
         */
        [[nodiscard]] Result<AssetByteLease> acquire(const AssetId& asset_id) const noexcept;

        /**
         *  @brief 列出闭包成员声明过的软依赖 ID（去重、按 ID 字节升序；软依赖不加载）
         *  @param out 输出缓冲；容量不足返回 `OutOfBudget`
         *  @return 成功返回写入的 ID 数；未打开返回 `InvalidHandle`
         */
        [[nodiscard]] Result<std::size_t> soft_dependencies(std::span<AssetId> out) const noexcept;

        /**
         *  @brief 关闭闭包并释放全部强持有租约与内部存储（幂等）
         */
        void close() noexcept;

    private:
        friend struct Detail::CollectionAccess;

        explicit AssetCollectionClosure(void* impl) noexcept
            : m_impl(impl)
        {
        }

        void* m_impl = nullptr;     // 私有闭包实现；空表示未打开
    };

    /**
     *  集合只读快照挂载点：目录或 `.idpak` 包，持有不可变目录快照。
     *
     *  线程契约：打开后只读，`catalog()` 与读回可并发；`close()`、移动与析构必须与其它成员串行。
     */
    class ID_ASSET_API AssetCollectionMount
    {
    public:
        AssetCollectionMount() noexcept = default;

        ~AssetCollectionMount() noexcept;

        AssetCollectionMount(const AssetCollectionMount&) = delete;
        AssetCollectionMount& operator=(const AssetCollectionMount&) = delete;

        AssetCollectionMount(AssetCollectionMount&& other) noexcept;
        AssetCollectionMount& operator=(AssetCollectionMount&& other) noexcept;

        /**
         *  @brief 打开一个导出目录（读取 `<directory>/catalog.json`）
         *  @param directory 导出目录绝对路径（UTF-8；必须已存在且是目录）
         *  @param max_catalog_bytes 目录文件字节上限；0 或超过 `kCatalogMaxFileBytes` 时取后者
         *  @return 成功返回挂载点；失败：`InvalidData`（目录路径非法或目录文件非法）、
         *          `IoError`（目录/目录文件不存在或读失败）、`OutOfBudget`（超过字节预算或分配失败）
         */
        [[nodiscard]] static Result<AssetCollectionMount> open_directory(std::string_view directory,
            std::size_t max_catalog_bytes = kCatalogMaxFileBytes) noexcept;

        /**
         *  @brief 打开一个 `.idpak` 包并解析包内 `catalog.json` 条目
         *  @param absolute_package_path 包文件绝对路径（UTF-8）
         *  @param max_package_bytes 包文件长度上限
         *  @param max_index_bytes 索引区字节上限；0 或超过 `kIdpakMaxIndexBytes` 时取后者
         *  @return 成功返回挂载点；失败：`InvalidData`（包或目录非法）、`IoError`（包或 `catalog.json`
         *          条目缺失、读失败）、`OutOfBudget`（超过预算或分配失败）、
         *          `UnsupportedOperation` / `UnsupportedVersion`（包协议错误）
         */
        [[nodiscard]] static Result<AssetCollectionMount> open_package(std::string_view absolute_package_path,
            std::size_t max_package_bytes = kCollectionDefaultMaxPackageBytes,
            std::size_t max_index_bytes = kIdpakMaxIndexBytes) noexcept;

        /**
         *  @brief 挂载点是否已打开
         */
        [[nodiscard]] bool is_open() const noexcept;

        /**
         *  @brief 存储大类（目录或包）；未打开时返回 `Directory`
         */
        [[nodiscard]] CollectionStorage storage_kind() const noexcept;

        /**
         *  @brief 取得不可变目录快照
         *  @return 已打开返回指针；未打开返回 nullptr；指针在关闭或析构前有效
         */
        [[nodiscard]] const AssetCatalog* catalog() const noexcept;

        /**
         *  @brief 关闭挂载点并释放目录与包快照（幂等）
         */
        void close() noexcept;

    private:
        friend Result<AssetCollectionClosure> load_collection_closure(const AssetCollectionMount& mount,
            std::span<const AssetId> root_ids, const CollectionClosureOptions& options) noexcept;

        explicit AssetCollectionMount(void* impl) noexcept
            : m_impl(impl)
        {
        }

        void* m_impl = nullptr;     // 私有挂载点实现；空表示未打开
    };

    /**
     *  @brief 按根 ID 加载硬依赖拓扑闭包并强持有全部成员
     *  @param mount 已打开的集合挂载点（目录或包）
     *  @param root_ids 根持久 ID 数组（1..`kCollectionMaxRoots` 个非空 ID）
     *  @param options 读回选项（单条目与合计字节上限）
     *  @return 成功返回闭包；失败：`InvalidData`（挂载点未打开、根非法、条目字节不是合法容器）、
     *          `CapacityExceeded`（根数超过上限）、`MissingDependency`（根或硬依赖目标不存在/为 tombstone、
     *          条目文件缺失）、`DependencyCycle`（硬依赖成环，诊断文本给出环路径）、
     *          `TypeMismatch` / `LayoutMismatch` / `UnknownFormat` / `UnsupportedOperation` /
     *          `UnsupportedVersion`（条目声明与文件内容不符或类型不支持）、`NotInitialized` /
     *          `Busy`（Manager 未初始化或 Draining）、`OutOfBudget`（字节预算或内存不足）、
     *          `IoError`（读文件失败）
     *  @note 所有者线程调用；逐项经 `load_memory_as` 加载并用 `SelectOptions{format_key, variant}`
     *        固定格式与变体；软依赖不加载、不校验存在；条目为 IDAS 容器且头内资产 ID 非空时必须与
     *        目录条目 ID 一致；失败路径释放已取得租约并尽力卸载已发布的槽位；
     *        闭包存活期间占用 Manager 槽位与驻留预算
     */
    ID_ASSET_API Result<AssetCollectionClosure> load_collection_closure(const AssetCollectionMount& mount,
        std::span<const AssetId> root_ids, const CollectionClosureOptions& options = {}) noexcept;

    /**
     *  @brief 按根 ID 的 32 位十六进制文本加载硬依赖拓扑闭包（语义同 `AssetId` 重载）
     *  @param root_id_hex 根 ID 的十六进制文本数组（每个必须为 32 个十六进制字符）
     *  @return 成功返回闭包；失败错误码同上一重载，另有非法十六进制文本 → `InvalidData`
     */
    ID_ASSET_API Result<AssetCollectionClosure> load_collection_closure(const AssetCollectionMount& mount,
        std::span<const std::string_view> root_id_hex, const CollectionClosureOptions& options = {}) noexcept;
} // namespace ID::Asset
