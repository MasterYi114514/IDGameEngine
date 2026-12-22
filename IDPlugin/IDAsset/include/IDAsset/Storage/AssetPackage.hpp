#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "IDAssetCore.hpp"
#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "IDAsset/Core/AssetResult.hpp"
#include "IDAsset/Storage/AssetSource.hpp"

/**
 *  `.idpak` v1 资源包：版本化索引 + 按条目区间读取，零压缩体，不整包解压。
 *
 *  包文件是磁盘字节协议（不是 C++ 结构体布局），小端，头 48 字节、条目表项 64 字节，
 *  写入时保留位清零、读取时拒绝未知保留位与非零保留字段。
 *
 *  头（48 字节）：
 *      0   magic[4] = "IDPK", index_version:u16 = 1, header_bytes:u16 = 48
 *      8   flags:u32（必须为 0）
 *      12  entry_count:u32（1..kIdpakMaxEntries）
 *      16  index_offset:u64（>= 48）
 *      24  index_bytes:u64（= entry_count * 64 + 字符串表字节数）
 *      32  data_offset:u64（数据区起点；包写出恒为 16 字节对齐）
 *      40  index_checksum:u32（索引区字节的 CRC-32/ISO-HDLC）, reserved:u32（必须为 0）
 *
 *  条目表项（64 字节，紧跟 index_offset；字符串表紧随条目表之后，从 index_offset + entry_count * 64 起）：
 *      0   path_offset:u32（相对字符串表起点）, path_length:u32（1..kAssetRelativePathMaxBytes）
 *      8   data_offset:u64（条目字节在包文件中的绝对偏移，必须按 alignment 对齐）
 *      16  stored_bytes:u64, decoded_bytes:u64（v1 零压缩体：解码字节数必须等于存储字节数）
 *      32  checksum:u32（存储字节的 CRC-32/ISO-HDLC）
 *      36  compression:u16（0 = 无压缩；1 = Zstd 保留值，未编入 → UnsupportedOperation；其它 → InvalidData）
 *      38  flags:u16（位 0 = 必需；其它位保留，必须为 0）
 *      40  alignment:u16（1..4096 的二次幂）, reserved:u16（必须为 0）
 *      44  asset_id[16]（规范字节序）, reserved2:u32（必须为 0）
 *
 *  读取约束（打开时一次校验，任一项不满足即拒绝，不做部分接受）：
 *  - 头字段与文件长度一致、索引区与数据区不越出文件、`index_bytes >= entry_count * 64`、
 *    所有乘加与对齐运算先查溢出；文件长度受 `max_package_bytes` 约束、索引字节数受 `max_index_bytes` 约束；
 *  - 索引区 CRC 校验通过后才建立快照；条目路径必须是规范相对路径（`AssetSource.hpp` 规则）、
 *    路径严格按字节升序（因此重复路径与未排序索引都被拒绝）；
 *  - 每个条目的区间必须落在数据区内且不与索引区或其它条目区间重叠；条目偏移必须按其 `alignment` 对齐；
 *    `decoded_bytes` 必须等于 `stored_bytes`（v1 零压缩体）；
 *  - 读取单个条目只读其区间：`open_source` / `read_at` 不读其它条目、不整包解压、不预读全包；
 *    `verify` 才顺序读完一个条目并核对 CRC。
 *
 *  寿命：快照不可变；`entries()` / `find()` 返回的视图指向本对象持有的快照，关闭后失效。
 *  `open_source` 创建的范围源持有一份快照引用：本对象关闭或继续打开其它包后，已有范围仍可读完，
 *  最后一个范围关闭时才释放快照与文件句柄。本类不持有 `AssetHandle`，也不写任何句柄到磁盘。
 */

namespace ID::Asset
{
    inline constexpr std::uint8_t   kIdpakMagic[4]              = { 'I', 'D', 'P', 'K' };
    inline constexpr std::uint16_t  kIdpakIndexVersion          = 1;
    inline constexpr std::size_t    kIdpakHeaderBytes           = 48;
    inline constexpr std::size_t    kIdpakEntryBytes            = 64;
    inline constexpr std::uint32_t  kIdpakMaxEntries            = 65536;
    inline constexpr std::size_t    kIdpakMaxIndexBytes         = 8u * 1024u * 1024u;
    inline constexpr std::size_t    kIdpakDataStartAlignment    = 16;
    inline constexpr std::uint16_t  kIdpakCompressionNone       = 0;
    inline constexpr std::uint16_t  kIdpakCompressionZstd       = 1;
    inline constexpr std::uint16_t  kIdpakEntryFlagRequired     = 1;
    inline constexpr std::size_t    kIdpakVerifyChunkBytes      = 64u * 1024u;
    inline constexpr std::size_t    kIdpakMaxVerifyChunkBytes   = 1024u * 1024u;

