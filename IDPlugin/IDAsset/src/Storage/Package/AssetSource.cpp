#include "IDAsset/Storage/AssetSource.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "Storage/PathPolicy.hpp"
#include "Storage/Package/SourceAccess.hpp"
#include "Storage/Package/SourceNode.hpp"

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#else
    #include <cerrno>
    #include <fcntl.h>
    #include <sys/stat.h>
    #include <sys/types.h>
    #include <unistd.h>
#endif

/**
 *  IDAsset 内部：资产源（散文件与包内区间）的打开、定位读取与释放实现。
 *
 *  不变量：
 *  1. `AssetSource` 只持有一个引用计数源节点指针；File 节点持有句柄，Range 节点持有包快照引用；
 *  2. 读取全是独立定位读（Windows 用 OVERLAPPED 偏移、POSIX 用 pread），不共享文件游标，
 *     因此同一源可在多线程并发 `read_at`；`close()` 只做一次释放，必须与读取串行；
 *  3. 所有区间检查先查溢出：`offset <= size` 且 `out.size() <= size - offset`，越界整段拒绝；
 *  4. 打开绝对路径时拒绝非 UTF-8、非绝对、`.`/`..` 组件、目录、重解析点（Windows 句柄上复核属性，
 *     POSIX 用 O_NOFOLLOW + fstat 复核常规文件）。
 */

namespace ID::Asset::Detail
{
    namespace
    {
#if defined(_WIN32)
        struct OpenOutcome
        {
            std::uintptr_t  handle  = 0;
            std::uint64_t   size    = 0;
            AssetError      error   = AssetError::None;
        };

