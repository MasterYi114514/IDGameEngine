#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Storage/AssetFormat.hpp"
#include "IDAsset/Storage/AssetSource.hpp"

/**
 *  散文件目录（`catalog.json`）：持久 128 位 ID → 类型 / 规范相对路径 / 修订 / 硬软依赖。
 *
 *  用途与边界：
 *  - 目录是一个目录内的 `catalog.json`（UTF-8 JSON，由 IDJson 严格读写），条目指向同目录下的散文件；
 *    消费者在新进程里 `AssetCatalog::open_file("<dir>/catalog.json")` 后按 ID 查出 `relative_path`，
 *    再用既有 `AssetManager::mount("<dir>")` 与 `load<T>(relative_path)` 读回资源——目录与 Manager 之间
 *    没有新增桥接 API，也不需要上次进程的缓存；
 *  - 目录只描述 ID、类型/格式/布局/变体、路径、修订与依赖强度，不携带内存映像、句柄或运行时对象；
 *    `AssetHandle` 永远不进入目录文件；
 *  - 目录文件由 `serialize_catalog` / `write_catalog_file` 确定性写出：条目按 ID 字节升序、字段顺序固定、
 *    依赖先硬后软且各自按 ID 升序去重、硬依赖覆盖同名软依赖、无时间戳与随机量，相同输入字节完全相同；
 *    `write_catalog_file` 把 `catalog.json` 作为**最后一步**原子发布（各条目文件由调用方先写出），
 *    失败路径不留下可见的目录替换；
 *  - 覆盖与删除标记：`open_overlay` 按层合并多个目录文件（低优先级在前、高优先级在后），高优先级同 ID
 *    条目整体覆盖低优先级条目；`deleted = true` 的 tombstone 条目在合并结果里显式保留（`is_tombstone`），
 *    不是"查不到"；同一文件内重复 ID、重复依赖 ID 与非法字段一律拒绝（`InvalidData`）；
 *  - 语言/平台回退未实现：`variant` 只作为条目字段存储与查询，不做多候选自动挑选；
 *  - 快照寿命：`AssetCatalog` 是不可变快照的值对象，旧快照在被持有期间始终有效；目录切换即换一个新快照。
 *
 *  `catalog.json` 结构（v1，根对象只允许这两个键）：
 *      { "catalog_version": 1,
 *        "entries": [ { "id": "<32 位小写十六进制>", "type": "id.blob", "format": "idas.v1",
 *                       "layout": "default", "variant": "", "path": "blob/xx.idasset",
 *                       "revision": 1, "deleted": false,
 *                       "dependencies": [ { "id": "<...>", "type": "id.text", "strength": 1 } ] } ] }
 *  每个条目必须给出全部九个字段（`deleted = true` 时 `path`/`format`/`layout`/`variant` 为空串且
 *  `dependencies` 为空数组）；`strength` 1 = 硬依赖、0 = 软依赖。
 */

namespace ID::Asset
{
    inline constexpr std::uint32_t  kCatalogVersion         = 1;
    inline constexpr std::size_t    kCatalogMaxFileBytes    = 4u * 1024u * 1024u;
    inline constexpr std::uint32_t  kCatalogMaxEntries      = 4096;
    inline constexpr std::string_view kCatalogFileName      = "catalog.json";

    /**
     *  AssetId 的文本表示：32 个小写十六进制字符 + 结尾 NUL。
     */
    struct AssetIdHex
    {
        char text[kAssetIdBytes * 2 + 1] = {};
    };

    /**
     *  @brief 把 AssetId 写成 32 个小写十六进制字符（规范字节序，前导零保留）
     */
    ID_ASSET_API AssetIdHex format_asset_id_hex(const AssetId& asset_id) noexcept;

    /**
     *  @brief 解析 32 个十六进制字符的 AssetId 文本（大小写不限；长度不为 32 或含非法字符返回空）
     */
    ID_ASSET_API std::optional<AssetId> parse_asset_id_hex(std::string_view text) noexcept;

    /**
     *  目录条目的依赖视图（字符串指向所属快照）。
     */
    struct CatalogDependency
    {
        AssetId             asset_id{};             // 目标条目的持久 ID
        std::string_view    type_key{};             // 期望类型键
        bool                is_hard     = true;     // 硬依赖 = true；软依赖 = false
    };

    /**
     *  目录条目的只读视图（字符串与依赖数组指向所属 `AssetCatalog` 的不可变快照，关闭后失效）。
     */
    struct CatalogEntry
    {
        AssetId                             asset_id{};
        std::string_view                    type_key{};
        std::string_view                    format_key{};
        std::string_view                    layout_key{};
        std::string_view                    variant{};
        std::string_view                    relative_path{};    // 规范相对路径（tombstone 为空串）
        std::uint32_t                       revision            = 1;
        bool                                is_tombstone        = false;
        std::span<const CatalogDependency>  dependencies{};     // 硬依赖在前、软依赖在后，各自按 ID 升序
    };

