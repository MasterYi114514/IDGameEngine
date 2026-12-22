# IDGameWorld

游戏世界插件（命名空间 `ID::GameWorld`，静态库交付），当前落的是**带日志与生命周期的基础配置**：四个生命周期入口、
模块私有日志器与线程本地的错误文本通道。**游戏世界业务接口尚未编写**，本文件不杜撰任何业务 API。

本文件只写消费者可观察的行为与代价。**本插件当前性能未测量**，不给出任何估算或评级。

- 交付形态：`STATIC`（源码交付：清单 `plugin_config.json` + 构建清单 `CMakeLists.txt` + 公开头 `include/` + 私有实现 `src/` + 本文件）
- 链接形态要求：`requirements` = `["STATIC_ONLY"]`，只能以静态库形态被选择
- 插件版本：`0.1.0`（`ID_GAMEWORLD_VERSION_MAJOR` = 0、`MINOR` = 1、`PATCH` = 0）
- 接口版本：`1`（`ID_GAMEWORLD_API_VERSION` = 1）

版本号取自公开头 `IDGameWorldCore.hpp`：`plugin_config.json` 没有版本字段，本文件不从清单推断版本。

## 1. 能力概述

| 能力 | 现状 |
| --- | --- |
| 生命周期管理 | 四个入口：`init()`、`shutdown()`、`is_initialized()`、`last_error()` |
| 模块日志器 | 模块私有，不进公开 include：`init()` 时创建名为 `IDGameWorld` 的日志器、成功时在冷路径输出 `INFO` 日志；`shutdown()` 时销毁本模块自己的句柄 |
| 失败诊断 | 线程本地的错误文本通道，日志器未就绪时照常可读 |
| 游戏世界业务能力 | **尚未编写**：没有任何世界、实体、场景、渲染、物理、资产相关的公开类型或函数 |

## 2. 接口清单

公开头两个：

| 头 | 内容 |
| --- | --- |
| `IDGameWorldCore.hpp` | 版本宏（`ID_GAMEWORLD_VERSION_MAJOR` / `MINOR` / `PATCH`、`ID_GAMEWORLD_API_VERSION`）与三段式导出宏 `ID_GAMEWORLD_API`；不含任何头文件，不承载类型 |
| `IDGameWorld.hpp` | 聚合入口：只包含 `IDGameWorldCore.hpp`，在 `namespace ID::GameWorld` 声明四个生命周期入口；**不做全量伞包含**，包含它不等于拿到任何业务能力 |

聚合入口的四个入口：

| 入口 | 语义 |
| --- | --- |
| `ID_GAMEWORLD_API bool init()` | 幂等：已初始化时返回 `true`；失败返回 `false`，原因见 `last_error()`，可重试；`init()` 与 `shutdown()` 必须串行调用；IDLog 的生命周期必须覆盖本模块的日志使用期 |
| `ID_GAMEWORLD_API bool shutdown() noexcept` | 幂等：关闭完成或本就未初始化时返回 `true`；只销毁本模块自己的日志器句柄，**不**调用 `::ID::Log::shutdown()`（IDLog 的生命周期属于上层） |
| `ID_GAMEWORLD_API bool is_initialized() noexcept` | 查询初始化标志（原子读） |
| `ID_GAMEWORLD_API const char* last_error() noexcept` | 本线程最近一次失败文本：初始为空串，最多保留 511 字节，成功不清空；指针在本线程下次写入或线程退出前有效；日志器未就绪时也可用 |

导出宏三段：`ID_GAMEWORLD_STATIC` 存在时为空；`ID_GAMEWORLD_EXPORTS` 存在时为导出（`dllexport` / `visibility("default")`）；其余为导入或空。
形态宏由本插件的构建目标传递，消费者不要自行定义 `ID_GAMEWORLD_STATIC` 或 `ID_GAMEWORLD_EXPORTS`。

私有实现（消费者不得包含，也不在公开 include 路径上）：

