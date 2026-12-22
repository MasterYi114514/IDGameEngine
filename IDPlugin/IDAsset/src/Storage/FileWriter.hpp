#pragma once

#include <cstddef>
#include <string_view>

#include "IDAsset/Core/AssetPayload.hpp"

/**
 *  IDAsset 内部：原子文件写出（不进公开 include 路径）。
 *
 *  语义：先写同目录唯一临时文件（CREATE_NEW / O_EXCL），写满、刷新后原子替换目标；任一步失败
 *  清理临时文件并保留既有目标文件。目标路径全程 UTF-8：Windows 转 UTF-16 走宽字符 API。
 */

namespace ID::Asset::Storage
{
    enum class FileWriteStatus : std::uint8_t
    {
        Ok = 0,
        InvalidPath,    // 语法非法 / 非 UTF-8 / 过长
        IoError,        // 创建临时文件、写、刷新或替换失败
    };

    /**
     *  @brief 把字节原子写入绝对路径文件
     *  @param absolute_path 目标绝对路径（UTF-8，长度与组件策略由 `is_valid_write_path` 检查）
     *  @param data 要写入的完整文件字节
     *  @return Ok 表示目标已原子替换；失败时不留下临时文件，既有目标文件保持不变
     *  @note 所有者线程调用，同步阻塞
     */
    FileWriteStatus write_file_atomic(std::string_view absolute_path, ByteView data) noexcept;
} // namespace ID::Asset::Storage