    /**
     *  硬依赖环诊断结果。
     */
    struct CatalogCycleReport
    {
        bool        has_cycle       = false;
        std::size_t cycle_id_count  = 0;    // 环路径需要的 ID 数（首尾为同一 ID）
        std::size_t ids_written     = 0;    // 实际写入输出缓冲的 ID 数（= min(cycle_id_count, out.size())）
    };

    /**
     *  写出目录的依赖输入（跨模块 POD）。
     */
    struct CatalogRecordDependency
    {
        AssetId     asset_id{};
        char        type_key[kMaxKeyBytes + 1] = {};       // 1..kMaxKeyBytes 字节类型键，NUL 结尾
        bool        is_hard = true;
    };

    /**
     *  写出目录的条目输入（跨模块 POD）。字符串字段为以 NUL 结尾的 UTF-8 文本。
     */
    struct CatalogRecord
    {
        AssetId                 asset_id{};
        char                    type_key[kMaxKeyBytes + 1]          = {};
        char                    format_key[kMaxKeyBytes + 1]        = {};
        char                    layout_key[kMaxKeyBytes + 1]        = {};
        char                    variant[kMaxVariantBytes + 1]       = {};
        char                    relative_path[kAssetRelativePathMaxBytes + 1] = {};
        std::uint32_t           revision                            = 1;
        bool                    is_tombstone                        = false;
        std::uint32_t           dependency_count                    = 0;
        CatalogRecordDependency dependencies[kMaxDependencies]     = {};
    };

