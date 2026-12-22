#include "IDAsset/Storage/AssetCollection.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "IDAsset/Storage/AssetCatalog.hpp"
#include "IDAsset/Storage/AssetPackage.hpp"
#include "IDAssetLifeCycle.hpp"
#include "Storage/Collection/CollectionCommon.hpp"
#include "Storage/FileSource.hpp"
#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：`write_collection_package` 实现（导出目录 → `.idpak` v1 资源包）。
 *
 *  不变量：
 *  1. 包内 `catalog.json` 条目与目录 `catalog.json` 字节完全一致；
 *  2. 每个非 tombstone 目录条目对应一个同路径包条目，资产 ID 与目录一致；
 *  3. 读文件与写出都经既有有界读取与原子写出；失败路径释放全部临时缓冲，不留半成品包文件。
 */

namespace ID::Asset
{
    namespace
    {
        template <typename T>
        struct ArrayGuard
        {
            T*  pointer = nullptr;

            ~ArrayGuard() noexcept
            {
                delete[] pointer;
            }
        };

        struct BufferList
        {
            std::byte**     pointers    = nullptr;
            std::size_t     count       = 0;

            ~BufferList() noexcept
            {
                if (pointers != nullptr)
                {
                    for (std::size_t index = 0; index < count; ++index)
                    {
                        delete[] pointers[index];
                    }
                }
                delete[] pointers;
            }
        };
    } // namespace

    Result<void> write_collection_package(std::string_view directory,
        std::string_view absolute_package_path) noexcept
    {
        if (!Storage::is_valid_mount_root(directory))
        {
            Detail::set_error_text("ID::Asset::write_collection_package: 目录路径非法");
            return AssetError::InvalidData;
        }
        if (!Storage::is_existing_directory(directory))
        {
            Detail::set_error_text("ID::Asset::write_collection_package: 目录不存在或不是目录");
            return AssetError::IoError;
        }
        if (!Storage::is_valid_write_path(absolute_package_path))
        {
            Detail::set_error_text("ID::Asset::write_collection_package: 目标包路径非法");
            return AssetError::InvalidData;
        }
        char directory_cstr[Detail::Collection::kMaxPathBufferBytes] = {};
        if (!Detail::Collection::copy_cstr(directory, directory_cstr, sizeof(directory_cstr)))
        {
            return AssetError::InvalidData;
        }

        const Storage::FileReadResult catalog_read = Storage::read_bounded_file(directory_cstr,
            kCatalogFileName, kCatalogMaxFileBytes);
        if (catalog_read.status == Storage::FileReadStatus::Missing)
        {
            Detail::set_error_text("ID::Asset::write_collection_package: 目录缺少 catalog.json");
            return AssetError::IoError;
        }
        const AssetError catalog_error = Detail::Collection::map_read_status(catalog_read.status);
        if (catalog_error != AssetError::None)
        {
            delete[] catalog_read.bytes;
            return catalog_error;
        }
        ArrayGuard<std::byte> catalog_bytes{ catalog_read.bytes };
        const Result<AssetCatalog> parsed = AssetCatalog::parse(
            std::span<const std::byte>(catalog_read.bytes, catalog_read.size));
        if (!parsed)
        {
            return parsed.error();
        }
        const AssetCatalog& catalog = parsed.value();

        std::size_t entry_total = 0;
        for (const CatalogEntry& entry : catalog.entries())
        {
            if (!entry.is_tombstone)
            {
                ++entry_total;
            }
        }
        if (entry_total + 1 > static_cast<std::size_t>(kIdpakMaxEntries))
        {
            Detail::set_error_text("ID::Asset::write_collection_package: 包条目数超过上限");
            return AssetError::CapacityExceeded;
        }

        ArrayGuard<AssetPackageWriteEntry> entries{ new (std::nothrow) AssetPackageWriteEntry[entry_total + 1] };
        if (entries.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        BufferList buffers{};
        buffers.pointers = new (std::nothrow) std::byte*[entry_total == 0 ? 1 : entry_total]();
        if (buffers.pointers == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        buffers.count = entry_total;

        AssetPackageWriteEntry& catalog_entry = entries.pointer[0];
        if (!Detail::Collection::copy_cstr(kCatalogFileName, catalog_entry.path, sizeof(catalog_entry.path)))
        {
            return AssetError::InvalidData;
        }
        catalog_entry.asset_id = kEmptyAssetId;
        catalog_entry.bytes = catalog_read.bytes;
        catalog_entry.size = static_cast<std::uint64_t>(catalog_read.size);
        catalog_entry.alignment = static_cast<std::uint16_t>(kIdpakDataStartAlignment);
        catalog_entry.is_required = true;

        std::size_t output_index = 1;
        std::size_t buffer_index = 0;
        for (const CatalogEntry& entry : catalog.entries())
        {
            if (entry.is_tombstone)
            {
                continue;
            }
            if (entry.relative_path == kCatalogFileName)
            {
                Detail::set_error_text("ID::Asset::write_collection_package: 目录条目路径与 catalog.json 冲突");
                return AssetError::InvalidData;
            }
            const Storage::FileReadResult file_read = Storage::read_bounded_file(directory_cstr,
                entry.relative_path, kCollectionMaxEntryBytes);
            if (file_read.status == Storage::FileReadStatus::Missing)
            {
                Detail::set_error_text("ID::Asset::write_collection_package: 目录条目文件缺失");
                return AssetError::IoError;
            }
            const AssetError file_error = Detail::Collection::map_read_status(file_read.status);
            if (file_error != AssetError::None)
            {
                delete[] file_read.bytes;
                return file_error;
            }
            buffers.pointers[buffer_index] = file_read.bytes;
            ++buffer_index;

            AssetPackageWriteEntry& target = entries.pointer[output_index];
            if (!Detail::Collection::copy_cstr(entry.relative_path, target.path, sizeof(target.path)))
            {
                return AssetError::InvalidData;
            }
            target.asset_id = entry.asset_id;
            target.bytes = file_read.bytes;
            target.size = static_cast<std::uint64_t>(file_read.size);
            target.alignment = static_cast<std::uint16_t>(kIdpakDataStartAlignment);
            target.is_required = true;
            ++output_index;
        }

        return write_package_file(absolute_package_path,
            std::span<const AssetPackageWriteEntry>(entries.pointer, output_index));
    }
} // namespace ID::Asset