    /**
     *  包索引里一个条目的只读视图（视图指向所属 `AssetPackage` 的快照，关闭后失效）。
     */
    struct AssetPackageEntry
    {
        std::string_view    path{};                 // 规范相对路径（逻辑文件路径）
        AssetId             asset_id{};             // 条目资产的 128 位持久 ID（可为全零：未登记）
        std::uint64_t       data_offset     = 0;    // 条目字节在包文件中的绝对偏移
        std::uint64_t       stored_bytes    = 0;    // 条目存储字节数（v1 零压缩时即解码后字节数）
        std::uint32_t       checksum        = 0;    // 存储字节的 CRC-32/ISO-HDLC（覆盖完整条目字节）
        std::uint16_t       alignment       = 1;    // 条目偏移对齐（1..4096 的二次幂）
        bool                is_required     = true; // flags 位 0：必需条目
    };

    /**
     *  包写出的条目输入（跨模块 POD；只在本次 `write_package_file` 调用期间由调用方保证有效）。
     */
    struct AssetPackageWriteEntry
    {
        char            path[kAssetRelativePathMaxBytes + 1] = {};      // 规范相对路径，NUL 结尾
        AssetId         asset_id{};
        const std::byte* bytes          = nullptr;                      // 条目字节；size 为 0 时允许为 nullptr
        std::uint64_t   size            = 0;                            // 条目字节数
        std::uint16_t   alignment       = kIdpakDataStartAlignment;     // 1..4096 的二次幂
        bool            is_required     = true;
    };

    static_assert(std::is_trivially_copyable_v<AssetPackageWriteEntry>, "AssetPackageWriteEntry 必须是跨模块 POD");
    static_assert(std::is_standard_layout_v<AssetPackageWriteEntry>, "AssetPackageWriteEntry 必须标准布局");

    /**
     *  @brief 确定性写出 `.idpak` v1 包文件（临时文件 + 刷新 + 原子替换）
     *  @param absolute_path 目标绝对路径（UTF-8；按写出路径语法检查；不得位于只读挂载根下由调用方保证）
     *  @param entries 条目数组；路径必须合法且互不相同（重复或非法返回 `InvalidData`），顺序不限
     *  @return 成功返回新文件已原子替换；失败：`InvalidData`（条目非法/重复/对齐非法/尺寸溢出）、
     *          `IoError`（创建临时文件、写入、刷新或替换失败；既有文件不变）、`OutOfBudget`（分配失败）
     *  @note 输出由输入唯一决定：条目按路径字节升序排列，字段顺序、对齐填充与零填充固定，不含时间戳与随机量；
     *        v1 不压缩（compression = 0）、条目 CRC 用 CRC-32/ISO-HDLC、索引区 CRC 在写出前计算；
     *        失败路径删除临时文件，不产生可见半成品
     */
    ID_ASSET_API Result<void> write_package_file(std::string_view absolute_path,
        std::span<const AssetPackageWriteEntry> entries) noexcept;

    /**
     *  资源包只读快照（`.idpak` v1 索引与按范围读取）。
     *
     *  线程契约：打开后只读，`entries` / `find` / `open_source` / `read_at` / `verify` 可在多线程并发调用
     *  （底层定位读不共享文件游标）；`close()`、移动与析构必须与其它成员串行。
     */
    class ID_ASSET_API AssetPackage
    {
    public:
        AssetPackage() noexcept = default;

        ~AssetPackage() noexcept;

        AssetPackage(const AssetPackage&) = delete;
        AssetPackage& operator=(const AssetPackage&) = delete;

        AssetPackage(AssetPackage&& other) noexcept;
        AssetPackage& operator=(AssetPackage&& other) noexcept;