- `src/IDGameWorldLifeCycle.hpp`：生命周期钩子 `LifeCycle::OnInit::IDLog_init`、`LifeCycle::OnInit::IDGameWorld_logger_init`、`LifeCycle::OnShutdown::IDGameWorld_logger_shutdown` 与错误文本写入 `Detail::set_error_text`。
- `src/Log/Log.hpp`、`src/Log/Log.cpp`：模块日志器 `IDGameWorld_logger` 与宏族 `IDGAMEWORLD_LOG_<级别>`、`IDGAMEWORLD_LOG_ASSERT`（断言宏只在构建清单在 `ID_ON_DEBUG` 为真时以 `PRIVATE` 定义 `IDGAMEWORLD_DEBUG` 的构建里生效）。

## 3. 最小示例

```cpp
#include "IDGameWorld.hpp"
#include "IDLog.hpp"

int main()
{
    // IDLog 的生命周期属于上层：先初始化 IDLog，再初始化本模块
    ::ID::Log::init();

    if (!ID::GameWorld::init())
    {
        // 失败原因走错误文本通道，日志器未就绪时也可用
        const char* reason = ID::GameWorld::last_error();
        (void)reason;
        ::ID::Log::shutdown();
        return 1;
    }

    const bool ready = ID::GameWorld::is_initialized();

    ID::GameWorld::shutdown();

    // 本模块 shutdown 不关闭 IDLog；IDLog 的生命周期由上层决定
    ::ID::Log::shutdown();
    return ready ? 0 : 1;
}
```

- 示例里的 `::ID::Log::init()` 与 `::ID::Log::shutdown()` 需要消费者**自己依赖 `IDLog` 并包含 `IDLog.hpp`**：本插件对 `IDLog` 是 `PRIVATE` 链接（见第 5 节），不向消费者传播上游的 include 路径。
- `init()` 与 `shutdown()` 必须由产品侧串行调用，不要多线程并发调用（见第 8 节）。

## 4. 链接形态与依赖

- 库目标名 `IDGameWorld`，固定 `STATIC`；普通 CMake 配置与构建即可产出静态库，不以先运行 `ID` 或读取插件清单为前提。构建清单是本目录的手写 `CMakeLists.txt`（不属于生成区）。
- 本目标已接入 `IDPlugin/CMakeLists.txt` 的 `add_subdirectory` 列表，排在两个 Renderer 之后、`IDGameWorldECS` 之前。上游目标（含第 4.2 节被启用的 Renderer）必须已由上层构建接入，否则 configure 失败。
- `include/` 以 `PUBLIC`、`src/` 以 `PRIVATE` 进 include 路径；`IDCommonHeaders` 以 `PUBLIC` 链接，`IDLog`、`IDMath`、`IDPhysics`、`IDWindow`、`IDAsset` 以 `PRIVATE` 链接，渲染组按第 4.2 节的两个开关条件 `PRIVATE` 链接（作用域见第 5 节）。
- 目标以 `PUBLIC` 要求 `cxx_std_20`（消费者自动继承），静态库输出到 `${CMAKE_SOURCE_DIR}/bin`。

清单 `plugin_config.json` 的直接依赖（`dependencies`）：

| 类别 | 成员 |
| --- | --- |
| 必选上游 | `IDLog`、`IDMath`、`IDPhysics`、`IDWindow`、`IDAsset` |
| 渲染依赖组 | `["IDRendererRHI", "IDRendererOpenGL"]` |

- `IDLog` 是本插件的**硬依赖**：不做成 `ENABLE_LOG` 一类的可选项（清单 `options` 为空数组），日志基础配置不可关闭。
- Common 头需求由清单 `common_headers` 表达：`Core/Core.hpp`（`IDPlugin/Common` 下的头，Common 经 `IDCommonHeaders` 以 `PUBLIC` 链接，不写进 `dependencies`）。
- 不引入第三方库：`vendor_dirs`、`shared_vendors`、`files` 均为空数组，本目录没有 `vendor/`。