        OpenOutcome open_absolute_file(std::string_view absolute_path, std::uint64_t max_bytes) noexcept
        {
            wchar_t path_wide[Storage::kMaxWritePathBytes + 2] = {};
            std::size_t length = 0;
            if (!Storage::utf8_to_wide_path(absolute_path, path_wide,
                sizeof(path_wide) / sizeof(path_wide[0]), length))
            {
                return OpenOutcome{ 0, 0, AssetError::InvalidData };
            }
            (void)length;

            const HANDLE handle = ::CreateFileW(path_wide, GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
            {
                return OpenOutcome{ 0, 0, AssetError::IoError };
            }

            if (::GetFileType(handle) != FILE_TYPE_DISK)
            {
                ::CloseHandle(handle);
                return OpenOutcome{ 0, 0, AssetError::IoError };
            }

            BY_HANDLE_FILE_INFORMATION information{};
            if (!::GetFileInformationByHandle(handle, &information))
            {
                ::CloseHandle(handle);
                return OpenOutcome{ 0, 0, AssetError::IoError };
            }
            if ((information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            {
                ::CloseHandle(handle);
                return OpenOutcome{ 0, 0, AssetError::IoError };
            }
            if ((information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            {
                ::CloseHandle(handle);
                return OpenOutcome{ 0, 0, AssetError::IoError };
            }

            LARGE_INTEGER file_size{};
            if (!::GetFileSizeEx(handle, &file_size) || file_size.QuadPart < 0)
            {
                ::CloseHandle(handle);
                return OpenOutcome{ 0, 0, AssetError::IoError };
            }
            const auto size_u64 = static_cast<std::uint64_t>(file_size.QuadPart);
            if (size_u64 > max_bytes)
            {
                ::CloseHandle(handle);
                return OpenOutcome{ 0, 0, AssetError::OutOfBudget };
            }

            OpenOutcome outcome{};
            outcome.handle = reinterpret_cast<std::uintptr_t>(handle);
            outcome.size = size_u64;
            return outcome;
        }

        AssetError read_handle_at(std::uintptr_t raw_handle, std::uint64_t offset,
            std::span<std::byte> out) noexcept
        {
            const HANDLE handle = reinterpret_cast<HANDLE>(raw_handle);
            std::size_t total_read = 0;
            while (total_read < out.size())
            {
                const std::size_t remaining = out.size() - total_read;
                const DWORD want = static_cast<DWORD>(remaining > 0x40000000ull ? 0x40000000ull : remaining);

                const std::uint64_t position = offset + static_cast<std::uint64_t>(total_read);
                OVERLAPPED overlapped{};
                overlapped.Offset = static_cast<DWORD>(position & 0xFFFFFFFFull);
                overlapped.OffsetHigh = static_cast<DWORD>(position >> 32);

                DWORD got = 0;
                if (!::ReadFile(handle, out.data() + total_read, want, &got, &overlapped) || got == 0)
                {
                    return AssetError::IoError;
                }
                total_read += static_cast<std::size_t>(got);
            }
            return AssetError::None;
        }

        void close_handle(std::uintptr_t raw_handle) noexcept
        {
            (void)::CloseHandle(reinterpret_cast<HANDLE>(raw_handle));
        }
#else
        struct OpenOutcome
        {
            std::uintptr_t  handle  = 0;
            std::uint64_t   size    = 0;
            AssetError      error   = AssetError::None;
        };

        OpenOutcome open_absolute_file(std::string_view absolute_path, std::uint64_t max_bytes) noexcept
        {
            char path[Storage::kMaxWritePathBytes + 2] = {};
            std::memcpy(path, absolute_path.data(), absolute_path.size());
            path[absolute_path.size()] = '\0';

            const int fd = ::open(path, O_RDONLY | O_NOFOLLOW);
            if (fd < 0)
            {
                return OpenOutcome{ 0, 0, AssetError::IoError };
            }

            struct stat information{};
            if (::fstat(fd, &information) != 0 || !S_ISREG(information.st_mode) || information.st_size < 0)
            {
                ::close(fd);
                return OpenOutcome{ 0, 0, AssetError::IoError };
            }

            const auto size_u64 = static_cast<std::uint64_t>(information.st_size);
            if (size_u64 > max_bytes)
            {
                ::close(fd);
                return OpenOutcome{ 0, 0, AssetError::OutOfBudget };
            }

            OpenOutcome outcome{};
            outcome.handle = static_cast<std::uintptr_t>(fd);
            outcome.size = size_u64;
            return outcome;
        }

        AssetError read_handle_at(std::uintptr_t raw_handle, std::uint64_t offset,
            std::span<std::byte> out) noexcept
        {
            const int fd = static_cast<int>(raw_handle);
            std::size_t total_read = 0;
            while (total_read < out.size())
            {
                const std::uint64_t position = offset + static_cast<std::uint64_t>(total_read);
                const ssize_t got = ::pread(fd, out.data() + total_read, out.size() - total_read,
                    static_cast<off_t>(position));
                if (got < 0)
                {
                    if (errno == EINTR)
                    {
                        continue;
                    }
                    return AssetError::IoError;
                }
                if (got == 0)
                {
                    return AssetError::IoError;
                }
                total_read += static_cast<std::size_t>(got);
            }
            return AssetError::None;
        }

        void close_handle(std::uintptr_t raw_handle) noexcept
        {
            (void)::close(static_cast<int>(raw_handle));
        }
#endif
    } // namespace

    SourceNode* create_file_node(std::uintptr_t handle, std::uint64_t size) noexcept
    {
        SourceNode* node = new (std::nothrow) SourceNode{};
        if (node == nullptr)
        {
            return nullptr;
        }
        node->ref_count.store(1, std::memory_order_relaxed);
        node->kind = SourceNodeKind::File;
        node->handle = handle;
        node->size = size;
        return node;
    }

    SourceNode* create_range_node(PackageImpl* package, std::uint64_t base_offset, std::uint64_t size) noexcept
    {
        if (package == nullptr)
        {
            return nullptr;
        }
        SourceNode* node = new (std::nothrow) SourceNode{};
        if (node == nullptr)
        {
            return nullptr;
        }
        node->ref_count.store(1, std::memory_order_relaxed);
        node->kind = SourceNodeKind::Range;
        node->handle = 0;
        node->size = size;
        node->package = package;
        node->base_offset = base_offset;
        retain_package(package);
        return node;
    }

    void retain_source_node(SourceNode* node) noexcept
    {
        if (node != nullptr)
        {
            (void)node->ref_count.fetch_add(1, std::memory_order_relaxed);
        }
    }

    void release_source_node(SourceNode* node) noexcept
    {
        if (node == nullptr)
        {
            return;
        }
        const std::uint32_t previous = node->ref_count.fetch_sub(1, std::memory_order_acq_rel);
        if (previous != 1)
        {
            return;
        }

        if (node->kind == SourceNodeKind::File)
        {
            if (node->handle != 0)
            {
                close_handle(node->handle);
                node->handle = 0;
            }
        }
        else if (node->package != nullptr)
        {
            PackageImpl* const package = node->package;
            node->package = nullptr;
            release_package_ref(package);
        }
        delete node;
    }

    AssetError read_source_node(const SourceNode& node, std::uint64_t offset, std::span<std::byte> out) noexcept
    {
        if (out.empty())
        {
            return AssetError::None;
        }
        if (offset > node.size || static_cast<std::uint64_t>(out.size()) > node.size - offset)
        {
            return AssetError::InvalidData;
        }

        if (node.kind == SourceNodeKind::File)
        {
            return read_handle_at(node.handle, offset, out);
        }

        if (node.package == nullptr || offset > static_cast<std::uint64_t>(-1) - node.base_offset)
        {
            return AssetError::InvalidData;
        }
        return read_package_range(node.package, node.base_offset + offset, out);
    }

    AssetSource SourceAccess::wrap(void* impl) noexcept
    {
        return AssetSource(impl);
    }

    void* SourceAccess::raw(const AssetSource& source) noexcept
    {
        return source.m_impl;
    }

    void SourceAccess::retain(void* impl) noexcept
    {
        retain_source_node(static_cast<SourceNode*>(impl));
    }

    void SourceAccess::release(void* impl) noexcept
    {
        release_source_node(static_cast<SourceNode*>(impl));
    }
} // namespace ID::Asset::Detail

namespace ID::Asset
{
    AssetSource::~AssetSource() noexcept
    {
        close();
    }

    AssetSource::AssetSource(AssetSource&& other) noexcept
        : m_impl(other.m_impl)
    {
        other.m_impl = nullptr;
    }

    AssetSource& AssetSource::operator=(AssetSource&& other) noexcept
    {
        if (this != &other)
        {
            close();
            m_impl = other.m_impl;
            other.m_impl = nullptr;
        }
        return *this;
    }

    Result<AssetSource> AssetSource::open_file(std::string_view absolute_path, std::size_t max_bytes) noexcept
    {
        if (!Storage::is_valid_write_path(absolute_path))
        {
            return AssetError::InvalidData;
        }

        const Detail::OpenOutcome opened =
            Detail::open_absolute_file(absolute_path, static_cast<std::uint64_t>(max_bytes));
        if (opened.error != AssetError::None)
        {
            return opened.error;
        }

        Detail::SourceNode* const node = Detail::create_file_node(opened.handle, opened.size);
        if (node == nullptr)
        {
            Detail::close_handle(opened.handle);
            return AssetError::OutOfBudget;
        }
        return AssetSource(node);
    }

    bool AssetSource::is_open() const noexcept
    {
        return m_impl != nullptr;
    }

    std::uint64_t AssetSource::size() const noexcept
    {
        if (m_impl == nullptr)
        {
            return 0;
        }
        return static_cast<const Detail::SourceNode*>(m_impl)->size;
    }

    Result<std::size_t> AssetSource::read_at(std::uint64_t offset, std::span<std::byte> out) const noexcept
    {
        if (m_impl == nullptr)
        {
            return AssetError::InvalidData;
        }
        if (out.empty())
        {
            if (offset > static_cast<const Detail::SourceNode*>(m_impl)->size)
            {
                return AssetError::InvalidData;
            }
            return std::size_t{ 0 };
        }
        if (out.data() == nullptr)
        {
            return AssetError::InvalidData;
        }

        const Detail::SourceNode& node = *static_cast<const Detail::SourceNode*>(m_impl);
        if (offset > node.size || static_cast<std::uint64_t>(out.size()) > node.size - offset)
        {
            return AssetError::InvalidData;
        }

        const AssetError error = Detail::read_source_node(node, offset, out);
        if (error != AssetError::None)
        {
            return error;
        }
        return out.size();
    }

    void AssetSource::close() noexcept
    {
        if (m_impl != nullptr)
        {
            Detail::SourceNode* const node = static_cast<Detail::SourceNode*>(m_impl);
            m_impl = nullptr;
            Detail::release_source_node(node);
        }
    }
} // namespace ID::Asset
