#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Core/AssetId.hpp"
#include "Storage/FileSource.hpp"

/**
 *  IDAsset 内部：集合导出/读回共用的路径、摘要与文件辅助（不进公开 include 路径）。
 *
 *  - 路径缓冲上限与 `Storage::kMaxWritePathBytes` 一致（含结尾 NUL）；
 *  - 稳定 ID 派生摘要为确定性 128 位内容摘要（不是密码学校验），碰撞由完整内容比较与确定性重选处理；
 *  - 文件删除只用于本次导出新写出文件的失败回滚。
 */

namespace ID::Asset::Detail::Collection
{
    inline constexpr std::size_t kMaxPathBufferBytes = 1024;

    struct Digest128
    {
        std::uint64_t   high    = 0;
        std::uint64_t   low     = 0;
    };

    /**
     *  @brief 初始化确定性 128 位摘要状态
     */
    void digest_begin(Digest128& state) noexcept;

    /**
     *  @brief 追加原始字节
     */
    void digest_bytes(Digest128& state, const void* data, std::size_t size) noexcept;

    /**
     *  @brief 追加一个小端 32 位值（用于元数据字段分隔）
     */
    void digest_u32(Digest128& state, std::uint32_t value) noexcept;

    /**
     *  @brief 追加一个小端 64 位值（用于长度字段分隔）
     */
    void digest_u64(Digest128& state, std::uint64_t value) noexcept;

    /**
     *  @brief 混合并输出非空 AssetId（全零结果改为最低位为 1）
     */
    AssetId digest_to_asset_id(const Digest128& state) noexcept;

    /**
     *  @brief 按无符号字节序比较两个 ID（小于返回负值）
     */
    int compare_ids_order(const AssetId& lhs, const AssetId& rhs) noexcept;

    /**
     *  @brief 把文本复制为 NUL 结尾字符串
     *  @return 容量不足返回 false（不写入越界）
     */
    bool copy_cstr(std::string_view text, char* out, std::size_t capacity) noexcept;

    /**
     *  @brief 拼接 `root` 与规范相对路径（自动补一个分隔符），输出 NUL 结尾的绝对路径
     *  @return 容量不足返回 false
     */
    bool join_path(std::string_view root, std::string_view relative, char* out, std::size_t capacity,
        std::size_t& out_length) noexcept;

    /**
     *  @brief 删除一个 UTF-8 绝对路径文件（回滚用；文件不存在视为成功）
     */
    bool remove_file_utf8(std::string_view absolute_path) noexcept;

    /**
     *  @brief 把有界读取状态映射为 AssetError（`Missing` 映射为 `IoError`）
     */
    AssetError map_read_status(Storage::FileReadStatus status) noexcept;
} // namespace ID::Asset::Detail::Collection
