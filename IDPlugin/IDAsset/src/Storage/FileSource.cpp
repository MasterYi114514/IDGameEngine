#include "Storage/FileSource.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "Storage/PathPolicy.hpp"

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
 *  IDAsset 内部：挂载根下逐段检查并读取常规文件的实现。
 *
 *  顺序：校验相对路径 → 拼出完整路径前缀 → 每追加一段都检查存在性、重解析点与类型 →
 *  末段必须是常规文件 → 打开（拒绝重解析点）→ 取大小、按单次字节上限检查 → 一次分配整个缓冲并读满。
 *  任一步失败都释放已构造的路径缓冲并返回错误状态；成功时文件缓冲归调用方。
 *
 *  Windows 路径全程使用 UTF-8→UTF-16 的宽字符 API（挂载根与相对路径均为 UTF-8 约定），
 *  文件打开带 `FILE_FLAG_OPEN_REPARSE_POINT` 并在句柄上复核非常规/重解析点属性。
 */

namespace ID::Asset::Storage
{
    namespace
    {
        bool is_separator(char ch) noexcept
        {
            return ch == '/' || ch == '\\';
        }

        FileReadResult make_failure_status(FileReadStatus status) noexcept
        {
            FileReadResult result{};
            result.status = status;
            return result;
        }

        // 从已校验的相对路径中依次取出组件
        bool next_segment(std::string_view path, std::size_t& index, std::string_view& segment) noexcept
        {
            if (index >= path.size())
            {
                return false;
            }

            const std::size_t begin = index;
            while (index < path.size() && !is_separator(path[index]))
            {
                ++index;
            }
            segment = path.substr(begin, index - begin);
            if (index < path.size())
            {
                ++index;        // 跳过分隔符
            }
            return true;
        }

#if defined(_WIN32)
        constexpr wchar_t kNativeSeparator = L'\\';

