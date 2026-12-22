#pragma once

#include <cstddef>

#include "IDAsset/Core/AssetHandle.hpp"

/**
 *  IDAsset 共享拓扑探针的私有 ABI 声明与构建形态兜底。
 *
 *  `BENCHMARK_IDASSET_SHARED` 由构建清单注入 0/1：
 *  - 1 = 本构建链接共享 IDAsset 与 `IDAssetProbeA` / `IDAssetProbeB` 两个夹具 DLL；
 *  - 0 = STATIC 形态，探针 DLL 不参与构建（缺失时按 0 兜底，不猜值）。
 *
 *  探针暴露：
 *  （1）各模块的 `&AssetManager::instance()` 地址（比较 EXE 与两个 DLL 是否访问同一共享 Manager）；
 *  （2）各模块独立的本地令牌地址（确认探针来自独立模块，不冒充 Manager 地址）；
 *  （3）共享 IDAsset 观察到的生命周期状态；
 *  （4）跨模块 `acquire<Blob>` / `acquire<Text>`：接收 EXE 侧 `load` 取得的真实 `AssetHandle`（8 字节平凡
 *      可复制 POD，按值跨 C ABI 传递），经公共接口取得租约并与期望内容比较。
 *
 *  跨模块 acquire 返回码约定：
 *  - `0`：acquire 成功且内容与期望一致；
 *  - `-1`：acquire 成功但内容/长度不一致；
 *  - `-(error + 2)`：acquire 失败，`error` 为 `ID::Asset::AssetError` 的数值。
 *
 *  C 符号按模块区分：EXE 侧 `ID_BenchAssetProbeExe_*`、夹具 A `ID_BenchAssetProbeA_*`、
 *  夹具 B `ID_BenchAssetProbeB_*`；非 Windows 平台由夹具源以 `visibility("default")` 导出。
 */

#if !defined(BENCHMARK_IDASSET_SHARED)
    #define BENCHMARK_IDASSET_SHARED 0
#endif

#if BENCHMARK_IDASSET_SHARED
extern "C"
{
    /**
     *  @brief 查询 EXE 侧观察到的 IDAsset 生命周期状态
     *  @return 已初始化返回 1，未初始化返回 0
     */
    int ID_BenchAssetProbeExe_IsInitialized() noexcept;

    /**
     *  @brief 取 EXE 模块内的本地令牌地址
     *  @return 非空；与其它模块令牌地址互不相同（确认探针来自独立模块）
     */
    const void* ID_BenchAssetProbeExe_TokenAddress() noexcept;

    /// @brief 取 EXE 模块内 `&ID::Asset::AssetManager::instance()` 的地址
    const void* ID_BenchAssetProbeExe_ManagerAddress() noexcept;

    /// @brief 查询 IDAssetProbeA 模块（经共享 IDAsset）观察到的生命周期状态：已初始化 1 / 未初始化 0
    int ID_BenchAssetProbeA_IsInitialized() noexcept;

    /// @brief 取 IDAssetProbeA 模块内的本地令牌地址（非空）
    const void* ID_BenchAssetProbeA_TokenAddress() noexcept;

    /// @brief 取 IDAssetProbeA 模块内 `&ID::Asset::AssetManager::instance()` 的地址
    const void* ID_BenchAssetProbeA_ManagerAddress() noexcept;

    /**
     *  @brief 在 IDAssetProbeA 模块内经公共接口 `acquire<Blob>` 持有同一资源并比较内容
     *  @param handle EXE 侧 `load` 取得的真实句柄（按值传递的 8 字节平凡 POD）
     *  @param expected 期望字节（可为空当且仅当 expected_size == 0）
     *  @param expected_size 期望字节数
     *  @return 0 一致；-1 内容不一致；-(error + 2) acquire 失败
     */
    int ID_BenchAssetProbeA_AcquireBlobMatches(ID::Asset::AssetHandle handle,
        const void* expected, std::size_t expected_size) noexcept;

    /**
     *  @brief 在 IDAssetProbeA 模块内经公共接口 `acquire<Text>` 持有同一资源并比较内容
     *  @param handle EXE 侧 `load` 取得的真实句柄
     *  @param expected 期望 UTF-8 文本（已去首部 BOM 的视图字节）
     *  @param expected_size 期望字节数
     *  @return 0 一致；-1 内容不一致；-(error + 2) acquire 失败
     */
    int ID_BenchAssetProbeA_AcquireTextMatches(ID::Asset::AssetHandle handle,
        const char* expected, std::size_t expected_size) noexcept;

    /// @brief 查询 IDAssetProbeB 模块（经共享 IDAsset）观察到的生命周期状态：已初始化 1 / 未初始化 0
    int ID_BenchAssetProbeB_IsInitialized() noexcept;

    /// @brief 取 IDAssetProbeB 模块内的本地令牌地址（非空）
    const void* ID_BenchAssetProbeB_TokenAddress() noexcept;

    /// @brief 取 IDAssetProbeB 模块内 `&ID::Asset::AssetManager::instance()` 的地址
    const void* ID_BenchAssetProbeB_ManagerAddress() noexcept;

    /// @brief 在 IDAssetProbeB 模块内 `acquire<Blob>` 并比较内容（返回码约定同 ProbeA）
    int ID_BenchAssetProbeB_AcquireBlobMatches(ID::Asset::AssetHandle handle,
        const void* expected, std::size_t expected_size) noexcept;

    /// @brief 在 IDAssetProbeB 模块内 `acquire<Text>` 并比较内容（返回码约定同 ProbeA）
    int ID_BenchAssetProbeB_AcquireTextMatches(ID::Asset::AssetHandle handle,
        const char* expected, std::size_t expected_size) noexcept;
} // extern "C"
#endif
