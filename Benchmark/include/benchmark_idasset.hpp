#pragma once

/**
 *  IDAsset 测试域声明（只有该域的函数声明，不含实现）。
 *
 *  被测对象：`IDPlugin/IDAsset` 的公开契约（`ID_ASSET_API_VERSION = 3`；以普通库方式消费，
 *  公开头 + CMake 目标 `IDAsset`，不经 `ID` 的生成接线，也不依赖运行期服务槽）。
 *
 *  覆盖：
 *  - P0：生命周期四入口与 Draining 关停、AssetManager 配置/挂载/路径策略/加载/查询/卸载/清空、
 *    64 位句柄位编码与代数推进、只移租约、Blob 与 Text 严格 UTF-8/BOM/换行、预算与回滚；
 *    容量/代数耗尽在隔离子进程中取证；共享拓扑比较 EXE 与两个夹具 DLL 的 Manager 地址并跨模块 acquire；
 *  - P1：IDAS v1 黄金字节/CRC/损坏、默认持久格式往返、运行时注册与自定义完整文件（含 game.weapon）、
 *    静态策略（含 probe/缓存分离/布局与对齐负例）、外部 owner 释放计数、失败保存保留旧文件；
 *  - P2（`IdAssetFormatsCorrectnessTest`）：OBJ/MTL、STL、glTF/GLB、IDAS 往返、纹理、WAV、JSON、CSV/TSV；
 *    OBJ/STL 有后缀长注释/长名/首行 vp 交解析器、扩展名正确损坏交解析器、前缀与已知总长判别、
 *    84 字节边界语义、未知二进制 UnknownFormat、真实歧义与显式格式优先不兜底；
 *  - 存储（`IdAssetCatalogCorrectnessTest`）：catalog.json 目录/覆盖层/闭包/环诊断、.idpak 资源包、
 *    跨进程目录回读（`--idasset-catalog-child=catalog_readback` 子进程入口已接线）；
 *  - P3：异步请求同键合并（同组与不同具名组同输入修订均精确一次解析、共享发布句柄；
 *    可控 gated codec 验证 A→B / B→A 提交先后）、两具名组持有与按组释放（外部租约 Busy 不部分改变、
 *    释放一组不抢卸他组持有的数据、释放最后持有组后句柄失效）、单归属迁移独立、单票取消跨组不影响
 *    另一票、组预算不足不窃取他组资源、帧内读批次、热重载旧租约保留、按预算回收、载荷对齐与 owner 线程回调。
 *
 *  域内实现：
 *  - `src/idasset/idasset_correctness.cpp`：P0 正确性用例与域入口（顺序调用 P1/P2/存储/P3 入口）；
 *  - `src/idasset/idasset_formats.cpp`：P2 源格式与内置类型正确性；
 *  - `src/idasset/idasset_catalog.cpp`：存储层正确性；
 *  - `src/idasset/idasset_p1.cpp`：P1 存储与消费者自定义正确性；
 *  - `src/idasset/idasset_p3.cpp`：P3 异步/读批次/热重载/资源组/回调正确性；
 *  - `src/idasset/idasset_child.cpp`：容量/代数耗尽子进程入口（`--idasset-child=<case>`）；
 *  - `src/idasset/idasset_probe_exe.cpp` 与 `fixtures/idasset-shared-manager/src/probe_{a,b}.cpp`：
 *    EXE 与两个共享夹具 DLL 的探针实现；
 *  - `src/idasset/idasset_performance.cpp`：随机查询（同轮数组对照）、内存加载、文件加载的测量。
 */

namespace ID::Bench
{
    /// @brief IDAsset 域正确性入口：依次运行 P0、P1、P2 格式、存储层与 P3 用例（STATIC 只 Skip 跨库项）
    void IdAssetCorrectnessTest() noexcept;

    /// @brief IDAsset 源格式与内置类型正确性入口（OBJ/MTL、STL、glTF/GLB、IDAS、纹理、WAV、JSON、CSV/TSV）
    void IdAssetFormatsCorrectnessTest() noexcept;

    /// @brief IDAsset 存储层正确性入口（catalog.json、.idpak、跨进程目录回读）
    void IdAssetCatalogCorrectnessTest() noexcept;

    /// @brief IDAsset P1 正确性入口（IDAS 黄金字节/损坏、注册与静态策略、owner 释放与失败保存）
    void IdAssetP1CorrectnessTest() noexcept;

    /// @brief IDAsset P3 正确性入口（请求合并/取消/关闭、读批次、热重载、资源组、对齐与 owner 线程回调）
    void IdAssetP3CorrectnessTest() noexcept;

    /// @brief IDAsset 域性能入口：随机查询（同轮数组对照）、内存与文件加载（两个工作集、采样中位数与尾部）
    void IdAssetPerformanceTest() noexcept;

    /// @brief 性能区的统计口径、参考值依据与覆盖局限说明（在指标表之后输出，不混入指标行）
    void IdAssetPerformanceNotes() noexcept;

    /**
     *  @brief 子进程分裂入口：只跑一个 IDAsset 耗尽/代数类用例并返回进程退出码
     *  @param case_name `--idasset-child=` 之后的用例名（`slots_capacity` / `generation_retire` / `generation_restart`）
     *  @return 0 表示子进程内全部断言通过；1 表示有断言失败；2 表示未知用例名
     *  @note 由父进程按退出码与捕获文件内容判定；不打开会话、不写官方报告
     */
    int RunIdAssetChildCase(const char* case_name) noexcept;

    /**
     *  @brief 跨进程目录回读的子进程入口（`--idasset-catalog-child=<case>`）
     *  @param case_name 用例名；当前支持 `catalog_readback`
     *  @return 0 表示子进程内全部断言通过；1 表示有断言失败；2 表示未知用例名
     *  @note 由父进程按退出码与捕获文件内容判定；不打开会话、不写官方报告
     */
    int RunIdAssetCatalogChildCase(const char* case_name) noexcept;
} // namespace ID::Bench
