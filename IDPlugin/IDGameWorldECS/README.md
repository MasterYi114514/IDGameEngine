# IDGameWorldECS

游戏世界（ECS）运行时插件的**空骨架**。命名空间 `ID::GameWorldECS`，交付形态 `STATIC`，无第三方依赖。

- 插件版本 `0.1.0`（`ID_GAMEWORLDECS_VERSION_MAJOR` = 0、`MINOR` = 1、`PATCH` = 0）；接口版本 `1`（`ID_GAMEWORLDECS_API_VERSION` = 1）
- **当前能力为空，公开接口尚未编写**，由插件作者后续补齐；本文件不杜撰任何签名，也不提供示例 API
- 直接依赖：`IDLog`、`IDMath`、`IDPhysics`、`IDWindow`、`IDAsset`（必选上游），外加渲染依赖组 `["IDRendererRHI", "IDRendererOpenGL"]`（至少选一）
- 链接形态约束：清单 `requirements` 为 `STATIC_ONLY`，只能以静态库形态被选择
- 构建入口：本目录手写 `CMakeLists.txt` 声明普通库目标 `IDGameWorldECS`（固定 `STATIC`），可直接由 CMake 构建，不以先运行 `ID` 或读取清单为前提；它由 `IDPlugin/CMakeLists.txt` 的 `add_subdirectory` 接入（该文件 10 条 `add_subdirectory` 中排在 `IDGameWorld` 之后）
- 交付内容：`include/`（公开头）、`src/`（占位实现）、`plugin_config.json`、手写 `CMakeLists.txt`（构建清单）与本文件

本文件只写消费者可观察的行为与代价。**本插件性能未测量**，不给任何数字、量级估计或评级。

## 1. 当前状态

| 项 | 现状 |
| --- | --- |
| 公开接口 | **尚未编写**：`ID::GameWorldECS` 命名空间为空，没有任何类型、函数或常量 |
| 公开头 | `IDGameWorldECSCore.hpp`（版本宏与导出宏）、`IDGameWorldECS.hpp`（聚合入口）两个 |
| 实现 | `src/IDGameWorldECS.cpp` 是空占位翻译单元，只作为库目标的锚点与头文件自包含检查，无业务逻辑 |
| 运行期接口 | 无：没有初始化、更新、清理、版本查询一类入口，因此不参与初始化顺序，也没有线程前提 |
| 选项 | 清单 `options` 为空数组；渲染组派生开关见 §3.3，不写进 `options` |
| 三方资产 | 无：没有 `vendor/`、`shared_vendors`、`files`（无三方许可文件），也没有 `private/`、日志器文件或测试域 |

## 2. 接口清单

| 头 | 内容 |
| --- | --- |
| `IDGameWorldECSCore.hpp` | 插件版本宏 `0/1/0`、接口版本宏 `1`、导出宏 `ID_GAMEWORLDECS_API` 三段式（`ID_GAMEWORLDECS_STATIC` / `ID_GAMEWORLDECS_EXPORTS` / 其余）；不含任何 `#include`，不承载类型 |
| `IDGameWorldECS.hpp` | 聚合入口：只包含 `IDGameWorldECSCore.hpp` 并声明空的 `namespace ID::GameWorldECS`；**不做全量伞包含**，后续业务头由需要它们的消费者自行包含 |

导出宏语义：本插件以 `STATIC` 交付，构建清单对目标设置 `ID_GAMEWORLDECS_STATIC`，`ID_GAMEWORLDECS_API` 展开为空；若将来改为 `SHARED`，只需在构建清单里为库自身定义 `ID_GAMEWORLDECS_EXPORTS`，消费者侧无需改代码。形态宏由本插件的构建目标传递，消费者不要自行定义。

## 3. 依赖

### 3.1 直接依赖（必选上游）

`IDLog`、`IDMath`、`IDPhysics`、`IDWindow`、`IDAsset`

- 选中本插件后，工具自动补齐这五个上游及其各自的必选上游。
- 五个都是必选上游，不能在项目里删减其中任意一个。

### 3.2 渲染依赖组（至少选一）

清单的 `dependencies` 里另有一组：`["IDRendererRHI", "IDRendererOpenGL"]`

