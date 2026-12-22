#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "IDAsset/Core/AssetError.hpp"

/**
 *  IDAsset 内部：资产源的引用计数节点（不进公开 include 路径）。
 *
 *  - File 节点持有一个已打开的文件句柄/描述符与文件长度；Range 节点持有一份包快照引用
 *    （`package` 非空且已保留）与条目在包文件中的区间，本身不持有句柄；
 *  - 引用计数保证"读取范围"持有的包快照在源存活期间不被释放：包关闭后已打开的范围仍可读完；
 *  - 读取是独立定位读（不共享文件游标），可在多线程并发调用；`release_source_node` 关闭句柄。
 */

namespace ID::Asset::Detail
{
    struct PackageImpl;

    enum class SourceNodeKind : std::uint8_t
    {
        File    = 0,    // 直接持有文件句柄
        Range   = 1,    // 包内区间：经包快照读取
    };

    struct SourceNode
    {
        std::atomic<std::uint32_t>  ref_count   {1};
        SourceNodeKind              kind        = SourceNodeKind::File;
        std::uintptr_t              handle      = 0;        // File 模式：平台句柄/描述符；Range 模式为 0
        std::uint64_t               size        = 0;        // 本源的字节数（Range 模式为区间长度）
        PackageImpl*                package     = nullptr;  // Range 模式：已保留一份引用的包快照
        std::uint64_t               base_offset = 0;        // Range 模式：区间在包文件中的起点
    };

    static_assert(std::is_standard_layout_v<SourceNode>, "SourceNode 必须标准布局，便于按字段判断模式");

    // 创建 File 节点：接管已打开句柄的所有权（引用计数 1）；分配失败返回 nullptr 且不关闭句柄
    SourceNode* create_file_node(std::uintptr_t handle, std::uint64_t size) noexcept;

    // 创建 Range 节点：保留一份 package 引用（引用计数 1）；分配失败返回 nullptr 且不保留引用
    SourceNode* create_range_node(PackageImpl* package, std::uint64_t base_offset, std::uint64_t size) noexcept;

    void retain_source_node(SourceNode* node) noexcept;

    // 引用计数归零时释放：Range 释放包引用；File 关闭句柄；随后 delete 节点
    void release_source_node(SourceNode* node) noexcept;

    // 按偏移读取：调用方已检查区间落在 [0, node.size] 之内；分配失败返回 OutOfBudget
    AssetError read_source_node(const SourceNode& node, std::uint64_t offset, std::span<std::byte> out) noexcept;

    // 包快照侧钩子（定义在 AssetPackage.cpp）：保留/释放包引用、读取包文件区间（含包节点）
    void retain_package(PackageImpl* package) noexcept;
    void release_package_ref(PackageImpl* package) noexcept;
    AssetError read_package_range(PackageImpl* package, std::uint64_t offset, std::span<std::byte> out) noexcept;
} // namespace ID::Asset::Detail
