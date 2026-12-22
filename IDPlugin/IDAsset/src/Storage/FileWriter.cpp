#include "Storage/FileWriter.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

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
 *  IDAsset 内部：临时路径 + 写满刷新 + 原子替换的文件写出实现。
 *
 *  临时名由目标路径加 `.tmp-<pid>-<序号>` 构成（同一目录内），以独占创建避免覆盖其它进程的临时文件；
 *  失败路径删除临时文件，不触碰既有目标文件。
 */

namespace ID::Asset::Storage
{
    namespace
    {
        std::uint32_t g_temp_sequence = 0;

#if defined(_WIN32)
        bool build_temp_wide_path(const wchar_t* target_wide, std::size_t target_length,
                                  wchar_t* out, std::size_t capacity) noexcept
        {
            if (capacity == 0 || target_length == 0)
            {
                return false;
            }
            // 目标名后缀：.tmp-<pid>-<8位十六进制序号>
            char suffix[64] = {};
            const unsigned long pid = ::GetCurrentProcessId();
            const std::uint32_t sequence = ++g_temp_sequence;
            std::size_t suffix_length = 0;
            const char* prefix = ".tmp-";
            for (std::size_t index = 0; prefix[index] != '\0'; ++index)
            {
                suffix[suffix_length] = prefix[index];
                ++suffix_length;
            }

            // 手动把 pid 转十进制（避免单次 snprintf 参数过多）
            char pid_text[16] = {};
            std::size_t pid_length = 0;
            unsigned long value = pid;
            do
            {
                pid_text[pid_length] = static_cast<char>('0' + (value % 10u));
                ++pid_length;
                value /= 10u;
            } while (value != 0 && pid_length < sizeof(pid_text));
            for (std::size_t index = 0; index < pid_length; ++index)
            {
                suffix[suffix_length] = pid_text[pid_length - 1u - index];
                ++suffix_length;
            }
            suffix[suffix_length] = '-';
            ++suffix_length;

            const char* hex = "0123456789abcdef";
            char hex_text[8] = {};
            for (std::size_t index = 0; index < 8; ++index)
            {
                hex_text[7u - index] = hex[(sequence >> (index * 4u)) & 0xFu];
            }
            for (std::size_t index = 0; index < 8; ++index)
            {
                suffix[suffix_length] = hex_text[index];
                ++suffix_length;
            }

            if (target_length + suffix_length + 1 >= capacity)
            {
                return false;
            }
            std::memcpy(out, target_wide, target_length * sizeof(wchar_t));
            for (std::size_t index = 0; index < suffix_length; ++index)
            {
                out[target_length + index] = static_cast<wchar_t>(static_cast<unsigned char>(suffix[index]));
            }
            out[target_length + suffix_length] = L'\0';
            return true;
        }