        FileReadResult read_opened_file_wide(wchar_t* full_path, std::size_t max_bytes) noexcept
        {
            const HANDLE handle = ::CreateFileW(full_path, GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
            {
                return make_failure_status(FileReadStatus::IoError);
            }

            if (::GetFileType(handle) != FILE_TYPE_DISK)
            {
                ::CloseHandle(handle);
                return make_failure_status(FileReadStatus::IoError);      // 设备/管道等不是常规文件
            }

            BY_HANDLE_FILE_INFORMATION information{};
            if (!::GetFileInformationByHandle(handle, &information))
            {
                ::CloseHandle(handle);
                return make_failure_status(FileReadStatus::IoError);
            }
            if ((information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            {
                ::CloseHandle(handle);
                return make_failure_status(FileReadStatus::Rejected);
            }
            if ((information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            {
                ::CloseHandle(handle);
                return make_failure_status(FileReadStatus::IoError);
            }

            LARGE_INTEGER file_size{};
            if (!::GetFileSizeEx(handle, &file_size) || file_size.QuadPart < 0)
            {
                ::CloseHandle(handle);
                return make_failure_status(FileReadStatus::IoError);
            }

            const unsigned long long size_u64 = static_cast<unsigned long long>(file_size.QuadPart);
            if (size_u64 > static_cast<unsigned long long>(max_bytes)
                || size_u64 > static_cast<unsigned long long>(static_cast<std::size_t>(-1)))
            {
                ::CloseHandle(handle);
                return make_failure_status(FileReadStatus::OutOfBudget);
            }

            const std::size_t size = static_cast<std::size_t>(size_u64);
            std::byte* bytes = nullptr;
            if (size > 0)
            {
                bytes = new (std::nothrow) std::byte[size];
                if (bytes == nullptr)
                {
                    ::CloseHandle(handle);
                    return make_failure_status(FileReadStatus::OutOfMemory);
                }

                std::size_t total_read = 0;
                while (total_read < size)
                {
                    const std::size_t remaining = size - total_read;
                    const DWORD want = static_cast<DWORD>(remaining > 0x40000000ull ? 0x40000000ull : remaining);
                    DWORD got = 0;
                    if (!::ReadFile(handle, bytes + total_read, want, &got, nullptr) || got == 0)
                    {
                        delete[] bytes;
                        ::CloseHandle(handle);
                        return make_failure_status(FileReadStatus::IoError);
                    }
                    total_read += static_cast<std::size_t>(got);
                }
            }

            ::CloseHandle(handle);
            FileReadResult result{};
            result.bytes = bytes;
            result.size = size;
            result.status = FileReadStatus::Ok;
            return result;
        }

        FileReadStatus check_prefix_wide(const wchar_t* full_path, bool is_last) noexcept
        {
            const DWORD attributes = ::GetFileAttributesW(full_path);
            if (attributes == INVALID_FILE_ATTRIBUTES)
            {
                const DWORD last_error = ::GetLastError();
                if (last_error == ERROR_FILE_NOT_FOUND || last_error == ERROR_PATH_NOT_FOUND
                    || last_error == ERROR_INVALID_NAME || last_error == ERROR_BAD_NETPATH)
                {
                    return FileReadStatus::Missing;
                }
                return FileReadStatus::IoError;
            }
            if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            {
                return FileReadStatus::Rejected;        // 符号链接、联接点、云占位等一律拒绝
            }
            if (!is_last)
            {
                if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                {
                    return FileReadStatus::Missing;     // 中间组件不是目录，路径不可能解析为文件
                }
                return FileReadStatus::Ok;
            }
            if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            {
                return FileReadStatus::IoError;         // 末段是目录：不能作为文件读取
            }
            return FileReadStatus::Ok;
        }
#endif

#if !defined(_WIN32)
        FileReadStatus check_prefix_posix(const char* full_path, bool is_last) noexcept
        {
            struct stat info{};
            if (::lstat(full_path, &info) != 0)
            {
                if (errno == ENOENT || errno == ENOTDIR)
                {
                    return FileReadStatus::Missing;
                }
                return FileReadStatus::IoError;
            }
            if (S_ISLNK(info.st_mode))
            {
                return FileReadStatus::Rejected;
            }
            if (!is_last)
            {
                if (!S_ISDIR(info.st_mode))
                {
                    return FileReadStatus::Missing;
                }
                return FileReadStatus::Ok;
            }
            if (!S_ISREG(info.st_mode))
            {
                return FileReadStatus::IoError;
            }
            return FileReadStatus::Ok;
        }

        FileReadResult read_opened_file_posix(const char* full_path, std::size_t max_bytes) noexcept
        {
            const int fd = ::open(full_path, O_RDONLY | O_NOFOLLOW);
            if (fd < 0)
            {
                if (errno == ENOENT)
                {
                    return make_failure_status(FileReadStatus::Missing);
                }
                if (errno == ELOOP)
                {
                    return make_failure_status(FileReadStatus::Rejected);
                }
                return make_failure_status(FileReadStatus::IoError);
            }

            struct stat info{};
            if (::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0)
            {
                ::close(fd);
                return make_failure_status(FileReadStatus::IoError);
            }

            const unsigned long long size_u64 = static_cast<unsigned long long>(info.st_size);
            if (size_u64 > static_cast<unsigned long long>(max_bytes)
                || size_u64 > static_cast<unsigned long long>(static_cast<std::size_t>(-1)))
            {
                ::close(fd);
                return make_failure_status(FileReadStatus::OutOfBudget);
            }

            const std::size_t size = static_cast<std::size_t>(size_u64);
            std::byte* bytes = nullptr;
            if (size > 0)
            {
                bytes = new (std::nothrow) std::byte[size];
                if (bytes == nullptr)
                {
                    ::close(fd);
                    return make_failure_status(FileReadStatus::OutOfMemory);
                }

                std::size_t total_read = 0;
                while (total_read < size)
                {
                    const ssize_t got = ::read(fd, bytes + total_read, size - total_read);
                    if (got < 0)
                    {
                        if (errno == EINTR)
                        {
                            continue;
                        }
                        delete[] bytes;
                        ::close(fd);
                        return make_failure_status(FileReadStatus::IoError);
                    }
                    if (got == 0)
                    {
                        delete[] bytes;
                        ::close(fd);
                        return make_failure_status(FileReadStatus::IoError);
                    }
                    total_read += static_cast<std::size_t>(got);
                }
            }

            ::close(fd);
            FileReadResult result{};
            result.bytes = bytes;
            result.size = size;
            result.status = FileReadStatus::Ok;
            return result;
        }
#endif
    } // namespace

    FileReadResult read_bounded_file(const char* mount_root, std::string_view relative_path, std::size_t max_bytes) noexcept
    {
        if (mount_root == nullptr || !is_valid_relative_path(relative_path))
        {
            return make_failure_status(FileReadStatus::Rejected);
        }

        const std::size_t root_length = std::strlen(mount_root);
        if (root_length == 0 || root_length + 1 >= kMaxMountPathBytes)
        {
            return make_failure_status(FileReadStatus::IoError);
        }
        if (!is_valid_mount_root(std::string_view(mount_root, root_length)))
        {
            return make_failure_status(FileReadStatus::IoError);
        }
        if (root_length > kMaxResolvedPathBytes || relative_path.size() > kMaxResolvedPathBytes - root_length - 1)
        {
            return make_failure_status(FileReadStatus::Rejected);
        }

#if defined(_WIN32)
        wchar_t wide_path[kMaxResolvedPathBytes + 4] = {};
        std::size_t cursor = 0;
        if (!utf8_to_wide_path(std::string_view(mount_root, root_length), wide_path,
                               sizeof(wide_path) / sizeof(wide_path[0]), cursor))
        {
            return make_failure_status(FileReadStatus::IoError);
        }
        if (cursor == 0 || cursor >= kMaxResolvedPathBytes)
        {
            return make_failure_status(FileReadStatus::Rejected);
        }
        if (wide_path[cursor - 1] != L'/' && wide_path[cursor - 1] != L'\\')
        {
            if (cursor + 1 >= sizeof(wide_path) / sizeof(wide_path[0]))
            {
                return make_failure_status(FileReadStatus::Rejected);
            }
            wide_path[cursor] = kNativeSeparator;
            ++cursor;
        }

        const std::size_t total_components = relative_path.size();
        std::size_t index = 0;
        std::string_view segment{};
        std::size_t component_count = 0;
        while (next_segment(relative_path, index, segment))
        {
            ++component_count;
            const std::size_t segment_wide_capacity = (sizeof(wide_path) / sizeof(wide_path[0])) - cursor - 1;
            if (segment_wide_capacity == 0)
            {
                return make_failure_status(FileReadStatus::Rejected);
            }
            std::size_t segment_wide_length = 0;
            if (!utf8_to_wide_path(segment, wide_path + cursor, segment_wide_capacity, segment_wide_length))
            {
                return make_failure_status(FileReadStatus::Rejected);
            }
            cursor += segment_wide_length;
            if (cursor >= kMaxResolvedPathBytes + 3)
            {
                return make_failure_status(FileReadStatus::Rejected);
            }
            const bool is_last = (index >= total_components);
            wide_path[cursor] = L'\0';

            const FileReadStatus prefix_status = check_prefix_wide(wide_path, is_last);
            if (prefix_status != FileReadStatus::Ok)
            {
                return make_failure_status(prefix_status);
            }

            if (!is_last)
            {
                if (cursor + 1 >= sizeof(wide_path) / sizeof(wide_path[0]))
                {
                    return make_failure_status(FileReadStatus::Rejected);
                }
                wide_path[cursor] = kNativeSeparator;
                ++cursor;
            }
        }
        if (component_count == 0)
        {
            return make_failure_status(FileReadStatus::Rejected);
        }

        return read_opened_file_wide(wide_path, max_bytes);
#else
        const std::size_t capacity = root_length + relative_path.size() + 3;     // 根 + 分隔符 + 相对路径 + NUL
        char* full_path = new (std::nothrow) char[capacity];
        if (full_path == nullptr)
        {
            return make_failure_status(FileReadStatus::OutOfMemory);
        }

        std::size_t cursor = root_length;
        std::memcpy(full_path, mount_root, root_length);
        if (!is_separator(full_path[cursor - 1]))
        {
            full_path[cursor] = '/';
            ++cursor;
        }

        std::size_t index = 0;
        std::string_view segment{};
        std::size_t component_count = 0;
        while (next_segment(relative_path, index, segment))
        {
            ++component_count;
            for (const char ch : segment)
            {
                full_path[cursor] = ch;
                ++cursor;
            }
            const bool is_last = (index >= relative_path.size());
            full_path[cursor] = '\0';

            const FileReadStatus prefix_status = check_prefix_posix(full_path, is_last);
            if (prefix_status != FileReadStatus::Ok)
            {
                delete[] full_path;
                return make_failure_status(prefix_status);
            }

            if (!is_last)
            {
                full_path[cursor] = '/';
                ++cursor;
            }
        }
        if (component_count == 0)
        {
            delete[] full_path;
            return make_failure_status(FileReadStatus::Rejected);
        }

        const FileReadResult result = read_opened_file_posix(full_path, max_bytes);
        delete[] full_path;
        return result;
#endif
    }
} // namespace ID::Asset::Storage
