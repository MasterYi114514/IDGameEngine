#include "IDAsset/Storage/AssetCollection.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "IDAsset/Core/AssetKeys.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Runtime/LoadOptions.hpp"
#include "IDAsset/Runtime/SelectOptions.hpp"
#include "IDAsset/Storage/AssetFormat.hpp"
#include "IDAsset/Storage/AssetPackage.hpp"
#include "IDAsset/Storage/AssetSource.hpp"
#include "IDAssetLifeCycle.hpp"
#include "Storage/Collection/CollectionCommon.hpp"
#include "Storage/FileSource.hpp"
#include "Storage/PathPolicy.hpp"

/**
 *  IDAsset 内部：集合挂载点（目录 / `.idpak`）、硬依赖闭包读回与强持有实现。
 *
 *  不变量：
 *  1. 挂载点是只读目录快照 +（包模式）包快照；`catalog()` 返回的指针在关闭前有效；
 *  2. 闭包按 `AssetCatalog::hard_closure` 顺序逐项读字节并调用 `load_memory_as`（显式格式与变体），
 *     软依赖只收集 ID、不加载；硬依赖环在计算闭包时返回 `DependencyCycle`，诊断文本给出环路径；
 *  3. 包模式的 catalog.json 与资产条目在读取时按包索引声明的 CRC-32/ISO-HDLC 校验（对实际读出的
 *     字节计算，与 `AssetPackage::verify` 同一算法）；校验失败返回 `InvalidData` 且不构建挂载点或
 *     不提交闭包成员，不发布未通过校验的条目；
 *  4. 失败回滚：已取得的租约逐个释放并尽力卸载已发布的槽位，不留下半成品闭包；
 *  5. 全部内存走 `new (std::nothrow)`，失败返回 OutOfBudget。
 */

namespace ID::Asset
{
    namespace Detail
    {
        struct CollectionAccess
        {
            static AssetCollectionClosure wrap_closure(void* impl) noexcept
            {
                return AssetCollectionClosure(impl);
            }
        };
    } // namespace Detail

    namespace
    {
        constexpr std::size_t kCycleReportIdCapacity = 12;
        constexpr std::size_t kErrorTextBufferBytes  = 512;

        template <typename T>
        struct ArrayGuard
        {
            T*  pointer = nullptr;

            ~ArrayGuard() noexcept
            {
                delete[] pointer;
            }
        };

        struct CollectionMountImpl
        {
            CollectionStorage   storage = CollectionStorage::Directory;
            char                directory[Detail::Collection::kMaxPathBufferBytes] = {};
            AssetCatalog        catalog{};
            AssetPackage        package{};
        };

        struct CollectionClosureImpl
        {
            char*                       pool            = nullptr;
            std::size_t                 pool_size       = 0;
            CollectionClosureMember*    members         = nullptr;
            std::uint32_t               member_count    = 0;
            AssetByteLease*             leases          = nullptr;
            AssetId*                    soft_ids        = nullptr;
            std::uint32_t               soft_count      = 0;
        };

        void destroy_closure_impl(CollectionClosureImpl* impl) noexcept
        {
            if (impl == nullptr)
            {
                return;
            }
            delete[] impl->pool;
            impl->pool = nullptr;
            delete[] impl->members;
            impl->members = nullptr;
            delete[] impl->leases;          // 先释放租约，再释放其余存储
            impl->leases = nullptr;
            delete[] impl->soft_ids;
            impl->soft_ids = nullptr;
            delete impl;
        }

        void report_cycle_text(const AssetCatalog& catalog) noexcept
        {
            AssetId cycle[kCycleReportIdCapacity] = {};
            const Result<CatalogCycleReport> report = catalog.find_hard_cycle(
                std::span<AssetId>(cycle, kCycleReportIdCapacity));
            const char* const prefix = "ID::Asset::load_collection_closure: 硬依赖成环（DependencyCycle）：";
            char text[kErrorTextBufferBytes] = {};
            std::size_t cursor = 0;
            for (std::size_t index = 0; prefix[index] != '\0' && cursor + 1 < sizeof(text); ++index)
            {
                text[cursor] = prefix[index];
                ++cursor;
            }
            if (report && report.value().has_cycle)
            {
                const std::size_t count = report.value().ids_written;
                for (std::size_t index = 0; index < count; ++index)
                {
                    const char* const separator = index == 0 ? "" : " -> ";
                    for (std::size_t position = 0; separator[position] != '\0'
                            && cursor + 1 < sizeof(text); ++position)
                    {
                        text[cursor] = separator[position];
                        ++cursor;
                    }
                    const AssetIdHex id_hex = format_asset_id_hex(cycle[index]);
                    for (std::size_t position = 0; position < kAssetIdBytes * 2
                            && cursor + 1 < sizeof(text); ++position)
                    {
                        text[cursor] = id_hex.text[position];
                        ++cursor;
                    }
                }
            }
            text[cursor] = '\0';
            Detail::set_error_text(text);
        }