- 语义是**至少选一**；两个也可以同时启用。
- 选中本插件**不自动补齐**组内任何成员：项目必须在自己的 `plugins.json` 里**显式选出**该组至少一个成员。
- 工具**不代选**、**不按书写顺序或目录顺序挑选**、也不静默改选另一个成员；一个都没选时项目解析失败，诊断里会列出该组候选。
- 组内被选中的成员按它自己的清单继续补齐它的必选上游；未选中的成员不进依赖闭包、不复制资产、不生成链接项；本插件也不会把组外插件带进闭包。

### 3.3 依赖组派生的开关与宏

派生名只由本插件名与成员插件名推出，**不写进本插件清单的 `options`**（那里是空数组）：

| CMake option 变量 | 派生宏（本插件翻译单元内 `PRIVATE`） | 成员 |
| --- | --- | --- |
| `IDGAMEWORLDECS_ENABLE_IDRENDERERRHI` | `ID_GAMEWORLDECS_ENABLE_IDRENDERERRHI` | `IDRendererRHI` |
| `IDGAMEWORLDECS_ENABLE_IDRENDEREROPENGL` | `ID_GAMEWORLDECS_ENABLE_IDRENDEREROPENGL` | `IDRendererOpenGL` |

- 两个 `option()` 由本插件自己的 `CMakeLists.txt` 声明，默认 `ON`：引擎整树手写的那份 `CMakeLists.txt` 因此保持默认 `ON`，在两个 Renderer 都接入时可直接构建。
- 用户项目不由人手工改复制后的插件 `CMakeLists.txt`：`ID` 按解析结果写出该 option 的默认值，并在 configure 时以 `-D<变量>=ON|OFF` 传入，已启用的成员传 `ON`、未启用的传 `OFF`。
- 取值语义：某成员开关为 `ON` 时，该成员目标必须已存在（否则配置失败），并在本插件内 `PRIVATE` 链接；两个开关都为 `OFF` 时配置失败，不生成"没有任何渲染后端"的库。
- 派生宏只定义在本插件的翻译单元内（`PRIVATE`），取值显式为 `1`（`ON`）或 `0`（`OFF`），不向消费者传播；当前空骨架不读取它们。
- 引擎整树（默认两个都 `ON`）与用户项目（按解析结果取值）的两套构建身份不同，这是预期行为；需要一致读数时按实际解析结果判断。

### 3.4 上游一律 `PRIVATE`

- `dependencies` 中的上游（含已启用的渲染组成员）一律 `PRIVATE` 链接：上游只在本插件的实现内使用，其 include 路径与形态宏**不向消费者传播**。
- `Common` 经 `IDCommonHeaders` 以 `PUBLIC` 链接（本插件的 `common_headers` 为 `Core/Core.hpp`）；`Common` 不写进任何清单的 `dependencies`。
- 由此得到一条直接后果：**后续公开头一旦使用 `IDMath` 或任何其它上游的类型，消费者必须自行依赖该上游并包含它的公开头**，不能靠本插件的链接项获得上游的 include 路径或形态宏。当前骨架的公开头不引用任何上游类型。

### 3.5 与 `IDGameWorld` 的关系

`IDGameWorldECS` 与 `IDGameWorld` **互相独立、互不依赖，允许在同一项目中同时启用**：两者各自独立检查同一渲染依赖组（各自都需要项目中至少有一个组成员被选中），不互相写进对方的 `dependencies`，也不由其中一个承载另一个的职责。

## 4. 最小示例

**暂无可用 API，不提供示例。** 当前 `ID::GameWorldECS` 命名空间为空、公开接口尚未编写，任何示例都会是杜撰的签名。

`IDGameWorldECS.hpp` 只包含 `IDGameWorldECSCore.hpp` 并声明空的 `namespace ID::GameWorldECS`，包含它拿不到任何类型、函数或常量。

## 5. 配置项

