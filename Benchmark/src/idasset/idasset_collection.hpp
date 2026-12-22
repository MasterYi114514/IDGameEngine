#pragma once

/**
 *  IDAsset 集合与分块流送正确性用例的入口声明。
 *
 *  被测对象：`IDPlugin/IDAsset/include/IDAsset/Storage/AssetCollection.hpp` 与
 *  `IDAsset/Storage/AssetStreaming.hpp` 的公开接口（连同 `AssetManager`、`AssetCatalog`、`AssetPackage`、
 *  `AssetSource`、`AssetCodec/AssetPolicy` 的公开面）；只经公开头断言，不使用私有头或测试后门；
 *  夹具与导出产物全部在构建注入的临时目录运行时生成。
 *
 *  覆盖：
 *  - 散文件集合导出：显式/派生 128 位 ID、同 ID 同内容去重与硬覆盖软、只导出硬依赖可达闭包、
 *    `catalog.json` 原子发布与条目文件路径、冲突/回滚/嵌入引用/类型与布局错配等负例；
 *  - 按 ID 复开硬软闭包：新挂载点（目录或包）按根 ID 与十六进制文本加载闭包、成员顺序与字段、
 *    `acquire` 内容、软依赖列出但不加载、环/缺失/tombstone/类型不符等负例；
 *  - `.idpak` 包等价：包内 `catalog.json` 与条目字节同目录一致、目录静默快照与包挂载的闭包成员与内容等价；
 *  - 旧挂载快照与 `AssetChunkLease` 的存活语义：追加导出后旧快照不变、`trim_to_budget` 不强删有租约数据、
 *    块缓存按预算回收后既有租约字节仍可读、关闭快照不使租约失效；
 *  - 分块流送：头/块表只读打开、`ensure_base` 与完整驻留、`update` 优先级与预算跳过、预算拒绝新块、
 *    损坏块 CRC-32 校验失败与统计；
 *  - `PackedMesh` 自定义布局：按公开面实现的静态策略自定义布局（`TypeCode=6`、独立 `LayoutKey`、
 *    交错顶点载荷）、`.pmesh` 完整文件往返与默认 `Mesh` 交叉 `acquire` 返回 `LayoutMismatch`；
 *    通过公开 `IDAsset/Codec/AssetMeshBuild.hpp` 的 build 接缝复用内置 OBJ/STL 解析器构建自定义布局，
 *    覆盖正反例、`.pmesh` 写出读回与交叉 `LayoutMismatch`（实测覆盖，不再按未覆盖处理）。
 *
 *  接线：`idasset_catalog.cpp` 的 `IdAssetCatalogCorrectnessTest` 包含本头并调用
 *  `IdAssetCollectionCorrectnessTest()`；子进程用例 `collection_reopen_closure` 由
 *  `RunIdAssetCatalogChildCase` 转发到 `RunIdAssetCollectionChildCase`（`main.cpp` 的
 *  `--idasset-catalog-child=<case>` 分支无需改动）。
 */

namespace ID::Bench
{
    /**
     *  @brief IDAsset 集合与流送正确性聚合入口
     *  @note 顺序运行导出/去重与按 ID 复开闭包、旧快照与包等价及 trim 可读性、跨进程复开（子进程隔离）、
     *        分块流送（预算拒绝、租约存活、损坏块 CRC）与 PackedMesh 自定义布局用例；只经公开接口断言，
     *        失败由 `Check` / `Uncovered` / `Skip` 收集，不终止进程
     */
    void IdAssetCollectionCorrectnessTest() noexcept;

    /**
     *  @brief 集合跨进程复开的子进程入口（`--idasset-catalog-child=collection_reopen_closure`）
     *  @param case_name 用例名；当前支持 `collection_reopen_closure`
     *  @return 0 表示子进程内全部断言通过；1 表示有断言失败；2 表示未知用例名
     *  @note 不打开 Benchmark 会话、不写官方报告；只读取父进程在固定临时目录导出的集合目录，
     *        以全新 IDAsset 会话按根 ID 打开挂载点并加载硬依赖闭包，校验不依赖父进程缓存
     */
    int RunIdAssetCollectionChildCase(const char* case_name) noexcept;
} // namespace ID::Bench
