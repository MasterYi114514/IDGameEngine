#include <cstddef>
#include <cstring>
#include <utility>

#include "IDAsset.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "IDAsset/Types/Blob.hpp"
#include "IDAsset/Types/Text.hpp"

/**
 *  IDAsset 共享拓扑探针 A（fixture，IDAssetProbeA；不写官方报告、不参与评级）。
 *
 *  暴露的 C 符号（声明见 Benchmark/src/idasset/idasset_probe_abi.hpp）：
 *  - `ID_BenchAssetProbeA_IsInitialized`：经共享 IDAsset 观察生命周期状态；
 *  - `ID_BenchAssetProbeA_TokenAddress`：本模块本地令牌地址（确认模块独立）；
 *  - `ID_BenchAssetProbeA_ManagerAddress`：本模块内 `&AssetManager::instance()` 的地址；
 *  - `ID_BenchAssetProbeA_AcquireBlobMatches` / `AcquireTextMatches`：接收 EXE 侧真实句柄，
 *    经公共接口 `acquire<T>` 取得租约并与期望内容比较（不读私有状态、不伪造句柄）。
 *
 *  导出形态：Windows 用 `__declspec(dllexport)`，GCC/Clang 用 `visibility("default")`。
 *  本文件只从 PUBLIC 侧包含 IDAsset 公开头，不包含 Benchmark 私有头、不包含 IDAsset 私有头。
 */

#if defined(_WIN32)
    #define ID_BENCH_ASSET_PROBE_API __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
    #define ID_BENCH_ASSET_PROBE_API __attribute__((visibility("default")))
#else
    #define ID_BENCH_ASSET_PROBE_API
#endif

namespace
{
    const unsigned char g_probe_a_token = 0xA1;     // 模块本地令牌：只用于确认探针来自独立模块

    int fail_code(ID::Asset::AssetError error) noexcept
    {
        return -(static_cast<int>(error) + 2);
    }
} // namespace

extern "C"
{
    /**
     *  @brief 查询经共享 IDAsset 观察到的生命周期状态
     *  @return 已初始化返回 1，未初始化返回 0
     */
    ID_BENCH_ASSET_PROBE_API int ID_BenchAssetProbeA_IsInitialized() noexcept
    {
        return ID::Asset::is_initialized() ? 1 : 0;
    }

    /**
     *  @brief 取本模块本地令牌地址
     *  @return 非空地址；与 EXE / IDAssetProbeB 的令牌地址互不相同
     */
    ID_BENCH_ASSET_PROBE_API const void* ID_BenchAssetProbeA_TokenAddress() noexcept
    {
        return &g_probe_a_token;
    }

    /**
     *  @brief 取本模块内共享管理器的地址
     *  @return `&ID::Asset::AssetManager::instance()`，与 EXE / IDAssetProbeB 比较是否同一实例
     */
    ID_BENCH_ASSET_PROBE_API const void* ID_BenchAssetProbeA_ManagerAddress() noexcept
    {
        return static_cast<const void*>(&ID::Asset::AssetManager::instance());
    }

    /**
     *  @brief 经公共接口 acquire<Blob> 持有同一资源并比较内容
     *  @param handle EXE 侧 load 取得的真实句柄
     *  @param expected 期望字节
     *  @param expected_size 期望字节数
     *  @return 0 一致；-1 内容不一致；-(error + 2) acquire 失败
     */
    ID_BENCH_ASSET_PROBE_API int ID_BenchAssetProbeA_AcquireBlobMatches(ID::Asset::AssetHandle handle,
        const void* expected, std::size_t expected_size) noexcept
    {
        auto result = ID::Asset::AssetManager::instance().acquire<ID::Asset::Blob>(handle);
        if (!result)
        {
            return fail_code(result.error());
        }

        auto lease = std::move(result).value();
        const std::span<const std::byte> bytes = lease.view().bytes;
        if (bytes.size() != expected_size)
        {
            return -1;
        }
        if (bytes.size() != 0)
        {
            if (expected == nullptr || std::memcmp(bytes.data(), expected, bytes.size()) != 0)
            {
                return -1;
            }
        }
        return 0;
    }

    /**
     *  @brief 经公共接口 acquire<Text> 持有同一资源并比较内容
     *  @param handle EXE 侧 load 取得的真实句柄
     *  @param expected 期望文本字节（已去首部 BOM 的视图）
     *  @param expected_size 期望字节数
     *  @return 0 一致；-1 内容不一致；-(error + 2) acquire 失败
     */
    ID_BENCH_ASSET_PROBE_API int ID_BenchAssetProbeA_AcquireTextMatches(ID::Asset::AssetHandle handle,
        const char* expected, std::size_t expected_size) noexcept
    {
        auto result = ID::Asset::AssetManager::instance().acquire<ID::Asset::Text>(handle);
        if (!result)
        {
            return fail_code(result.error());
        }

        auto lease = std::move(result).value();
        const std::string_view text = lease.view().text;
        if (text.size() != expected_size)
        {
            return -1;
        }
        if (text.size() != 0)
        {
            if (expected == nullptr || std::memcmp(text.data(), expected, text.size()) != 0)
            {
                return -1;
            }
        }
        return 0;
    }
} // extern "C"
