# IDGameWorld

游戏世界插件的空骨架：**当前能力为空，公开接口尚未编写**，业务类型、函数与生命周期入口由插件作者后续补齐。
本文件是消费者文档，只写已经存在的事实与边界；不杜撰任何业务 API。

- 命名空间：`ID::GameWorld`（公开头当前只声明空命名空间）
- 交付形态：`STATIC`（源码交付：清单 + 构建清单 `CMakeLists.txt` + 公开头 + 空占位实现 TU + 本文件）
- 插件版本：`0.1.0`（`ID_GAMEWORLD_VERSION_MAJOR` = 0、`MINOR` = 1、`PATCH` = 0）
- 接口版本：`1`（`ID_GAMEWORLD_API_VERSION` = 1）
- 链接形态要求：`requirements` = `["STATIC_ONLY"]`，只能以静态库形态被选择

版本号取自公开头 `IDGameWorldCore.hpp`：`plugin_config.json` 没有版本字段，本文件不从清单推断版本。

## 1. 能力概述

| 能力 | 说明 |
| --- | --- |
| 当前 | **无**。公开接口未编写，`namespace ID::GameWorld` 为空，实现 TU 不含业务逻辑 |

不提供的能力（当前阶段）：没有任何世界、渲染、物理、资产相关的公开类型或函数；本插件当前**不提供示例 API**。

## 2. 公开头

| 头 | 内容 |
| --- | --- |
| `IDGameWorldCore.hpp` | 版本宏（`ID_GAMEWORLD_VERSION_MAJOR` / `MINOR` / `PATCH`、`ID_GAMEWORLD_API_VERSION`）与三段式导出宏 `ID_GAMEWORLD_API`；不含任何头文件，不承载类型 |
| `IDGameWorld.hpp` | 聚合入口：只包含 `IDGameWorldCore.hpp` 并声明空的 `ID::GameWorld`；**不做全量伞包含**，包含它不等于拿到任何能力 |

导出宏三段：`ID_GAMEWORLD_STATIC` 存在时为空；`ID_GAMEWORLD_EXPORTS` 存在时为导出（`dllexport` / `visibility("default")`）；其余为导入/空。
形态宏由本插件的构建目标传递，消费者不要自行定义 `ID_GAMEWORLD_STATIC` 或 `ID_GAMEWORLD_EXPORTS`。

构建清单是本目录的手写 `CMakeLists.txt`（不属于生成区）：

- 库目标名 `IDGameWorld`，固定 `STATIC`；普通 CMake 配置与构建即可产出静态库，不以先运行 `ID` 或读取插件清单为前提。
- 本目标已接入 `IDPlugin/CMakeLists.txt` 的 `add_subdirectory` 列表，排在两个 Renderer 之后、`IDGameWorldECS` 之前。上游目标（含第 3.2 节被启用的 Renderer）必须已由上层构建接入，否则 configure 失败。
- `include/` 以 `PUBLIC`、`src/` 以 `PRIVATE` 进 include 路径；`IDCommonHeaders` 以 `PUBLIC` 链接，`IDLog`、`IDMath`、`IDPhysics`、`IDWindow`、`IDAsset` 以 `PRIVATE` 链接，渲染组按第 3.2 节的两个开关条件 `PRIVATE` 链接（作用域见第 4 节）。
- 目标以 `PUBLIC` 要求 `cxx_std_20`（消费者自动继承），静态库输出到 `${CMAKE_SOURCE_DIR}/bin`。

## 3. 依赖

清单 `plugin_config.json` 的直接依赖（`dependencies`）：

| 类别 | 成员 |
| --- | --- |
| 必选上游 | `IDLog`、`IDMath`、`IDPhysics`、`IDWindow`、`IDAsset` |
| 渲染依赖组 | `["IDRendererRHI", "IDRendererOpenGL"]` |

Common 头需求由清单 `common_headers` 表达：`Core/Core.hpp`（`IDPlugin/Common` 下的头，Common 经 `IDCommonHeaders` 以 `PUBLIC` 链接，不写进 `dependencies`）。

### 3.1 渲染依赖组（至少选一个，项目必须显式选择）

- 组内 `IDRendererRHI` 与 `IDRendererOpenGL` **至少选一个**；两个也可以同时启用。
- 选中 `IDGameWorld` **不会自动补齐**组内任何成员：项目必须在自己的 `plugins.json` 里**显式选择**组内至少一个成员。
- 组内一个都没选时，解析**失败**，诊断列出该组候选；工具**不代选**、**不按书写顺序或目录顺序挑选**、也**不静默改选**另一个成员。
- 被选中的成员仍按其自身清单继续补齐它的必选上游（例如两个 Renderer 各自的 `IDLog`/`IDMath`/`IDWindow`）；未选中的成员不进依赖闭包、不复制资产、不生成链接项。
- 本插件不读取项目配置、不代为决定选用哪个 Renderer。

### 3.2 渲染组派生的开关与宏

由依赖组派生，**不写进清单的 `options`**（清单 `options` 为空数组）；`option()` 由本目录手写 `CMakeLists.txt` 声明，两个都默认 `ON`：