        bool read_idas_header_asset_id(ByteView input, AssetId& out_id) noexcept
        {
            if (input.data == nullptr || input.size < kIdasHeaderBytes)
            {
                return false;
            }
            for (std::size_t index = 0; index < sizeof(kIdasMagic); ++index)
            {
                if (input.data[index] != static_cast<std::byte>(kIdasMagic[index]))
                {
                    return false;
                }
            }
            for (std::size_t index = 0; index < kAssetIdBytes; ++index)
            {
                out_id.bytes[index] = std::to_integer<std::uint8_t>(input.data[16 + index]);
            }
            return true;
        }

        bool is_root_asset(const std::span<const AssetId> roots, const AssetId& id) noexcept
        {
            for (const AssetId& root : roots)
            {
                if (root == id)
                {
                    return true;
                }
            }
            return false;
        }

        AssetError read_entry_bytes(const CollectionMountImpl& mount, std::string_view relative_path,
            std::size_t max_bytes, std::byte*& out_bytes, std::size_t& out_size) noexcept
        {
            out_bytes = nullptr;
            out_size = 0;
            if (mount.storage == CollectionStorage::Directory)
            {
                const Storage::FileReadResult result = Storage::read_bounded_file(mount.directory,
                    relative_path, max_bytes);
                if (result.status == Storage::FileReadStatus::Missing)
                {
                    return AssetError::MissingDependency;
                }
                const AssetError error = Detail::Collection::map_read_status(result.status);
                if (error != AssetError::None)
                {
                    delete[] result.bytes;
                    return error;
                }
                out_bytes = result.bytes;
                out_size = result.size;
                return AssetError::None;
            }

            const AssetPackageEntry* const entry = mount.package.find(relative_path);
            if (entry == nullptr)
            {
                return AssetError::MissingDependency;
            }
            if (entry->stored_bytes > static_cast<std::uint64_t>(max_bytes)
                || entry->stored_bytes > static_cast<std::uint64_t>(static_cast<std::size_t>(-1)))
            {
                return AssetError::OutOfBudget;
            }
            const std::size_t size = static_cast<std::size_t>(entry->stored_bytes);
            if (size == 0)
            {
                // 空条目的 CRC-32 恒为 0；索引声明非零校验值说明条目声明与数据不一致，拒绝读回
                if (entry->checksum != 0)
                {
                    Detail::set_error_text("ID::Asset::load_collection_closure: 包条目 CRC-32 与索引声明不符");
                    return AssetError::InvalidData;
                }
                return AssetError::None;
            }
            Result<AssetSource> source_result = mount.package.open_source(relative_path);
            if (!source_result)
            {
                return source_result.error();
            }
            AssetSource source = std::move(source_result).value();
            if (source.size() != entry->stored_bytes)
            {
                Detail::set_error_text("ID::Asset::load_collection_closure: 包条目范围长度与索引声明不符");
                return AssetError::InvalidData;
            }
            std::byte* const buffer = new (std::nothrow) std::byte[size];
            if (buffer == nullptr)
            {
                return AssetError::OutOfBudget;
            }
            const Result<std::size_t> read = source.read_at(0, std::span<std::byte>(buffer, size));
            if (!read)
            {
                delete[] buffer;
                return read.error();
            }
            if (read.value() != size)
            {
                delete[] buffer;
                Detail::set_error_text("ID::Asset::load_collection_closure: 包条目短读");
                return AssetError::IoError;
            }
            // 边读边核对：对实际读出的条目字节计算 CRC-32/ISO-HDLC，与包索引声明不一致则不发布该条目
            if (idas_crc32(buffer, size) != entry->checksum)
            {
                delete[] buffer;
                Detail::set_error_text("ID::Asset::load_collection_closure: 包条目 CRC-32 校验失败");
                return AssetError::InvalidData;
            }
            out_bytes = buffer;
            out_size = size;
            return AssetError::None;
        }

