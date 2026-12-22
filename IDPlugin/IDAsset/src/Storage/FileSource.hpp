#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

/**
 *  IDAsset 内部：挂载根下有界文件读取（不进公开 include 路径）。
 *
 *  读取流程：逐段检查组件（存在、非重解析点、目录链、末段常规文件）→ 打开 → 取大小 →
 *  超过单次字节上限时不分配缓冲直接返回 OutOfBudget → 一次分配整个文件缓冲并读满。
 *  所有失败路径都不留下分配残留；成功时缓冲归调用方（`new[]` 分配，调用方负责 `delete[]`）。
 */

namespace ID::Asset::Storage
{
    enum class FileReadStatus : std::uint8_t
    {
        Ok = 0,
        Missing,        // 路径不存在（或中间组件不是目录）：可继续尝试下一个挂载根
        Rejected,       // 策略拒绝：重解析点、完整路径过长、符号链接
        IoError,        // 打开/读取/非常规文件失败
        OutOfBudget,    // 文件大小超过单次字节上限
        OutOfMemory,    // 文件缓冲分配失败
    };

    struct FileReadResult
    {
        std::byte*          bytes   = nullptr;      // 成功时为 new[] 缓冲（空文件为 nullptr），其它情况必为 nullptr
        std::size_t         size    = 0;
        FileReadStatus      status  = FileReadStatus::Ok;
    };

    /**
     *  @brief 在挂载根下按路径策略检查并读取整个常规文件
     *  @param mount_root 已挂载的绝对根路径（NUL 结尾）
     *  @param relative_path 已通过 `is_valid_relative_path` 的相对路径
     *  @param max_bytes 单次字节上限；文件大小超过上限时不分配缓冲，直接返回 OutOfBudget
     *  @return 读取结果；失败时 bytes 为 nullptr
     *  @note 所有者线程调用；同步阻塞
     */
    FileReadResult read_bounded_file(const char* mount_root, std::string_view relative_path, std::size_t max_bytes) noexcept;
} // namespace ID::Asset::Storage
