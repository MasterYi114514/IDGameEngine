# IDAsset

资产插件的骨架：当前**能力为空**，公开接口尚未编写，由插件作者后续补齐。
本文件只写消费者现在可观察的边界与代价，不描述尚未存在的接口。

- 命名空间：`ID::Asset`（当前为空）
- 插件版本：`0.1.0`（`ID_ASSET_VERSION_MAJOR` = 0、`ID_ASSET_VERSION_MINOR` = 1、`ID_ASSET_VERSION_PATCH` = 0）
- 接口版本：`1`（`ID_ASSET_API_VERSION`；公开面尚未冻结）
- 链接形态：清单 `requirements` 为空数组——**静态与动态形态均可被项目选择，默认 `STATIC`**
- 直接依赖：`IDLog`、`IDJson`
- 构建入口：本目录自带 `CMakeLists.txt`，按普通 CMake 目标 `IDAsset` 构建，不以先运行 `ID` 或读取清单为前提

性能**未测量**：本文件不给任何数字、量级估算或评级；正式读数只能来自 `Benchmark` 的正式报告。

## 1. 能力概述

当前**没有任何资产能力**：本插件不提供资产格式、加载、缓存、导出或清单解析的实现与接口。

| 项 | 当前状态 |
| --- | --- |
| 资产格式与内存表示 | 未设计、未实现 |
| 资产加载与缓存策略 | 未设计、未实现 |
| 公开类型、函数与常量 | 无（`namespace ID::Asset` 为空） |
| 业务实现 | 无（`src/IDAsset.cpp` 是空占位翻译单元） |

明确不归本插件承担的能力：

- **JSON 解析与写出语义**：留在 `IDJson`（`ID::Json`）。本插件不复制、不另立一份 JSON 实现，也不在公开头里
  重新定义 JSON 值类型或错误码；需要 JSON 时直接用 `IDJson` 的公开头。
- 渲染、物理与游戏世界能力：分别归对应插件；本插件既不提供也不依赖它们。

## 2. 接口清单

| 头 | 内容 |
| --- | --- |
| `IDAssetCore.hpp` | 版本宏与导出宏：`ID_ASSET_VERSION_MAJOR` / `ID_ASSET_VERSION_MINOR` / `ID_ASSET_VERSION_PATCH`、`ID_ASSET_API_VERSION`、三段式 `ID_ASSET_API` |
| `IDAsset.hpp` | 聚合入口头：只包含 `IDAssetCore.hpp`，并声明空的 `namespace ID::Asset` |

- 两个头当前都**不声明任何类型、函数或变量**：`IDAssetCore.hpp` 只有宏（不含任何 `#include`、不承载类型），
  `IDAsset.hpp` 只有一条指向它的 `#include` 与一个空命名空间。
- `IDAsset.hpp` 只做入口，不做全量伞包含；公开接口补齐时按概念拆分为独立公开头，消费者按需单独包含。
- 三段式导出宏：`ID_ASSET_STATIC` 已定义时 `ID_ASSET_API` 为空；定义 `ID_ASSET_EXPORTS` 的一段为导出
  （Windows `__declspec(dllexport)`、GCC/Clang `visibility("default")`）；其余情形为导入或空。

## 3. 最小示例

**暂无可用 API，不提供示例。** 公开接口尚未编写，任何调用代码都是杜撰；接口落地后由插件作者补上可编译示例，
签名与字段名逐字取自公开头。

## 4. 依赖与 include 可见性

- 直接依赖（清单 `dependencies`）：`IDLog`、`IDJson`，两者均为必选上游。
- `IDLog` 供本插件实现内部打日志，`IDJson` 供本插件解析资产清单与文档；**JSON 语义留在 `IDJson`**，
  本插件不复制其解析、写出或错误码定义。
- **上游一律 `PRIVATE` 链接**：`IDLog` 与 `IDJson` 只在 `IDAsset` 的实现内可见，它们的 include 路径与形态宏
  **不向消费者传播**。
- `Common` 头经 `IDCommonHeaders` 以 `PUBLIC` 链接；本插件清单声明 `common_headers` 为 `["Core/Core.hpp"]`，
  骨架阶段尚未有实现引用它。
- 本目录 `CMakeLists.txt` 的 `target_link_libraries(IDAsset ...)` 即 `PUBLIC IDCommonHeaders` 与
  `PRIVATE IDLog`、`PRIVATE IDJson`，与上述作用域一致。
