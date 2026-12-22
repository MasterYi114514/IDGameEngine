#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "IDAsset/Core/AssetError.hpp"

/**
 *  IDAsset 内部：挂载根、相对路径、写出路径的语法/策略检查与 UTF-8/宽字符转换
 *  （不进公开 include 路径）。
 *
 *  策略（专项设计第 9.2 节）：
 *  - 所有路径入口按 UTF-8 约定：非 UTF-8 字节直接拒绝；Windows 上转换为 UTF-16 后调用宽字符 API，
 *    其它平台把 UTF-8 字节原样交给 POSIX API；
 *  - 挂载根必须是绝对路径，长度（含结尾 NUL）小于 1024 字节，不含 NUL，且本身是已存在的目录；
 *  - 相对路径解码：
 *      * 非空、不含 NUL、不以分隔符开头（拒绝绝对路径与 UNC 前缀）、UTF-8 合法；
 *      * 分隔符为 `/`；Windows 上额外接受 `\` 并归一为 `\`，所有平台都把 `\` 视为分隔符；
 *      * 组件非空、不得为 `.` 或 `..`、不得含 `:`（盘符前缀与 NTFS ADS）、长度不超过 255 字节；
 *      * 拒绝控制字符；Windows 下另拒绝 `<>"|?*`、尾部点/空格与保留设备名（CON/PRN/AUX/NUL/COM1-9/LPT1-9）；
 *  - 挂载根之下逐段检查存在性与重解析点：任一段带 `FILE_ATTRIBUTE_REPARSE_POINT`（Windows）或为
 *    符号链接（POSIX）一律拒绝；末段必须是常规文件，不是目录或设备；
 *  - 解析后的完整路径不超过 4096 字节；
 *  - 写出路径必须为绝对路径、UTF-8 合法、长度（含 NUL）小于 1024 字节、不含 `.`/`..` 组件与尾部分隔符；
 *  - 检查在打开前逐段执行；用并发替换文件制造 TOCTOU 对抗不在当前范围内（见 README 已知限制）。
 */

namespace ID::Asset::Storage
{
    inline constexpr std::size_t    kMaxMountPathBytes      = 1024;     // 含结尾 NUL
    inline constexpr std::size_t    kMaxWritePathBytes      = 1024;     // 含结尾 NUL
    inline constexpr std::size_t    kMaxResolvedPathBytes   = 4096;     // 不含结尾 NUL
    inline constexpr std::size_t    kMaxPathComponentBytes  = 255;      // 单个路径组件字节数上限
    inline constexpr std::uint32_t  kMaxMountCount          = 8;

    /**
     *  @brief 检查挂载根语法（UTF-8、绝对路径、长度与 NUL）
     *  @param root_path 调用方给出的根路径；不要求 NUL 结尾
     *  @return 合法返回 true；不检查目录是否存在
     */
    bool is_valid_mount_root(std::string_view root_path) noexcept;

    /**
     *  @brief 检查相对路径语法与策略（不含文件系统访问）
     *  @param relative_path 调用方给出的挂载根内相对路径
     *  @return 合法返回 true；非法 UTF-8、空、绝对、含 `..`/`.`/空组件/`:`/NUL/控制字符或越界返回 false
     */
    bool is_valid_relative_path(std::string_view relative_path) noexcept;

    /**
     *  @brief 检查写出目标路径语法（UTF-8、绝对路径、无 `.`/`..`、长度受限、无尾部分隔符）
     *  @param path 目标文件绝对路径
     *  @return 合法返回 true；不检查目录是否存在或是否位于只读挂载根下
     */
    bool is_valid_write_path(std::string_view path) noexcept;

    /**
     *  @brief 判断 path 是否等于或位于 root 之下（规范化分隔符；Windows 只做 ASCII 大小写不敏感比较）
     *  @param path 绝对路径
     *  @param root 绝对根路径
     *  @return path 等于 root 或以上根加分隔符开头时返回 true
     *  @note 只做字符串前缀判断，不解析符号链接；调用方用它拒绝写入只读挂载根
     */
    bool is_path_under_root(std::string_view path, std::string_view root) noexcept;

    /**
     *  @brief 检查挂载根是否存在且为目录（不检查重解析点：根是产品提供的可信锚点）
     *  @param root_path 已通过 `is_valid_mount_root` 的根路径
     *  @return 存在且为目录返回 true；否则返回 false
     */
    bool is_existing_directory(std::string_view root_path) noexcept;

#if defined(_WIN32)
    /**
     *  @brief 把 UTF-8 路径转为 UTF-16（失败返回 false 且不写越界）
     *  @param utf8 输入 UTF-8 字节
     *  @param out 输出宽字符缓冲；写入含结尾 NUL 的结果
     *  @param capacity out 的容量（wchar_t 个数，含结尾 NUL 位）
     *  @param out_length 成功时写入不含结尾 NUL 的字符数
     */
    bool utf8_to_wide_path(std::string_view utf8, wchar_t* out, std::size_t capacity, std::size_t& out_length) noexcept;
#endif
} // namespace ID::Asset::Storage