        FileWriteStatus write_file_atomic_wide(const wchar_t* target_wide, std::size_t target_length,
                                               ByteView data) noexcept
        {
            wchar_t temp_wide[kMaxWritePathBytes + 64] = {};
            if (!build_temp_wide_path(target_wide, target_length, temp_wide,
                                      sizeof(temp_wide) / sizeof(temp_wide[0])))
            {
                return FileWriteStatus::InvalidPath;
            }

            const HANDLE handle = ::CreateFileW(temp_wide, GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                                FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
            {
                return FileWriteStatus::IoError;
            }

            bool write_ok = true;
            if (data.size > 0)
            {
                if (data.data == nullptr)
                {
                    write_ok = false;
                }
                else
                {
                    std::size_t total_written = 0;
                    while (total_written < data.size)
                    {
                        const std::size_t remaining = data.size - total_written;
                        const DWORD want = static_cast<DWORD>(remaining > 0x40000000ull ? 0x40000000ull : remaining);
                        DWORD wrote = 0;
                        if (!::WriteFile(handle, data.data + total_written, want, &wrote, nullptr) || wrote == 0)
                        {
                            write_ok = false;
                            break;
                        }
                        total_written += static_cast<std::size_t>(wrote);
                    }
                }
            }

            if (write_ok && !::FlushFileBuffers(handle))
            {
                write_ok = false;
            }

            if (!::CloseHandle(handle))
            {
                write_ok = false;
            }

            if (!write_ok)
            {
                (void)::DeleteFileW(temp_wide);
                return FileWriteStatus::IoError;
            }

            if (!::MoveFileExW(temp_wide, target_wide, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            {
                (void)::DeleteFileW(temp_wide);
                return FileWriteStatus::IoError;
            }
            return FileWriteStatus::Ok;
        }
#else
        bool build_temp_path(const char* target, std::size_t target_length, char* out, std::size_t capacity) noexcept
        {
            if (capacity == 0 || target_length == 0)
            {
                return false;
            }
            char suffix[64] = {};
            std::size_t suffix_length = 0;
            const char* prefix = ".tmp-";
            for (std::size_t index = 0; prefix[index] != '\0'; ++index)
            {
                suffix[suffix_length] = prefix[index];
                ++suffix_length;
            }

            const unsigned long pid = static_cast<unsigned long>(::getpid());
            char pid_text[16] = {};
            std::size_t pid_length = 0;
            unsigned long value = pid;
            do
            {
                pid_text[pid_length] = static_cast<char>('0' + (value % 10u));
                ++pid_length;
                value /= 10u;
            } while (value != 0 && pid_length < sizeof(pid_text));
            for (std::size_t index = 0; index < pid_length; ++index)
            {
                suffix[suffix_length] = pid_text[pid_length - 1u - index];
                ++suffix_length;
            }
            suffix[suffix_length] = '-';
            ++suffix_length;

            const std::uint32_t sequence = ++g_temp_sequence;
            const char* hex = "0123456789abcdef";
            for (std::size_t index = 0; index < 8; ++index)
            {
                suffix[suffix_length] = hex[(sequence >> ((7u - index) * 4u)) & 0xFu];
                ++suffix_length;
            }

            if (target_length + suffix_length + 1 >= capacity)
            {
                return false;
            }
            std::memcpy(out, target, target_length);
            std::memcpy(out + target_length, suffix, suffix_length);
            out[target_length + suffix_length] = '\0';
            return true;
        }

        FileWriteStatus write_file_atomic_posix(const char* target, std::size_t target_length, ByteView data) noexcept
        {
            char temp_path[kMaxWritePathBytes + 64] = {};
            if (!build_temp_path(target, target_length, temp_path, sizeof(temp_path)))
            {
                return FileWriteStatus::InvalidPath;
            }

            const int fd = ::open(temp_path, O_WRONLY | O_CREAT | O_EXCL, 0644);
            if (fd < 0)
            {
                return FileWriteStatus::IoError;
            }

            bool write_ok = true;
            if (data.size > 0)
            {
                if (data.data == nullptr)
                {
                    write_ok = false;
                }
                else
                {
                    std::size_t total_written = 0;
                    while (total_written < data.size)
                    {
                        const ssize_t wrote = ::write(fd, data.data + total_written, data.size - total_written);
                        if (wrote < 0)
                        {
                            if (errno == EINTR)
                            {
                                continue;
                            }
                            write_ok = false;
                            break;
                        }
                        if (wrote == 0)
                        {
                            write_ok = false;
                            break;
                        }
                        total_written += static_cast<std::size_t>(wrote);
                    }
                }
            }

            if (write_ok && ::fsync(fd) != 0)
            {
                write_ok = false;
            }
            if (::close(fd) != 0)
            {
                write_ok = false;
            }

            if (!write_ok)
            {
                (void)::unlink(temp_path);
                return FileWriteStatus::IoError;
            }

            if (::rename(temp_path, target) != 0)
            {
                (void)::unlink(temp_path);
                return FileWriteStatus::IoError;
            }
            return FileWriteStatus::Ok;
        }
#endif
    } // namespace

    FileWriteStatus write_file_atomic(std::string_view absolute_path, ByteView data) noexcept
    {
        if (!is_valid_write_path(absolute_path))
        {
            return FileWriteStatus::InvalidPath;
        }
        if (data.size > 0 && data.data == nullptr)
        {
            return FileWriteStatus::InvalidPath;
        }

#if defined(_WIN32)
        wchar_t target_wide[kMaxWritePathBytes + 2] = {};
        std::size_t length = 0;
        if (!utf8_to_wide_path(absolute_path, target_wide, sizeof(target_wide) / sizeof(target_wide[0]), length))
        {
            return FileWriteStatus::InvalidPath;
        }
        return write_file_atomic_wide(target_wide, length, data);
#else
        char target[kMaxWritePathBytes + 2] = {};
        std::memcpy(target, absolute_path.data(), absolute_path.size());
        target[absolute_path.size()] = '\0';
        return write_file_atomic_posix(target, absolute_path.size(), data);
#endif
    }
} // namespace ID::Asset::Storage