- **公开头若使用 `IDJson` / `IDMath` 等上游类型**：因为上游是 `PRIVATE` 链接，消费者必须**自行依赖该上游插件
  并包含它的公开头**，不能靠 `IDAsset` 的链接项获得上游的 include 路径或形态宏。当前公开头不引用任何上游类型。

## 5. 配置项

清单 `options` 为空：本插件当前**没有可选项**，也不提供任何编译期功能开关。

清单资产声明现状：

| 字段 | 取值 |
| --- | --- |
| `name` | `IDAsset`（等于所在目录名） |
| `dependencies` | `["IDLog", "IDJson"]`（均为必选上游） |
| `requirements` | `[]`（静态/动态均可，默认 `STATIC`） |
| `header_dirs` | `["include"]` |
| `common_headers` | `["Core/Core.hpp"]` |
| `source_dirs` | `["src"]` |
| `vendor_dirs` / `shared_vendors` / `files` | 均为空（无三方依赖，无随交付的单文件） |

- 静态与动态形态的切换开关在本插件自己的 `CMakeLists.txt` 里：
  `option(IDASSET_BUILD_SHARED "Build IDAsset as a shared library" OFF)`，默认 `OFF` 即静态库 `IDAsset`。
  它是构建期开关，不是清单 `options` 里的项，也不改变 `requirements`（`[]`：静态与动态皆可被项目选择，默认 `STATIC`）。
- 形态宏由构建目标按分支传递：静态分支以 `PUBLIC` 定义 `ID_ASSET_STATIC`，共享分支以 `PRIVATE` 定义
  `ID_ASSET_EXPORTS`，**消费者不要自行定义**；`ID_ASSET_API` 的三段式展开（见第 2 节）以这两个宏为条件。

## 6. 线程与生命周期前提

- 当前**没有运行期状态**：`namespace ID::Asset` 为空，没有初始化、更新或清理入口，因此不参与初始化顺序，
  也不对任何线程模型作要求。
- 现存内容只有版本宏与导出宏，全部在编译期求值。
- 接口补齐后，线程、所有权（谁分配谁释放）与失败语义必须写进对应公开头的文档块，并同步本文件。

## 7. 已知限制

1. **能力为空**：选中本插件当前不会得到任何资产功能。
2. **公开接口与接口版本未冻结**：`ID_ASSET_API_VERSION` 目前为 1，只是首个接口版本号；公开面补齐时可能发生
   破坏性变化，届时递增接口版本并在本文件写明迁移方式。
3. **无三方依赖**：没有 `vendor/`、`LICENSE` 与 `files` 单文件；后续若引入三方依赖，许可与来源说明必须随交付
   并存进清单的 `files`。
4. **无日志器文件**：本插件当前不创建模块日志器；`IDLog` 目前只是清单声明的必选上游。

## 8. 验证状态

- 已由本机 MinGW GCC 16.2.0（CMake 4.4.4，`Debug`）真实构建两种形态：静态（默认）产出静态库
  `libIDAsset.a`；以 `-DIDASSET_BUILD_SHARED=ON` 配置的共享形态产出 `libIDAsset.dll` 与导入库
  `libIDAsset.dll.a`。骨架只有空占位翻译单元，构建成功只说明目标可构建与链接，不代表接口可用。
- 上述构建证据只覆盖该工具链与 `Debug` 配置；MSVC、`Release`、LTO 与其它平台**未验证**，
  共享形态的运行期加载与符号导出行为也**未验证**。
- `ID` 工具对本插件清单的发现与只读解析已验证；真实用户项目的组装与构建**未验证**，归 `ID` 工具的验证范围。
- 正确性测试与性能测量归 `Benchmark`，本插件当前没有测试域与测量记录。

## 9. 版本与接口版本

- 插件版本 **0.1.0**：`ID_ASSET_VERSION_MAJOR` = 0、`ID_ASSET_VERSION_MINOR` = 1、`ID_ASSET_VERSION_PATCH` = 0。
- 接口版本 **1**：`ID_ASSET_API_VERSION` = 1；破坏性变更必须递增接口版本，并同步公开头与本文件。
- 清单 `plugin_config.json` 当前没有版本字段（属清单模型缺口），本文件的版本号取自 `include/IDAssetCore.hpp`。
- 公开命名空间：`ID::Asset`（插件名去掉 `ID` 前缀）。