### 4.1 渲染依赖组（至少选一个，项目必须显式选择）

- 组内 `IDRendererRHI` 与 `IDRendererOpenGL` **至少选一个**；两个也可以同时启用。
- 选中 `IDGameWorld` **不会自动补齐**组内任何成员：项目必须在自己的 `plugins.json` 里**显式选择**组内至少一个成员。
- 组内一个都没选时，解析**失败**，诊断列出该组候选；工具**不代选**、**不按书写顺序或目录顺序挑选**、也**不静默改选**另一个成员。
- 被选中的成员仍按其自身清单继续补齐它的必选上游（例如两个 Renderer 各自的 `IDLog`/`IDMath`/`IDWindow`）；未选中的成员不进依赖闭包、不复制资产、不生成链接项。
- 本插件不读取项目配置、不代为决定选用哪个 Renderer。

### 4.2 渲染组派生的开关与宏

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
- 本插件的翻译单元当前**尚不读取**这两个宏（业务实现尚未编写），因此两个 Renderer 的选择当前不影响本插件的二进制内容。

## 5. 链接作用域与消费者义务

- `dependencies` 里的上游**一律 `PRIVATE` 链接**（含依赖组里被启用的成员）：上游只在实现内使用，其 include 路径与形态宏**不向消费者传播**。
- `Common` 经 `IDCommonHeaders` 一律 `PUBLIC` 链接。
- 因此：**公开头使用了 `IDLog`、`IDMath` 或任何其它上游插件的类型时，消费者必须自己依赖该上游插件并包含它的公开头**，不能靠链接本插件获得上游的 include 路径或形态宏。当前公开头不引用任何上游类型（`IDGameWorldCore.hpp` 不含任何头文件，`IDGameWorld.hpp` 只含本插件 Core 头），这条规则约束后续的公开接口与第 3 节示例里的 `IDLog` 调用。

## 6. 与 `IDGameWorldECS` 的关系

- `IDGameWorld` 与 `IDGameWorldECS` **互相独立**：互不依赖、不互相写进对方清单、不互相承载对方职责。
- 两者**允许同时启用**，并各自独立检查同一渲染依赖组（各自的派生选项前缀分别是 `IDGAMEWORLD` 与 `IDGAMEWORLDECS`）。

## 7. 配置项

无。清单 `options` 为空数组，本插件不提供任何可选的编译期功能开关；日志基础配置不可关闭，渲染组派生选项见第 4.2 节。

## 8. 线程与生命周期前提

- **串行调用**：`init()` 与 `shutdown()` 必须由产品侧串行调用，不得并发；`is_initialized()` 是原子读，可在其它线程查询。
- **IDLog 生命周期覆盖**：IDLog 的生命周期必须覆盖本模块的日志使用期。`init()` 先调 `::ID::Log::init()`，再创建本模块日志器；`shutdown()` 只销毁本模块自己的日志器句柄，**不**调用 `::ID::Log::shutdown()`。`::ID::Log::shutdown()` 之后再打本模块的日志属未定义行为（日志器对象已失效），要先重新初始化 IDLog。
- **日志静默丢弃**：日志器未就绪（`init()` 失败或已 `shutdown()`）时，本模块的日志调用**静默丢弃**该条：不改变调用方返回值，也不影响 `last_error()`。这个判空只是兜底，不能替代上面的初始化顺序，也不是失败诊断通道。
- **初始化失败可重试**：`init()` 在日志器未能就绪时返回 `false`，不置已初始化标志，只把失败文本写进 `last_error()`；此时不产生业务日志，也不关闭共享的 IDLog。补齐前置条件后可再次调用 `init()`。
- **清理后可重新初始化**：`shutdown()` 幂等，关闭后可以再次 `init()`；清理必须显式调用，不依赖静态析构。
- **`last_error()` 的线程本地语义**：失败文本缓冲是线程本地的，每个线程各自独立，一个线程的失败文本不会出现在另一个线程上；指针在该线程下次写入或线程退出前有效，最多保留 511 字节，成功不会清空，日志器未就绪时也可读。失败诊断走这个通道，不走日志。
- **日志位置**：本模块当前只在 `init()` 成功路径输出日志（冷路径），没有任何逐帧或逐元素路径。

