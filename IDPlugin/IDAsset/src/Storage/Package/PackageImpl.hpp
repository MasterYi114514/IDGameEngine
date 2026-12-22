#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

#include "IDAsset/Core/AssetError.hpp"
#include "IDAsset/Storage/AssetPackage.hpp"

/**
 *  IDAsset 内部：一个已打开的 `.idpak` 快照实现（不进公开 include 路径）。
 *
 *  不变量：
 *  1. 快照不可变：`index_bytes` 与 `entries` 在打开时一次建立，之后只读；
 *  2. `entries[i].path` 指向 `index_bytes` 的字符串表，因此快照关闭前视图始终有效；
 *  3. 引用计数由 `AssetPackage` 值对象与每个已打开的 `AssetSource` 范围各持一份；
 *     最后一个引用释放时才关闭包文件源（`file_source` 的析构）；
 *  4. 读取只按区间落到包文件的对应字节，不解压、不读其它条目。
 */

namespace ID::Asset::Detail
{
    struct PackageImpl
    {
        std::atomic<std::uint32_t>  ref_count       {1};
        AssetSource                 file_source{};                  // 包文件源（本快照持有）
        std::byte*                  index_bytes     = nullptr;      // 索引区原始字节（new[]）
        std::size_t                 index_size      = 0;
        std::uint64_t               package_bytes   = 0;
        AssetPackageEntry*          entries         = nullptr;      // new[]，按路径字节升序
        std::size_t                 entry_count     = 0;
    };

    void retain_package(PackageImpl* package) noexcept;

    // 引用计数归零时释放索引、条目数组与包文件源，并 delete 快照
    void release_package(PackageImpl* package) noexcept;

    // 读取包文件区间（经包文件源）；偏移越界返回 InvalidData
    AssetError read_package_bytes(PackageImpl* package, std::uint64_t offset, std::span<std::byte> out) noexcept;
} // namespace ID::Asset::Detail