| 配置 | 取值 | 默认 | 作用 |
| --- | --- | --- | --- |
| 插件清单 `options` | 空数组 | — | 本插件当前没有自有选项 |
| `IDGAMEWORLDECS_ENABLE_IDRENDERERRHI` | `ON` / `OFF` | 插件 `CMakeLists.txt` 为 `ON`；用户项目取解析结果 | 是否启用 `IDRendererRHI` 后端；对应派生宏 `ID_GAMEWORLDECS_ENABLE_IDRENDERERRHI` 取 `1` / `0` |
| `IDGAMEWORLDECS_ENABLE_IDRENDEREROPENGL` | `ON` / `OFF` | 插件 `CMakeLists.txt` 为 `ON`；用户项目取解析结果 | 是否启用 `IDRendererOpenGL` 后端；对应派生宏 `ID_GAMEWORLDECS_ENABLE_IDRENDEREROPENGL` 取 `1` / `0` |
| 宏 `ID_GAMEWORLDECS_STATIC` | 定义 / 不定义 | 由目标 `PUBLIC` 传递 | 静态形态下把 `ID_GAMEWORLDECS_API` 展开为空；消费者不要自行定义 |
| 宏 `ID_GAMEWORLDECS_EXPORTS` | 定义 / 不定义 | 只由构建清单为库自身定义 | 将来的 `SHARED` 形态用；消费者不要自行定义 |

两个渲染组开关都属于依赖组派生，不是清单 `options` 条目；不存在第三个开关，也不会合并成一个开关。

## 6. 线程与生命周期前提

- 当前没有运行期接口，因此没有线程约束、初始化阶段与清理阶段，也不参与初始化顺序。
- 后续若引入有状态能力，初始化前提、失败与回滚、清理是否必须调用、线程归属必须写进公开头与本文件。

## 7. 已知限制

1. **能力为空**：没有世界 / ECS 业务类型与函数；不提供示例 API。
2. **无运行期版本查询**：版本只以编译期宏提供（`IDGameWorldECSCore.hpp`）。
3. **派生开关当前无人读取**：空骨架不按渲染后端裁剪任何二进制；只有后续业务代码真正按派生宏裁剪后，不同开关组合的二进制才会不同。
4. **性能未测量**：没有 `Benchmark` 报告；本文件不给任何性能数字或评级。
5. **上游全部 `PRIVATE`**：见 §3.4，消费者拿不到上游的 include 路径与形态宏。
6. **渲染组不自动补齐**：只选本插件而不在 `plugins.json` 里选 Renderer 时解析失败是设计行为，不是缺陷。

## 8. 版本与接口版本

- 插件版本 `0.1.0`：`ID_GAMEWORLDECS_VERSION_MAJOR` = 0、`ID_GAMEWORLDECS_VERSION_MINOR` = 1、`ID_GAMEWORLDECS_VERSION_PATCH` = 0。插件版本说明"第几个发布"。
- 接口版本 `1`：`ID_GAMEWORLDECS_API_VERSION` = 1。接口版本说明契约兼容性；破坏性变更必须递增接口版本，并在本文件写明迁移。
- 清单 `plugin_config.json` 没有版本字段（模型缺口），版本号只在 `IDGameWorldECSCore.hpp` 的宏里，不在清单与构建描述里重复维护。

## 9. 验证状态

- **构建**：本机 MinGW GCC 16.2.0（CMake 4.4.4，`Debug`，生成器 `MinGW Makefiles`）在 `IDPlugin` 整树里真实构建出静态库 `bin/libIDGameWorldECS.a`（整树 configure 与六插件同批 `--target` 构建均退出码 0）；产物只含 `IDGameWorldECS.cpp.obj` 一个目标文件，该次构建中派生宏取 `ID_GAMEWORLDECS_ENABLE_IDRENDERERRHI=1`、`ID_GAMEWORLDECS_ENABLE_IDRENDEREROPENGL=1`。
- **未验证**：MSVC、`Release`、LTO、其它平台，以及共享形态的构建与运行期加载 / 符号导出，都没有构建或运行证据。
- **未测量、未测试**：性能未测量（无 `Benchmark` 报告，不给数字、量级估计或评级）；没有正确性测试；空骨架不读取派生宏，不按渲染后端裁剪二进制；没有可编译的 API 示例（见 §4）。构建成功只说明目标与依赖可编译链接，不代表公开接口可用。