        /**
         *  @brief 打开一个 `.idpak` 文件并建立只读快照
         *  @param absolute_path 包文件绝对路径（UTF-8）
         *  @param max_package_bytes 包文件长度上限；超过返回 `OutOfBudget`
         *  @param max_index_bytes 索引区字节上限；0 或大于 `kIdpakMaxIndexBytes` 时按 `kIdpakMaxIndexBytes` 处理，
         *                          超过上限返回 `OutOfBudget`
         *  @return 成功返回快照；失败：`InvalidData`（路径非法、magic/版本/头字段不符、保留位非零、
         *          区间越界或重叠、路径非法或未排序/重复、条目解码长度与压缩语义不符、索引 CRC 不符）、
         *          `IoError`（打开或读取失败）、`OutOfBudget`（超过字节预算或分配失败）、
         *          `UnsupportedOperation`（条目声明了未编入的 Zstd 压缩）、`UnsupportedVersion`（包版本不受支持）
         */
        [[nodiscard]] static Result<AssetPackage> open_file(std::string_view absolute_path,
            std::size_t max_package_bytes, std::size_t max_index_bytes = kIdpakMaxIndexBytes) noexcept;

        /**
         *  @brief 取快照的原字节数（文件长度）
         *  @return 已打开返回文件长度；未打开返回 0
         */
        [[nodiscard]] std::uint64_t package_bytes() const noexcept;

        /**
         *  @brief 快照是否已打开
         */
        [[nodiscard]] bool is_open() const noexcept;

        /**
         *  @brief 条目数量
         */
        [[nodiscard]] std::size_t entry_count() const noexcept;

        /**
         *  @brief 全部条目的只读视图（按路径字节升序）
         *  @return 视图区间；未打开时为空 span
         *  @note 视图指向本对象的不可变快照，`close()` 后失效
         */
        [[nodiscard]] std::span<const AssetPackageEntry> entries() const noexcept;

        /**
         *  @brief 按逻辑路径查找条目
         *  @param path 规范相对路径
         *  @return 找到返回条目视图指针，未找到或未打开返回 nullptr
         */
        [[nodiscard]] const AssetPackageEntry* find(std::string_view path) const noexcept;

        /**
         *  @brief 打开一个条目的读取范围源
         *  @param path 规范相对路径
         *  @return 成功返回只读范围源（其 `size()` 等于条目存储字节数，`read_at` 相对条目起点）；
         *          未找到条目 → `IoError`；未打开 → `InvalidData`；分配失败 → `OutOfBudget`
         *  @note 返回的范围源持有一份本快照的引用：本对象关闭后该源仍可读完，直到源关闭；
         *        范围源只读取该条目区间，不读其它条目、不解压
         */
        [[nodiscard]] Result<AssetSource> open_source(std::string_view path) const noexcept;

        /**
         *  @brief 读取一个条目的字节区间（不校验 CRC，见 `verify`）
         *  @param path 规范相对路径
         *  @param offset 相对条目起点的偏移
         *  @param out 目标缓冲
         *  @return 成功返回读取字节数（恒等于 `out.size()`）；失败：未打开或条目未找到 → `IoError`；
         *          越界（`offset + out.size() > stored_bytes`，含溢出）→ `InvalidData`；底层读取失败 → `IoError`
         *  @note 只读该条目区间；不截断、不部分读取
         */
        [[nodiscard]] Result<std::size_t> read_at(std::string_view path, std::uint64_t offset,
            std::span<std::byte> out) const noexcept;

        /**
         *  @brief 核对一个条目的完整存储字节 CRC-32（离线完整性检查，不走快速路径）
         *  @param path 规范相对路径
         *  @param chunk_bytes 顺序读取的块大小；0 取 `kIdpakVerifyChunkBytes`，上限 `kIdpakMaxVerifyChunkBytes`
         *  @return CRC 一致返回成功；不一致 → `InvalidData`；未打开或条目未找到 → `IoError`；
         *          底层读取失败 → `IoError`；分配失败 → `OutOfBudget`
         *  @note 顺序读取该条目全部字节一次，不分配与条目等大的缓冲，也不读取其它条目
         */
        [[nodiscard]] Result<void> verify(std::string_view path,
            std::size_t chunk_bytes = kIdpakVerifyChunkBytes) const noexcept;

        /**
         *  @brief 关闭快照并释放本对象持有的引用（幂等）
         *  @note 已通过 `open_source` 打开的其它范围各自持有快照引用，不因本次关闭失效
         */
        void close() noexcept;

    private:
        explicit AssetPackage(void* impl) noexcept
            : m_impl(impl)
        {
        }

        void* m_impl = nullptr;     // 私有包快照实现；空表示未打开
    };
} // namespace ID::Asset