        void rollback_loaded(AssetManager& manager, AssetByteLease* leases, std::uint32_t loaded_count) noexcept
        {
            for (std::uint32_t index = loaded_count; index > 0; --index)
            {
                AssetByteLease& lease = leases[index - 1];
                if (lease.is_valid())
                {
                    const AssetHandle handle = lease.handle();
                    lease.reset();
                    (void)manager.unload(handle);
                }
            }
        }
    } // namespace

    AssetCollectionMount::~AssetCollectionMount() noexcept
    {
        close();
    }

    AssetCollectionMount::AssetCollectionMount(AssetCollectionMount&& other) noexcept
        : m_impl(other.m_impl)
    {
        other.m_impl = nullptr;
    }

    AssetCollectionMount& AssetCollectionMount::operator=(AssetCollectionMount&& other) noexcept
    {
        if (this != &other)
        {
            close();
            m_impl = other.m_impl;
            other.m_impl = nullptr;
        }
        return *this;
    }

    Result<AssetCollectionMount> AssetCollectionMount::open_directory(std::string_view directory,
        std::size_t max_catalog_bytes) noexcept
    {
        if (!Storage::is_valid_mount_root(directory))
        {
            Detail::set_error_text("ID::Asset::AssetCollectionMount::open_directory: 目录路径非法");
            return AssetError::InvalidData;
        }
        if (!Storage::is_existing_directory(directory))
        {
            Detail::set_error_text("ID::Asset::AssetCollectionMount::open_directory: 目录不存在或不是目录");
            return AssetError::IoError;
        }
        char catalog_path[Detail::Collection::kMaxPathBufferBytes] = {};
        std::size_t catalog_path_length = 0;
        if (!Detail::Collection::join_path(directory, kCatalogFileName, catalog_path, sizeof(catalog_path),
                catalog_path_length))
        {
            Detail::set_error_text("ID::Asset::AssetCollectionMount::open_directory: 目录文件路径过长");
            return AssetError::InvalidData;
        }
        const std::string_view catalog_path_view(catalog_path, catalog_path_length);
        if (!Storage::is_valid_write_path(catalog_path_view))
        {
            Detail::set_error_text("ID::Asset::AssetCollectionMount::open_directory: 目录文件路径非法");
            return AssetError::InvalidData;
        }
        Result<AssetCatalog> opened = AssetCatalog::open_file(catalog_path_view, max_catalog_bytes);
        if (!opened)
        {
            return opened.error();
        }

        CollectionMountImpl* const impl = new (std::nothrow) CollectionMountImpl{};
        if (impl == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        impl->storage = CollectionStorage::Directory;
        if (!Detail::Collection::copy_cstr(directory, impl->directory, sizeof(impl->directory)))
        {
            delete impl;
            return AssetError::InvalidData;
        }
        impl->catalog = std::move(opened).value();
        return AssetCollectionMount(impl);
    }

    Result<AssetCollectionMount> AssetCollectionMount::open_package(std::string_view absolute_package_path,
        std::size_t max_package_bytes, std::size_t max_index_bytes) noexcept
    {
        Result<AssetPackage> opened = AssetPackage::open_file(absolute_package_path, max_package_bytes,
            max_index_bytes);
        if (!opened)
        {
            return opened.error();
        }
        AssetPackage package = std::move(opened).value();

        const AssetPackageEntry* const catalog_entry = package.find(kCatalogFileName);
        if (catalog_entry == nullptr)
        {
            Detail::set_error_text("ID::Asset::AssetCollectionMount::open_package: 包内缺少 catalog.json 条目");
            return AssetError::IoError;
        }
        if (catalog_entry->stored_bytes == 0)
        {
            Detail::set_error_text("ID::Asset::AssetCollectionMount::open_package: 包内 catalog.json 条目为空");
            return AssetError::InvalidData;
        }
        if (catalog_entry->stored_bytes > static_cast<std::uint64_t>(kCatalogMaxFileBytes))
        {
            return AssetError::OutOfBudget;
        }

        Result<AssetSource> source_result = package.open_source(kCatalogFileName);
        if (!source_result)
        {
            return source_result.error();
        }
        AssetSource source = std::move(source_result).value();
        if (source.size() != catalog_entry->stored_bytes)
        {
            Detail::set_error_text(
                "ID::Asset::AssetCollectionMount::open_package: 包内 catalog.json 条目长度与索引声明不符");
            return AssetError::InvalidData;
        }
        const std::size_t size = static_cast<std::size_t>(source.size());
        ArrayGuard<std::byte> bytes{ new (std::nothrow) std::byte[size] };
        if (bytes.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        const Result<std::size_t> read = source.read_at(0, std::span<std::byte>(bytes.pointer, size));
        if (!read)
        {
            return read.error();
        }
        if (read.value() != size)
        {
            Detail::set_error_text("ID::Asset::AssetCollectionMount::open_package: 包内 catalog.json 条目短读");
            return AssetError::IoError;
        }
        // 目录条目同样按包索引声明的 CRC-32 校验；失败不建立挂载点、不发布半成品
        if (idas_crc32(bytes.pointer, size) != catalog_entry->checksum)
        {
            Detail::set_error_text("ID::Asset::AssetCollectionMount::open_package: 包内 catalog.json 条目 CRC-32 校验失败");
            return AssetError::InvalidData;
        }
        Result<AssetCatalog> parsed = AssetCatalog::parse(std::span<const std::byte>(bytes.pointer, size));
        if (!parsed)
        {
            return parsed.error();
        }

        CollectionMountImpl* const impl = new (std::nothrow) CollectionMountImpl{};
        if (impl == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        impl->storage = CollectionStorage::Package;
        impl->package = std::move(package);
        impl->catalog = std::move(parsed).value();
        return AssetCollectionMount(impl);
    }

    bool AssetCollectionMount::is_open() const noexcept
    {
        return m_impl != nullptr;
    }

    CollectionStorage AssetCollectionMount::storage_kind() const noexcept
    {
        if (m_impl == nullptr)
        {
            return CollectionStorage::Directory;
        }
        return static_cast<const CollectionMountImpl*>(m_impl)->storage;
    }

    const AssetCatalog* AssetCollectionMount::catalog() const noexcept
    {
        if (m_impl == nullptr)
        {
            return nullptr;
        }
        return &static_cast<const CollectionMountImpl*>(m_impl)->catalog;
    }

    void AssetCollectionMount::close() noexcept
    {
        if (m_impl != nullptr)
        {
            CollectionMountImpl* const impl = static_cast<CollectionMountImpl*>(m_impl);
            m_impl = nullptr;
            delete impl;
        }
    }

    AssetCollectionClosure::~AssetCollectionClosure() noexcept
    {
        close();
    }

    AssetCollectionClosure::AssetCollectionClosure(AssetCollectionClosure&& other) noexcept
        : m_impl(other.m_impl)
    {
        other.m_impl = nullptr;
    }

    AssetCollectionClosure& AssetCollectionClosure::operator=(AssetCollectionClosure&& other) noexcept
    {
        if (this != &other)
        {
            close();
            m_impl = other.m_impl;
            other.m_impl = nullptr;
        }
        return *this;
    }

    bool AssetCollectionClosure::is_open() const noexcept
    {
        return m_impl != nullptr;
    }

    std::size_t AssetCollectionClosure::member_count() const noexcept
    {
        if (m_impl == nullptr)
        {
            return 0;
        }
        return static_cast<const CollectionClosureImpl*>(m_impl)->member_count;
    }

    std::span<const CollectionClosureMember> AssetCollectionClosure::members() const noexcept
    {
        if (m_impl == nullptr)
        {
            return {};
        }
        const CollectionClosureImpl* const impl = static_cast<const CollectionClosureImpl*>(m_impl);
        if (impl->members == nullptr || impl->member_count == 0)
        {
            return {};
        }
        return std::span<const CollectionClosureMember>(impl->members, impl->member_count);
    }

    const CollectionClosureMember* AssetCollectionClosure::find(const AssetId& asset_id) const noexcept
    {
        if (m_impl == nullptr || is_empty_asset_id(asset_id))
        {
            return nullptr;
        }
        const CollectionClosureImpl* const impl = static_cast<const CollectionClosureImpl*>(m_impl);
        for (std::uint32_t index = 0; index < impl->member_count; ++index)
        {
            if (impl->members[index].asset_id == asset_id)
            {
                return &impl->members[index];
            }
        }
        return nullptr;
    }

    Result<AssetByteLease> AssetCollectionClosure::acquire(const AssetId& asset_id) const noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidHandle;
        }
        const CollectionClosureImpl* const impl = static_cast<const CollectionClosureImpl*>(m_impl);
        for (std::uint32_t index = 0; index < impl->member_count; ++index)
        {
            if (impl->members[index].asset_id == asset_id)
            {
                return impl->leases[index].clone();
            }
        }
        return AssetError::InvalidHandle;
    }

    Result<std::size_t> AssetCollectionClosure::soft_dependencies(std::span<AssetId> out) const noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidHandle;
        }
        const CollectionClosureImpl* const impl = static_cast<const CollectionClosureImpl*>(m_impl);
        if (out.size() < static_cast<std::size_t>(impl->soft_count))
        {
            return AssetError::OutOfBudget;
        }
        for (std::uint32_t index = 0; index < impl->soft_count; ++index)
        {
            out[index] = impl->soft_ids[index];
        }
        return static_cast<std::size_t>(impl->soft_count);
    }

    void AssetCollectionClosure::close() noexcept
    {
        if (m_impl != nullptr)
        {
            CollectionClosureImpl* const impl = static_cast<CollectionClosureImpl*>(m_impl);
            m_impl = nullptr;
            destroy_closure_impl(impl);
        }
    }

    Result<AssetCollectionClosure> load_collection_closure(const AssetCollectionMount& mount,
        std::span<const AssetId> root_ids, const CollectionClosureOptions& options) noexcept
    {
        if (mount.m_impl == nullptr)
        {
            Detail::set_error_text("ID::Asset::load_collection_closure: 挂载点未打开");
            return AssetError::InvalidData;
        }
        const CollectionMountImpl& mount_impl = *static_cast<const CollectionMountImpl*>(mount.m_impl);
        const AssetCatalog& catalog = mount_impl.catalog;
        if (!catalog.is_open())
        {
            Detail::set_error_text("ID::Asset::load_collection_closure: 目录快照未打开");
            return AssetError::InvalidData;
        }
        if (root_ids.empty())
        {
            Detail::set_error_text("ID::Asset::load_collection_closure: 根 ID 为空");
            return AssetError::InvalidData;
        }
        if (root_ids.size() > kCollectionMaxRoots)
        {
            Detail::set_error_text("ID::Asset::load_collection_closure: 根数量超过上限");
            return AssetError::CapacityExceeded;
        }
        for (const AssetId& root : root_ids)
        {
            if (is_empty_asset_id(root))
            {
                Detail::set_error_text("ID::Asset::load_collection_closure: 根 ID 为空值");
                return AssetError::InvalidData;
            }
        }
        const std::size_t max_entry_bytes = options.max_entry_bytes == 0
            ? kCollectionDefaultMaxEntryBytes : options.max_entry_bytes;

        const std::size_t catalog_entries = catalog.entry_count();
        ArrayGuard<AssetId> closure_ids{ new (std::nothrow) AssetId[catalog_entries == 0 ? 1 : catalog_entries] };
        if (closure_ids.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        const Result<std::size_t> closure_result = catalog.hard_closure(root_ids,
            std::span<AssetId>(closure_ids.pointer, catalog_entries == 0 ? 0 : catalog_entries));
        if (!closure_result)
        {
            if (closure_result.error() == AssetError::DependencyCycle)
            {
                report_cycle_text(catalog);
            }
            else if (closure_result.error() == AssetError::MissingDependency)
            {
                Detail::set_error_text("ID::Asset::load_collection_closure: 根或硬依赖目标缺失（MissingDependency）");
            }
            return closure_result.error();
        }
        const std::size_t closure_count = closure_result.value();
        if (closure_count == 0 || closure_count > static_cast<std::size_t>(kCatalogMaxEntries))
        {
            return AssetError::InvalidData;
        }

        const std::size_t soft_capacity = closure_count * static_cast<std::size_t>(kMaxDependencies);
        ArrayGuard<AssetId> soft_ids{ new (std::nothrow) AssetId[soft_capacity == 0 ? 1 : soft_capacity] };
        if (soft_ids.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        ArrayGuard<CollectionClosureMember> members{ new (std::nothrow) CollectionClosureMember[closure_count] };
        ArrayGuard<AssetByteLease> leases{ new (std::nothrow) AssetByteLease[closure_count] };
        ArrayGuard<const CatalogEntry*> loaded_entries{ new (std::nothrow) const CatalogEntry*[closure_count] };
        if (members.pointer == nullptr || leases.pointer == nullptr || loaded_entries.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }

        AssetManager& manager = AssetManager::instance();
        std::size_t total_bytes = 0;
        std::size_t soft_count_accum = 0;

        for (std::size_t index = 0; index < closure_count; ++index)
        {
            const AssetId id = closure_ids.pointer[index];
            const CatalogEntry* const entry = catalog.find(id);
            if (entry == nullptr || entry->is_tombstone)
            {
                rollback_loaded(manager, leases.pointer, static_cast<std::uint32_t>(index));
                Detail::set_error_text("ID::Asset::load_collection_closure: 条目缺失或为 tombstone");
                return AssetError::MissingDependency;
            }

            std::byte* bytes = nullptr;
            std::size_t bytes_size = 0;
            const AssetError entry_error = read_entry_bytes(mount_impl, entry->relative_path,
                max_entry_bytes, bytes, bytes_size);
            if (entry_error != AssetError::None)
            {
                rollback_loaded(manager, leases.pointer, static_cast<std::uint32_t>(index));
                return entry_error;
            }
            ArrayGuard<std::byte> bytes_guard{ bytes };

            if (options.max_total_entry_bytes != 0)
            {
                if (total_bytes > options.max_total_entry_bytes
                    || bytes_size > options.max_total_entry_bytes - total_bytes)
                {
                    rollback_loaded(manager, leases.pointer, static_cast<std::uint32_t>(index));
                    Detail::set_error_text("ID::Asset::load_collection_closure: 条目字节合计超过上限");
                    return AssetError::OutOfBudget;
                }
                total_bytes += bytes_size;
            }

            AssetId stored_id{};
            if (read_idas_header_asset_id(ByteView{ bytes, bytes_size }, stored_id)
                && !is_empty_asset_id(stored_id) && stored_id != entry->asset_id)
            {
                rollback_loaded(manager, leases.pointer, static_cast<std::uint32_t>(index));
                Detail::set_error_text("ID::Asset::load_collection_closure: IDAS 头内资产 ID 与目录条目不一致");
                return AssetError::InvalidData;
            }

            SelectOptions select{};
            select.format_key = entry->format_key;
            select.variant = entry->variant;
            LoadOptions load_options{};
            load_options.max_bytes = max_entry_bytes;
            Result<AssetByteLease> loaded = manager.load_memory_as(
                std::span<const std::byte>(bytes, bytes_size), entry->type_key, entry->layout_key,
                select, load_options);
            if (!loaded)
            {
                const AssetError load_error = loaded.error();
                rollback_loaded(manager, leases.pointer, static_cast<std::uint32_t>(index));
                return load_error;
            }
            leases.pointer[index] = std::move(loaded).value();

            CollectionClosureMember& member = members.pointer[index];
            member = CollectionClosureMember{};
            member.asset_id = id;
            member.handle = leases.pointer[index].handle();
            member.revision = entry->revision;
            member.is_root = is_root_asset(root_ids, id);
            member.is_fully_resident = true;
            loaded_entries.pointer[index] = entry;

            for (const CatalogDependency& dependency : entry->dependencies)
            {
                if (dependency.is_hard)
                {
                    continue;
                }
                bool known = false;
                for (std::size_t existing = 0; existing < soft_count_accum; ++existing)
                {
                    if (soft_ids.pointer[existing] == dependency.asset_id)
                    {
                        known = true;
                        break;
                    }
                }
                if (known)
                {
                    continue;
                }
                if (soft_count_accum >= soft_capacity)
                {
                    rollback_loaded(manager, leases.pointer, static_cast<std::uint32_t>(index + 1));
                    return AssetError::OutOfBudget;
                }
                soft_ids.pointer[soft_count_accum] = dependency.asset_id;
                ++soft_count_accum;
            }
        }

        const std::uint32_t soft_count = static_cast<std::uint32_t>(soft_count_accum);
        if (soft_count > 1)
        {
            std::sort(soft_ids.pointer, soft_ids.pointer + soft_count,
                [](const AssetId& lhs, const AssetId& rhs) noexcept
                {
                    return Detail::Collection::compare_ids_order(lhs, rhs) < 0;
                });
        }

        std::size_t pool_total = 0;
        for (std::size_t index = 0; index < closure_count; ++index)
        {
            const CatalogEntry& entry = *loaded_entries.pointer[index];
            const std::size_t texts[5] = { entry.type_key.size(), entry.format_key.size(), entry.layout_key.size(),
                entry.variant.size(), entry.relative_path.size() };
            for (const std::size_t text_size : texts)
            {
                if (is_size_add_overflow(pool_total, text_size))
                {
                    rollback_loaded(manager, leases.pointer, static_cast<std::uint32_t>(closure_count));
                    return AssetError::OutOfBudget;
                }
                pool_total += text_size;
            }
        }

        char* pool = pool_total == 0 ? nullptr : new (std::nothrow) char[pool_total];
        if (pool_total > 0 && pool == nullptr)
        {
            rollback_loaded(manager, leases.pointer, static_cast<std::uint32_t>(closure_count));
            return AssetError::OutOfBudget;
        }
        ArrayGuard<char> pool_guard{ pool };
        std::size_t pool_cursor = 0;
        auto copy_text = [pool, &pool_cursor](std::string_view text) noexcept
        {
            if (text.empty())
            {
                return std::string_view{};
            }
            std::memcpy(pool + pool_cursor, text.data(), text.size());
            const std::string_view result(pool + pool_cursor, text.size());
            pool_cursor += text.size();
            return result;
        };
        for (std::size_t index = 0; index < closure_count; ++index)
        {
            const CatalogEntry& entry = *loaded_entries.pointer[index];
            CollectionClosureMember& member = members.pointer[index];
            member.type_key = copy_text(entry.type_key);
            member.format_key = copy_text(entry.format_key);
            member.layout_key = copy_text(entry.layout_key);
            member.variant = copy_text(entry.variant);
            member.relative_path = copy_text(entry.relative_path);
        }

        CollectionClosureImpl* const impl = new (std::nothrow) CollectionClosureImpl{};
        if (impl == nullptr)
        {
            rollback_loaded(manager, leases.pointer, static_cast<std::uint32_t>(closure_count));
            return AssetError::OutOfBudget;
        }
        impl->pool = pool_guard.pointer;
        pool_guard.pointer = nullptr;
        impl->pool_size = pool_total;
        impl->members = members.pointer;
        members.pointer = nullptr;
        impl->member_count = static_cast<std::uint32_t>(closure_count);
        impl->leases = leases.pointer;
        leases.pointer = nullptr;
        impl->soft_ids = soft_ids.pointer;
        soft_ids.pointer = nullptr;
        impl->soft_count = soft_count;
        return Detail::CollectionAccess::wrap_closure(impl);
    }

    Result<AssetCollectionClosure> load_collection_closure(const AssetCollectionMount& mount,
        std::span<const std::string_view> root_id_hex, const CollectionClosureOptions& options) noexcept
    {
        if (root_id_hex.empty())
        {
            Detail::set_error_text("ID::Asset::load_collection_closure: 根 ID 文本为空");
            return AssetError::InvalidData;
        }
        if (root_id_hex.size() > kCollectionMaxRoots)
        {
            return AssetError::CapacityExceeded;
        }
        ArrayGuard<AssetId> ids{ new (std::nothrow) AssetId[root_id_hex.size()] };
        if (ids.pointer == nullptr)
        {
            return AssetError::OutOfBudget;
        }
        for (std::size_t index = 0; index < root_id_hex.size(); ++index)
        {
            const std::optional<AssetId> parsed = parse_asset_id_hex(root_id_hex[index]);
            if (!parsed.has_value() || is_empty_asset_id(*parsed))
            {
                Detail::set_error_text("ID::Asset::load_collection_closure: 根 ID 不是合法 32 位十六进制文本");
                return AssetError::InvalidData;
            }
            ids.pointer[index] = *parsed;
        }
        return load_collection_closure(mount, std::span<const AssetId>(ids.pointer, root_id_hex.size()), options);
    }
} // namespace ID::Asset
