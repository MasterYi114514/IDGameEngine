# IDPhysics

物理插件骨架。**当前能力为空，公开接口尚未编写**，由插件作者后续补齐；本目录此刻交付的是作者维护清单、构建清单 `CMakeLists.txt`、两个公开头（版本/导出宏与空命名空间声明）、空占位实现翻译单元与本文件。

本文件只写消费者可观察的行为与代价。**本插件当前性能未测量**，不给出任何估算或评级。

## 1. 能力概述

当前**无可用能力**：`namespace ID::Physics` 为空，两个公开头不声明任何类型、常量或函数。

- 领域归属：物理层能力由本插件承担，实现自研，不引入第三方物理库。
- 不属于本插件的部分：数学层（向量 / 矩阵 / 四元数、几何图元与相交判定，属 `IDMath`）、渲染与动画、日志实现（属 `IDLog`）。
- 具体能力与公开接口**尚未冻结、尚未编写**，由插件作者后续补齐；届时同步本文件的能力清单与示例。

## 2. 接口清单

| 头 | 内容 |
| --- | --- |
| `IDPhysicsCore.hpp` | 版本宏 `ID_PHYSICS_VERSION_MAJOR` / `ID_PHYSICS_VERSION_MINOR` / `ID_PHYSICS_VERSION_PATCH`、接口版本宏 `ID_PHYSICS_API_VERSION` 与三段式导出宏 `ID_PHYSICS_API`；不含任何头文件，不承载类型 |
| `IDPhysics.hpp` | 聚合入口：只包含 `IDPhysicsCore.hpp` 并声明空的 `ID::Physics`；不做全量伞包含 |

除这两个头外没有其它公开头；`ID::Physics` 内没有任何声明。

## 3. 最小示例

暂无可用 API，**不提供示例**：没有可编译的公开签名，不杜撰示例代码。

## 4. 链接形态与依赖

- 链接形态：清单 `requirements` 为 `[]` —— 静态与动态两种形态均可被项目选择，**默认静态**。形态由本目录 `CMakeLists.txt` 的构建期开关切换：`option(IDPHYSICS_BUILD_SHARED "Build IDPhysics as a shared library" OFF)`，`OFF` 构建静态库 `IDPhysics`，置 `ON` 构建共享库；该开关不属于清单 `options`，也不改变 `requirements`。
- 形态宏由构建目标按分支传递：静态分支以 `PUBLIC` 定义 `ID_PHYSICS_STATIC`（`ID_PHYSICS_API` 展开为空），共享分支以 `PRIVATE` 定义 `ID_PHYSICS_EXPORTS`（导出方）；消费者不要自行定义任一形态宏。
- 构建产物的输出目录为工程的 `bin/`（`${CMAKE_SOURCE_DIR}/bin`）：静态形态产出 `libIDPhysics.a`，共享形态产出 `libIDPhysics.dll` 与导入库 `libIDPhysics.dll.a`。
- 链接作用域：本目录 `CMakeLists.txt` 的 `target_link_libraries(IDPhysics ...)` 即 `PUBLIC IDCommonHeaders` 与 `PRIVATE IDMath`、`PRIVATE IDLog`。
- 直接依赖：清单 `dependencies` 为 `["IDMath", "IDLog"]`，两者都是必选上游，选中本插件会自动补齐它们。
- `IDLog` 是本插件的**硬依赖**：不做成 `ENABLE_LOG` 一类的可选项（清单 `options` 为 `[]`，本插件没有任何可选项）。
- 上游一律 `PRIVATE` 链接：`IDMath` 与 `IDLog` 的 include 路径与形态宏**不向消费者传播**。本插件的公开头后续若使用 `IDMath` 的类型，消费者必须**自行依赖 `IDMath` 并包含它的公开头**，不能靠链接本插件的目标获得上游的 include 路径或形态宏。
- 公共复用头：清单 `common_headers` 为 `["Core/Core.hpp"]`；`Common` 经 `IDCommonHeaders` 以 `PUBLIC` 链接，消费者自动继承它的 include 路径。
- 第三方：不引入第三方物理库，`vendor_dirs` 与 `shared_vendors` 均为空，不建 `vendor/`；后续物理实现全部自研。

## 5. 版本与接口版本

- 插件版本 **0.1.0**：`ID_PHYSICS_VERSION_MAJOR` = 0、`ID_PHYSICS_VERSION_MINOR` = 1、`ID_PHYSICS_VERSION_PATCH` = 0。
- 接口版本 **1**：`ID_PHYSICS_API_VERSION` = 1。两个版本分开表达：插件版本说明"第几个发布"，接口版本说明契约兼容性；破坏性契约变更必须递增接口版本并在本文件说明迁移。
- 版本号取自 `include/IDPhysicsCore.hpp`；清单 `plugin_config.json` 当前没有版本字段。

## 6. 配置项

无。清单 `options` 为空，本插件不提供任何可选的编译期功能开关。

构建期形态开关 `IDPHYSICS_BUILD_SHARED`（本目录 `CMakeLists.txt`，默认 `OFF` 即静态）只决定库类型，不是清单 `options` 的项，见第 4 节。

## 7. 线程与生命周期前提

- 当前没有公开类型、对象或运行期入口，因此没有线程约束，也没有初始化与清理阶段，不参与初始化顺序。
- 当前没有日志器文件与日志输出；`IDLog` 只是已声明的必选上游，热路径不打日志是后续实现的约束。
- 公开接口补齐时，线程与生命周期前提写进对应公开头与本文件。

## 8. 已知限制

1. **公开接口未编写**：本插件此刻不含任何物理能力，选中它不会给项目带来可调用的物理 API。
2. **构建证据只覆盖单一工具链与配置**：已由本机 MinGW GCC 16.2.0（CMake 4.4.4，`Debug`，生成器 `MinGW Makefiles`）真实构建静态形态产物 `bin/libIDPhysics.a`，以及以 `-DIDPHYSICS_BUILD_SHARED=ON` 配置的共享形态产物 `bin/libIDPhysics.dll` 与导入库 `bin/libIDPhysics.dll.a`。本骨架只有空占位翻译单元，构建与链接成功只说明目标可构建，不代表接口可用或运行行为；MSVC、`Release`、LTO 与其它平台**未验证**，共享形态的运行期加载与符号导出也**未验证**。
3. **性能未测量**：本插件没有 Benchmark 域与测量记录；`未测量` 是当前事实，不给估算或评级。
