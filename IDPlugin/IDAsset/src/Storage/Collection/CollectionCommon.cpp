#include "Storage/Collection/CollectionCommon.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "IDAsset/Core/AssetId.hpp"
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
    #include <unistd.h>
#endif

/**
 *  IDAsset 内部：集合桥公共辅助实现（确定性摘要、路径拼接与回滚删除）。
 */

namespace ID::Asset::Detail::Collection
{
    namespace
    {
        constexpr std::uint64_t kFnvPrime      = 0x100000001B3ull;
        constexpr std::uint64_t kFnvOffsetHigh = 0xCBF29CE484222325ull;
        constexpr std::uint64_t kFnvOffsetLow  = 0x84222325CBF29CE4ull;
        constexpr std::uint64_t kMixIncrement  = 0x9E3779B97F4A7C15ull;
        constexpr std::uint64_t kMixMulA       = 0xBF58476D1CE4E5B9ull;
        constexpr std::uint64_t kMixMulB       = 0x94D049BB133111EBull;

        std::uint64_t mix64(std::uint64_t value) noexcept
        {
            value += kMixIncrement;
            value = (value ^ (value >> 30)) * kMixMulA;
            value = (value ^ (value >> 27)) * kMixMulB;
            return value ^ (value >> 31);
        }

        bool is_separator(char ch) noexcept
        {
            return ch == '/' || ch == '\\';
        }
    } // namespace

    void digest_begin(Digest128& state) noexcept
    {
        state.high = kFnvOffsetHigh;
        state.low = kFnvOffsetLow;
    }

    void digest_bytes(Digest128& state, const void* data, std::size_t size) noexcept
    {
        if (size == 0 || data == nullptr)
        {
            state.low = mix64(state.low ^ size);
            return;
        }
        const auto* const bytes = static_cast<const unsigned char*>(data);
        for (std::size_t index = 0; index < size; ++index)
        {
            const std::uint64_t value = static_cast<std::uint64_t>(bytes[index]);
            state.high ^= value;
            state.high *= kFnvPrime;
            state.low ^= value + kMixIncrement;
            state.low *= kFnvPrime;
        }
        state.low = mix64(state.low ^ static_cast<std::uint64_t>(size));
    }

    void digest_u32(Digest128& state, std::uint32_t value) noexcept
    {
        unsigned char bytes[4] = {};
        for (std::uint32_t index = 0; index < 4; ++index)
        {
            bytes[index] = static_cast<unsigned char>((value >> (index * 8u)) & 0xFFu);
        }
        digest_bytes(state, bytes, sizeof(bytes));
    }

    void digest_u64(Digest128& state, std::uint64_t value) noexcept
    {
        unsigned char bytes[8] = {};
        for (std::uint32_t index = 0; index < 8; ++index)
        {
            bytes[index] = static_cast<unsigned char>((value >> (index * 8u)) & 0xFFu);
        }
        digest_bytes(state, bytes, sizeof(bytes));
    }

    AssetId digest_to_asset_id(const Digest128& state) noexcept
    {
        const std::uint64_t high = mix64(state.high ^ kMixMulA);
        const std::uint64_t low = mix64(state.low ^ kMixMulB);
        AssetId result{};
        for (std::uint32_t index = 0; index < 8; ++index)
        {
            result.bytes[index] = static_cast<std::uint8_t>((high >> (index * 8u)) & 0xFFu);
            result.bytes[8 + index] = static_cast<std::uint8_t>((low >> (index * 8u)) & 0xFFu);
        }
        if (is_empty_asset_id(result))
        {
            result.bytes[kAssetIdBytes - 1] = 1;
        }
        return result;
    }

    int compare_ids_order(const AssetId& lhs, const AssetId& rhs) noexcept
    {
        return std::memcmp(lhs.bytes, rhs.bytes, kAssetIdBytes);
    }

    bool copy_cstr(std::string_view text, char* out, std::size_t capacity) noexcept
    {
        if (out == nullptr || text.size() + 1 > capacity)
        {
            return false;
        }
        if (text.size() > 0)
        {
            std::memcpy(out, text.data(), text.size());
        }
        out[text.size()] = '\0';
        return true;
    }

    bool join_path(std::string_view root, std::string_view relative, char* out, std::size_t capacity,
        std::size_t& out_length) noexcept
    {
        out_length = 0;
        if (out == nullptr || capacity == 0 || root.empty())
        {
            return false;
        }
        const bool has_separator = is_separator(root.back());
        const std::size_t separator_bytes = has_separator ? 0u : 1u;
        if (root.size() > capacity - 1 || separator_bytes > capacity - 1 - root.size()
            || relative.size() > capacity - 1 - root.size() - separator_bytes)
        {
            return false;
        }
        std::size_t cursor = 0;
        std::memcpy(out, root.data(), root.size());
        cursor += root.size();
        if (!has_separator)
        {
            out[cursor] = '/';
            ++cursor;
        }
        if (!relative.empty())
        {
            std::memcpy(out + cursor, relative.data(), relative.size());
            cursor += relative.size();
        }
        out[cursor] = '\0';
        out_length = cursor;
        return true;
    }

    bool remove_file_utf8(std::string_view absolute_path) noexcept
    {
        if (absolute_path.empty())
        {
            return false;
        }
#if defined(_WIN32)
        wchar_t wide[Storage::kMaxWritePathBytes + 2] = {};
        std::size_t wide_length = 0;
        if (!Storage::utf8_to_wide_path(absolute_path, wide,
                sizeof(wide) / sizeof(wide[0]), wide_length))
        {
            return false;
        }
        if (::DeleteFileW(wide) != 0)
        {
            return true;
        }
        return ::GetLastError() == ERROR_FILE_NOT_FOUND;
#else
        if (absolute_path.size() + 1 > Storage::kMaxWritePathBytes)
        {
            return false;
        }
        char path[Storage::kMaxWritePathBytes + 2] = {};
        std::memcpy(path, absolute_path.data(), absolute_path.size());
        path[absolute_path.size()] = '\0';
        if (::unlink(path) == 0)
        {
            return true;
        }
        return errno == ENOENT;
#endif
    }

    AssetError map_read_status(Storage::FileReadStatus status) noexcept
    {
        switch (status)
        {
        case Storage::FileReadStatus::Ok:           return AssetError::None;
        case Storage::FileReadStatus::Missing:      return AssetError::IoError;
        case Storage::FileReadStatus::Rejected:     return AssetError::InvalidData;
        case Storage::FileReadStatus::IoError:      return AssetError::IoError;
        case Storage::FileReadStatus::OutOfBudget:  return AssetError::OutOfBudget;
        case Storage::FileReadStatus::OutOfMemory:  return AssetError::OutOfBudget;
        }
        return AssetError::IoError;
    }
} // namespace ID::Asset::Detail::Collection