    static_assert(std::is_trivially_copyable_v<CatalogRecord>, "CatalogRecord 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<CatalogRecord>, "CatalogRecord 必须标准布局");

    /**
     *  @brief 把记录序列化为规范 `catalog.json` 字节（确定性，不写文件）
     *  @param records 条目数组；ID 必须非空且互不相同（重复返回 `InvalidData`），顺序不限（内部按 ID 排序）
     *  @param out 输出缓冲；容量不足时不写入并返回 `OutOfBudget`
     *  @return 成功返回写入字节数（不含结尾 NUL）；失败：`InvalidData`（键/变体/路径/修订/依赖非法、
     *          类型键与依赖目标非法、条目数越界或重复 ID）、`OutOfBudget`（缓冲容量不足或分配失败）
     *  @note 相同记录集合产生相同字节：条目按 ID 字节升序、字段顺序固定、依赖硬在前软在后并按 ID 升序去重
     *        （同一目标 ID 同时为硬与软时保留硬依赖）、无时间戳与随机量
     */
    ID_ASSET_API Result<std::size_t> serialize_catalog(std::span<const CatalogRecord> records,
        std::span<std::byte> out) noexcept;

    /**
     *  @brief 原子发布目录：把记录写成 `<directory>/catalog.json`（临时文件 → 刷新 → 原子替换）
     *  @param directory 目标目录绝对路径（UTF-8；必须已存在且是目录，按挂载根语法检查）
     *  @param records 条目数组（校验与确定性规则同 `serialize_catalog`）
     *  @return 成功返回 `catalog.json` 已原子替换；失败：`InvalidData`（目录或记录非法）、
     *          `IoError`（目录不存在、非目录或写入/替换失败；既有 `catalog.json` 保持不变）、
     *          `OutOfBudget`（分配失败）
     *  @note 调用方须先写出条目文件再调用本入口，使 `catalog.json` 成为最后发布的可见提交点；
     *        本入口只写 `catalog.json`，不写、不改、不删除任何条目文件
     */
    ID_ASSET_API Result<void> write_catalog_file(std::string_view directory,
        std::span<const CatalogRecord> records) noexcept;

    /**
     *  目录只读快照（一个 `catalog.json`，或按层合并后的结果）。
     *
     *  线程契约：打开后只读，`entries` / `find` / `hard_closure` / `find_hard_cycle` 可在多线程并发调用；
     *  `close()`、移动与析构必须与其它成员串行。
     */
    class ID_ASSET_API AssetCatalog
    {
    public:
        AssetCatalog() noexcept = default;

        ~AssetCatalog() noexcept;

        AssetCatalog(const AssetCatalog&) = delete;
        AssetCatalog& operator=(const AssetCatalog&) = delete;

        AssetCatalog(AssetCatalog&& other) noexcept;
        AssetCatalog& operator=(AssetCatalog&& other) noexcept;

        /**
         *  @brief 读取一个目录文件并建立只读快照
         *  @param absolute_path `catalog.json` 的绝对路径（UTF-8）
         *  @param max_bytes 目录文件字节上限；超过返回 `OutOfBudget`
         *  @return 成功返回快照；失败：`InvalidData`（路径非法、JSON 非法、版本不符、未知/缺失字段、
         *          重复 ID、重复依赖、非法键/路径/修订）、`IoError`（打开或读取失败）、
         *          `OutOfBudget`（超过字节预算或分配失败）
         */
        [[nodiscard]] static Result<AssetCatalog> open_file(std::string_view absolute_path,
            std::size_t max_bytes = kCatalogMaxFileBytes) noexcept;

        /**
         *  @brief 从内存字节解析目录（严格校验同 `open_file`）
         *  @return 成功返回快照；失败同 `open_file`（不产生 `IoError`）
         *  @note 输入缓冲不保留：解析结果复制到快照自己的存储
         */
        [[nodiscard]] static Result<AssetCatalog> parse(std::span<const std::byte> bytes) noexcept;

        /**
         *  @brief 按层合并多个目录文件（低优先级在前、高优先级在后）
         *  @param layer_paths 各层 `catalog.json` 的绝对路径（UTF-8）
         *  @return 成功返回合并后的不可变快照：高优先级同 ID 条目整体覆盖低优先级条目，tombstone 覆盖后
         *          在结果中显式保留；失败：任一层非法 → `InvalidData`；层数超过 `kCatalogMaxEntries`
         *          或条目总数超过 `kCatalogMaxEntries` → `CapacityExceeded`；读取失败 → `IoError`；
         *          超过单层字节预算或分配失败 → `OutOfBudget`
         *  @note 合并结果是一个新快照，不修改任何层文件；已有快照不受影响
         */
        [[nodiscard]] static Result<AssetCatalog> open_overlay(
            std::span<const std::string_view> layer_paths) noexcept;

        /**
         *  @brief 快照是否已打开
         */
        [[nodiscard]] bool is_open() const noexcept;

        /**
         *  @brief 条目数量（含 tombstone）
         */
        [[nodiscard]] std::size_t entry_count() const noexcept;

        /**
         *  @brief 全部条目的只读视图（按 ID 字节升序）
         *  @return 视图区间；未打开时为空 span
         *  @note 视图指向本对象的不可变快照，`close()` 后失效
         */
        [[nodiscard]] std::span<const CatalogEntry> entries() const noexcept;

        /**
         *  @brief 按 ID 查找条目（含 tombstone）
         *  @param asset_id 目标 128 位 ID
         *  @return 找到返回条目视图指针；未找到、ID 为空或未打开返回 nullptr
         *  @note tombstone 条目同样返回；用 `is_tombstone` 区分"已显式删除"与"不存在"
         */
        [[nodiscard]] const CatalogEntry* find(const AssetId& asset_id) const noexcept;

        /**
         *  @brief 计算从根 ID 出发的硬依赖闭包（含各根自身），按发现顺序去重
         *  @param roots 根 ID 数组；任一为空 ID 返回 `InvalidData`
         *  @param out 输出缓冲；容量不足时不写满并返回 `OutOfBudget`
         *  @return 成功返回写入的 ID 数（每个 ID 只出现一次）；失败：根或硬依赖目标不存在或为 tombstone →
         *          `MissingDependency`（诊断文本指明缺失的 ID）；硬依赖成环 → `DependencyCycle`；
         *          未打开 → `InvalidData`；分配失败 → `OutOfBudget`
         *  @note 顺序确定：按 roots 给定顺序，每个根先自身再按依赖 ID 升序深度优先；
         *        软依赖不参与闭包；只读快照，不加载任何文件
         */
        [[nodiscard]] Result<std::size_t> hard_closure(std::span<const AssetId> roots,
            std::span<AssetId> out) const noexcept;

        /**
         *  @brief 诊断硬依赖环：在整张图上找第一个环并给出完整环路径
         *  @param out 环路径输出缓冲；写入从重复节点起环绕一圈再回到该节点（首尾同一 ID）
         *  @return 成功返回诊断结果（无环时 `has_cycle = false` 且不写 `out`）；未打开 → `InvalidData`；
         *          分配失败 → `OutOfBudget`
         *  @note 只检查硬依赖；指向不存在条目的依赖不构成环；缓冲不足时按 `out.size()` 截断并如实报告
         *        `ids_written` 与 `cycle_id_count`
         */
        [[nodiscard]] Result<CatalogCycleReport> find_hard_cycle(std::span<AssetId> out) const noexcept;

        /**
         *  @brief 关闭快照并释放本对象持有的全部存储（幂等）
         */
        void close() noexcept;

    private:
        explicit AssetCatalog(void* impl) noexcept
            : m_impl(impl)
        {
        }

        void* m_impl = nullptr;     // 私有目录快照实现；空表示未打开
    };
} // namespace ID::Asset
