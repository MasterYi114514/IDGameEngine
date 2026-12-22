#pragma once

/**
 *  IDAsset 存储层正确性用例（`catalog.json` 目录、`.idpak` 资源包区间读取、跨进程回读）的入口声明。
 *
 *  被测对象：`IDAsset/Storage/AssetCatalog.hpp` 与 `IDAsset/Storage/AssetPackage.hpp` 的公开接口
 *  （散文件目录、覆盖层与 tombstone、硬依赖闭包与环诊断、目录原子发布、包写出/打开/区间读取/校验），
 *  只经公开接口断言；夹具在运行时生成到构建注入的临时目录，不写用户数据。
 *
 *  入口由 `src/idasset/idasset_correctness.cpp` 的域入口顺序调用；`IdAssetCatalogCorrectnessTest`
 *  末尾同时调用集合与流送聚合入口 `IdAssetCollectionCorrectnessTest()`。跨进程子进程参数
 *  `--idasset-catalog-child=<case>` 已在 `Benchmark/src/main.cpp` 接线：`catalog_readback` 由本文件处理，
 *  其余用例名（含 `collection_reopen_closure`）转发到 `RunIdAssetCollectionChildCase`（非 Windows 平台
 *  仍按环境不适用登记 `Uncovered`）。
 */

namespace ID::Bench
{
    /**
     *  @brief IDAsset 存储域正确性入口：目录序列化/发布/打开/覆盖层与 tombstone/旧快照/硬依赖闭包与环诊断，
     *         资源包写出、区间读取、范围源与 CRC 校验，以及跨进程目录回读
     *  @note 每个用例自包含；失败由 `Check` 收集，不终止进程
     */
    void IdAssetCatalogCorrectnessTest() noexcept;

    /**
     *  @brief 跨进程子进程入口（`--idasset-catalog-child=<case>`）
     *  @param case_name 用例名；`catalog_readback` 由本文件处理，其余用例名（含 `collection_reopen_closure`）
     *                   转发到 `RunIdAssetCollectionChildCase`
     *  @return 0 表示子进程内全部断言通过；1 表示有断言失败；2 表示未知用例名
     *  @note 不打开 Benchmark 会话、不写官方报告；只读取父进程在固定临时目录写出的目录与资源文件
     */
    int RunIdAssetCatalogChildCase(const char* case_name) noexcept;
} // namespace ID::Bench