| 派生项 | 名称 |
| --- | --- |
| CMake 选项变量 | `IDGAMEWORLD_ENABLE_IDRENDERERRHI`、`IDGAMEWORLD_ENABLE_IDRENDEREROPENGL` |
| 编译宏（`PRIVATE`，值显式为 `1` 或 `0`） | `ID_GAMEWORLD_ENABLE_IDRENDERERRHI`、`ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL` |

```cmake
option(IDGAMEWORLD_ENABLE_IDRENDERERRHI "Enable IDRendererRHI for IDGameWorld" ON)
option(IDGAMEWORLD_ENABLE_IDRENDEREROPENGL "Enable IDRendererOpenGL for IDGameWorld" ON)
```

取值口径：

- **引擎整树**：手写 `CMakeLists.txt` 里两个派生 option 默认 `ON`，两个 Renderer 都接入时可直接构建。
- **用户项目**：默认值取 `ID` 的解析结果，并在 configure 时向对应插件传 `-D<选项变量>=ON|OFF`；只选了一个 Renderer 时，另一个的选项为 `OFF`、对应宏为 `0`、不链接该 Renderer。工具不改写复制后的插件 `CMakeLists.txt`。
- 选项为 `ON` 时对应 Renderer 目标必须已存在，否则配置失败；两个都为 `OFF` 时配置失败，不生成"没有任何渲染后端"的世界库。这两类情况由本目录 `CMakeLists.txt` 在配置期以 `message(FATAL_ERROR ...)` 拦住。
- 派生宏只以 `PRIVATE` 定义在本插件自己的翻译单元上，**不向消费者传播**；公开头里看不到它们，消费者也不要自行定义。
- 本骨架的翻译单元当前尚不读取这两个宏。

## 4. 链接作用域与消费者义务

- `dependencies` 里的上游**一律 `PRIVATE` 链接**（含依赖组里被启用的成员）：上游只在实现内使用，其 include 路径与形态宏**不向消费者传播**。
- `Common` 经 `IDCommonHeaders` 一律 `PUBLIC` 链接。
- 因此：**公开头使用了 `IDMath` 或任何其它上游插件的类型时，消费者必须自己依赖该上游插件并包含它的公开头**，不能靠链接本插件获得上游的 include 路径或形态宏。
  当前骨架的公开头不引用任何上游类型（`IDGameWorldCore.hpp` 不含任何头文件，`IDGameWorld.hpp` 只含本插件 Core 头），这条规则约束作者后续的公开接口。

## 5. 与 `IDGameWorldECS` 的关系

- `IDGameWorld` 与 `IDGameWorldECS` **互相独立**：互不依赖、不互相写进对方清单、不互相承载对方职责。
- 两者**允许同时启用**，并各自独立检查同一渲染依赖组（各自的派生选项前缀分别是 `IDGAMEWORLD` 与 `IDGAMEWORLDECS`）。

## 6. 配置项

本插件清单 `options` 为空数组；当前没有插件自有选项。消费者不需要向本插件传任何项目级选项；渲染组派生选项见第 3.2 节。

## 7. 线程与生命周期前提

当前没有公开接口，也没有任何运行期状态：不需要初始化、更新或清理调用，不参与初始化顺序。
作者后续补齐接口时，线程前提、生命周期与失败语义由那时的公开头与本文档同时写明。

## 8. 已知限制

1. **能力为空**：公开接口未编写，`ID::GameWorld` 为空命名空间；引用任何世界相关类型都会编译失败。
2. **渲染组的编译期裁剪尚未实现**：派生宏已由构建层定义，但本骨架不读取它们，两个 Renderer 的选择当前不影响任何二进制内容。
3. **不提供示例**：本文件不给可编译示例，因为没有任何可用的公开 API；示例必须等作者写出接口后逐字取自公开头。
4. **无版本查询接口**：插件版本与接口版本只以 `IDGameWorldCore.hpp` 的宏暴露，没有运行期查询函数。
5. **消费者要自己依赖上游**：见第 4 节（`PRIVATE` 不传递 include 路径）。

## 9. 性能

**未测量**。本插件当前不含任何业务实现，本文档不给数字、不给量级估计，也不做评级；正式读数以 `Benchmark` 的报告为准。

## 10. 破坏性变更与接口版本

- 当前接口版本 `1` 是初值，只覆盖 `IDGameWorldCore.hpp` 的版本宏与导出宏；任何公开面变更（新增公开头、类型、函数签名、所有权或线程前提）都必须递增 `ID_GAMEWORLD_API_VERSION` 并同步更新公开头与本文件。
- 插件版本 `0.1.0` 说明这是第一个发布号；插件版本与接口版本分开表达。

## 11. 验证状态

- 清单 JSON 可解析，十项字段与取值、目录存在性、公开头内容断言与文件清单（sha256）归档在 `<工程根>\out\verify\T234\`。
- 已由本机 MinGW GCC 16.2.0（生成器 `MinGW Makefiles`，Debug）真实构建出静态库 `bin/libIDGameWorld.a`。
- 本插件**没有测试与性能测量**，性能**未测量**（见第 9 节）；构建成功只证明空占位库可编译，不构成接口可用或运行行为的结论，上述资产归档也不构成构建结论。
