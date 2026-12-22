#include <cstddef>

#include "IDAsset.hpp"
#include "IDAsset/Runtime/AssetManager.hpp"
#include "idasset/idasset_probe_abi.hpp"

/**
 *  IDAsset 共享拓扑探针的 EXE 侧实现（与两个夹具 DLL 的探针符号同形）。
 *
 *  - 本模块不导出 DLL，只提供 `ID_BenchAssetProbeExe_*` 的三个 C 符号供正确的同一 EXE 内比较；
 *  - 令牌地址取本 TU 的模块内静态字节，确认 EXE 与两个夹具 DLL 来自不同模块；
 *  - Manager 地址直接取 `&ID::Asset::AssetManager::instance()`，与 DLL 侧返回值比较；
 *  - 生命周期状态经公开 `ID::Asset::is_initialized()` 读取，不读私有状态。
 */

#if BENCHMARK_IDASSET_SHARED
namespace
{
    const unsigned char g_probe_exe_token = 0xE1;     // EXE 模块本地令牌：只用于区分模块身份
} // namespace

extern "C"
{
    int ID_BenchAssetProbeExe_IsInitialized() noexcept
    {
        return ID::Asset::is_initialized() ? 1 : 0;
    }

    const void* ID_BenchAssetProbeExe_TokenAddress() noexcept
    {
        return &g_probe_exe_token;
    }

    const void* ID_BenchAssetProbeExe_ManagerAddress() noexcept
    {
        return static_cast<const void*>(&ID::Asset::AssetManager::instance());
    }
} // extern "C"
#endif