## 9. 已知限制

1. **业务能力尚未编写**：本插件此刻只有生命周期与日志基础配置，选中它不会给项目带来任何世界相关 API。
2. **渲染组的编译期裁剪尚未实现**：派生宏已由构建层定义，但实现内当前不读取它们，两个 Renderer 的选择当前不影响任何二进制内容。
3. **只有静态形态**：清单 `requirements` 为 `["STATIC_ONLY"]`，项目不能以 shared 形态选择本插件；导出宏的三段式分支虽然保留，但当前交付只有静态库。
4. **消费者要自己依赖上游**：见第 5 节（`PRIVATE` 不传递 include 路径），第 3 节示例里的 `IDLog` 调用尤其如此。
5. **无版本查询接口**：插件版本与接口版本只以 `IDGameWorldCore.hpp` 的宏暴露，没有运行期查询函数。
6. **日志器与日志宏不对外**：本插件的日志器与日志宏是模块私有的，消费者不能通过公开头拿到它们，也不能往 `IDGameWorld` 的日志器写自己的日志。

## 10. 性能

**未测量**。本插件当前只有生命周期与日志基础配置、没有业务实现，日志调用只出现在 `init()` 成功路径；本文档不给数字、不给量级估计，也不做评级。正式读数以 `Benchmark` 的正式报告与其构建身份说明为准。

## 11. 版本与接口版本

- 插件版本 **0.1.0**（`ID_GAMEWORLD_VERSION_MAJOR` = 0、`MINOR` = 1、`PATCH` = 0）：说明这是第几个发布；插件版本与接口版本分开表达。
- 接口版本 **1**（`ID_GAMEWORLD_API_VERSION` = 1）：初值，覆盖 `IDGameWorldCore.hpp` 的版本宏与导出宏，以及聚合入口的四个生命周期入口。
- **破坏性变更**（删除或改签名、改返回值语义、改线程或生命周期前提）必须递增接口版本并在本文件说明迁移；新增业务公开面同样要同步本文件与公开头文档。版本号取自 `include/IDGameWorldCore.hpp`。

## 12. 验证状态

- **构建验证已覆盖的只有一种组合**：MinGW-w64 GCC 16.2.0 + CMake 4.4.4 + `Debug` + `MinGW Makefiles`，在干净构建目录里完成 configure 与 `IDGameWorld` 目标构建，两条命令退出码均为 0，产出静态库 `bin/libIDGameWorld.a`（成员 `IDGameWorld.cpp.obj`、`Log.cpp.obj`）；构建清单在 `ID_ON_DEBUG` 为真时以 `PRIVATE` 定义 `IDGAMEWORLD_DEBUG`；两个渲染组派生选项都取默认 `ON` 时 `ID_GAMEWORLD_ENABLE_IDRENDERERRHI=1`、`ID_GAMEWORLD_ENABLE_IDRENDEREROPENGL=1`。
- **构建成功不代表运行期行为或接口可用**：四个生命周期入口的运行期语义、日志器创建与销毁、`init()` 失败回滚与 `last_error()` 通道**尚未运行验证**，也**尚未由测试覆盖**；没有运行过任何可执行文件。
- **其余组合未验证**：MSVC、`Release`、LTO、其它平台，以及渲染组派生选项为 `OFF` 的组合（含只启用一个 Renderer 的项目情形）都没有构建证据；本插件 `STATIC_ONLY`（见第 9 节），shared 形态不在交付范围内。
- **性能未测量**（见第 10 节）。
- 本插件的构建、正确性与性能证据只来自工程构建验证与 `Benchmark` 的正式报告与归档（`<工程根>\out\verify\`）；本文件不复制其读数，也不写未执行的结论。
