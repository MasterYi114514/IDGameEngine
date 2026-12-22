# IDRendererRHI

渲染（RHI）插件：当前交付的是**带日志与生命周期入口的基础配置骨架**，公开面只有四个生命周期与诊断入口。
**RHI 渲染业务接口尚未编写**，由插件作者后续补齐；本文件只写这个公开面对消费者可观察的行为与代价。

- 命名空间：`ID::RendererRHI`
- 交付形态：`STATIC`（清单 `requirements` 为 `STATIC_ONLY`，只能以静态库形态被选择）
- 插件版本：`0.1.0`；接口版本：`1`
- 直接（必选）依赖：`IDLog`、`IDMath`、`IDWindow`
- 性能：**未测量**

## 1. 能力概述

- **已落地的公开面只有基础配置的四个入口**：`init()`、`shutdown()`、`is_initialized()`、`last_error()`。
  它们管理本模块自己的初始化状态与日志器句柄，并为失败诊断提供线程本地的错误文本通道（第 2、8、9 节）。
- **没有渲染业务能力**：`namespace ID::RendererRHI` 此刻不含任何渲染类型、设备句柄或绘图接口；
  RHI 渲染业务公开头尚未编写，落地时同步本文件的接口清单与示例。
- **只做本插件自己的事**：窗口创建与 OpenGL 上下文由 `IDWindow` 负责，本插件不另接窗口库、不自行创建上下文（第 6 节）。
- **日志是固定基础能力**：`IDLog` 是硬依赖（不做成可选开关）。本模块的日志器与日志宏是私有内容，
  不进公开 include，消费者既拿不到它们，也不应为它们编写依赖。
- 本插件当前不携带任何第三方依赖，也不提供任何可选的编译期开关（第 5、7 节）。

## 2. 接口清单

签名逐字取自 `include/IDRendererRHI.hpp`（`namespace ID::RendererRHI`）。

```cpp
ID_RENDERERRHI_API bool init();
ID_RENDERERRHI_API bool shutdown() noexcept;
ID_RENDERERRHI_API bool is_initialized() noexcept;
ID_RENDERERRHI_API const char* last_error() noexcept;
```

| 入口 | 语义 | 失败/违约行为 | 线程 |
| --- | --- | --- | --- |
| `init` | 幂等：已初始化时直接返回 `true`。未初始化时先建立日志：`ID::Log::init()` → 创建本模块自己的日志器（名为 `IDRendererRHI`），成功置初始化标志并返回 `true` | 本模块日志器未就绪时返回 `false`：不置初始化标志、不执行后续初始化、不产生日志；原因见 `last_error()`，**可重试** | 与 `shutdown()` 串行调用 |
| `shutdown` | 幂等：销毁本模块自己的日志器句柄并清初始化标志，返回 `true`；**不调用** `::ID::Log::shutdown()`（IDLog 的生命周期属于上层）。返回后可再次 `init()` | 未初始化时为无操作，同样返回 `true` | 与 `init()` 串行调用 |
| `is_initialized` | 原子读初始化标志 | 无 | 任意线程（只观察，不授予生命周期持有权） |
| `last_error` | 本线程最近一次失败文本，非 `nullptr`；初始为空串，最多保留 511 字节（超长文本被截断），成功不清空 | 无 | 任意线程（按线程各自一份） |

除这四个入口外没有其它公开声明。`include/IDRendererRHICore.hpp` 只放版本宏与三段式导出宏，
不含任何 `#include`、不承载类型，公开头需要导出宏时各自包含它。

## 3. 最小示例

示例只使用公开头，签名与上面逐字一致；形态宏由本插件的构建目标传递，消费者不要自行定义。

```cpp
#include "IDRendererRHI.hpp"

#include <cstdio>

int main()
{
    if (!ID::RendererRHI::init())
    {
        // 失败原因文本不依赖日志器，本模块日志器未就绪时也可读
        std::fputs(ID::RendererRHI::last_error(), stderr);
        return 1;
    }

    if (!ID::RendererRHI::is_initialized())
    {
        ID::RendererRHI::shutdown();
        return 1;
    }

    ID::RendererRHI::shutdown();
    return 0;
}
```

示例只做初始化与关闭：本插件当前没有可调用的渲染接口，渲染调用要等业务公开头落地。

## 4. 交付资产

| 文件 | 内容 |
| --- | --- |
| `plugin_config.json` | 作者维护清单：十项冻结字段（依赖、链接形态约束、include 根、Common 头、源目录、vendor、交付单文件与可选项） |
| `include/IDRendererRHICore.hpp` | 版本宏与三段式导出宏；不含任何 `#include`，不承载类型 |
| `include/IDRendererRHI.hpp` | 聚合入口头：只包含 `IDRendererRHICore.hpp`，声明四个生命周期与诊断入口；不做全量伞包含 |
| `src/IDRendererRHI.cpp` | 四个公开入口的实现、错误文本通道与日志器失败回滚 |
| `src/IDRendererRHILifeCycle.hpp` | 模块私有生命周期钩子头，不进公开 include；只被 `src/IDRendererRHI.cpp` 与 `src/Log/Log.cpp` 包含 |
| `src/Log/Log.hpp`、`src/Log/Log.cpp` | 模块私有日志封装与模块日志器的创建/销毁实现，不进公开 include |
| `README.md` | 本文件 |

插件目标的可构建性由工程构建清单负责；本插件不以先运行 `ID` 或读取自身清单为构建前提。

## 5. 链接形态与依赖

- **只支持静态形态**：`requirements` 为 `["STATIC_ONLY"]`，项目只能以 `static` 形态选择本插件；
  当前不提供 `SHARED` 形态，也不支持作为动态库被替换或卸载。
- **导出宏按三段式预留**：定义 `ID_RENDERERRHI_STATIC` 时 `ID_RENDERERRHI_API` 展开为空，定义
  `ID_RENDERERRHI_EXPORTS` 时为导出（Windows `dllexport`、GCC/Clang `visibility("default")`），
  其余为导入（Windows `dllimport`）或空。形态宏由本插件的构建目标传递，消费者不要自行定义；
  当前没有任何构建路径定义 `ID_RENDERERRHI_EXPORTS`。
- **直接（必选）依赖**：`IDLog`、`IDMath`、`IDWindow`，见清单 `dependencies`；`IDLog` 是硬依赖，
  不做成 `ENABLE_LOG` 一类可选项。清单 `options` 为空，没有可选开关、没有条件链接、没有依赖组。
- **上游一律以 `PRIVATE` 链接**：上游只在插件实现内部使用，公开头不暴露上游类型，本插件的链接项
  **不向消费者传播上游的 include 路径与形态宏**。
- 当前公开头不包含任何上游头（`IDRendererRHICore.hpp` 无 `#include`，`IDRendererRHI.hpp` 只包含 Core 头），
  所以消费者此刻包含公开头不需要任何上游依赖，也不需要 `IDLog` 的 include 路径。
- **后续公开头一旦使用 `IDMath`（或其它上游）的类型，消费者必须自行在项目中依赖该上游并包含它的公开头**，
  不能靠本插件的链接项获得它的 include 路径、形态宏或链接项。
- 清单 `common_headers` 为 `Core/Core.hpp`；`Common` 头经 `IDCommonHeaders` 以 `PUBLIC` 链接，
  消费者会继承 Common 的 include 路径。当前公开头尚未包含它。
- 运行期依赖 `IDLog` 自身的交付形态与加载要求，由 `IDLog` 的消费者文档给出，本文件不复述。

## 6. 与其它插件的关系

- 与 `IDRendererOpenGL` **平行、互不依赖**：本插件不依赖 `IDRendererOpenGL`，也不把两个 Renderer 分层成
  "RHI 抽象 + OpenGL 后端"；本插件不承担 OpenGL 后端契约，`IDRendererOpenGL` 也不是本插件的实现方。
  消费者按项目选择使用哪个渲染插件，本插件不静默替代它。
- **不依赖 `IDPhysics`**：清单 `dependencies` 不含 `IDPhysics`，本插件不把物理能力作为上游。
- 窗口与 OpenGL 上下文由 `IDWindow` 负责：本插件消费 `IDWindow`，**不另接 GLFW、不引入 GL loader、不自行创建 OpenGL 上下文**。
- 连带三方依赖：`vendor_dirs` 与 `shared_vendors` 均为空，当前不携带任何三方目录或三方许可单文件。

## 7. 配置项

无。清单 `options` 为空：没有编译选项变量、没有选项宏、没有条件链接。本插件不读配置文件与环境变量。

## 8. 线程与生命周期前提

- **`init()` 与 `shutdown()` 必须串行调用**，不得并发，也不得与另一个线程上的 `init()` / `shutdown()` 交叠；
  违反该前提属调用方违约，本插件不做互斥保护。`is_initialized()` 与 `last_error()` 可在任意线程调用。
- **IDLog 的生命周期必须覆盖本模块的整个使用期**（从 `init()` 到 `shutdown()` 返回）：`init()` 会调用
  `ID::Log::init()`（幂等），本模块只创建与销毁**自己**的日志器句柄（名为 `IDRendererRHI`）；
  `shutdown()` **不调用** `::ID::Log::shutdown()`——是否关闭、何时关闭 IDLog 属于上层（产品侧或工具）的决策，
  因为它可能被其它插件共用。本模块已初始化期间由上层调用 `::ID::Log::shutdown()` 会使本模块句柄与缓存的
  日志器指针同时失效，之后再调用本插件的 `init()` / `shutdown()` 属未定义行为：需要重新使用时，先按 IDLog 契约
  重新 `init()` 日志插件，再调用本插件的 `init()`。`is_initialized()` 与 `last_error()` 不取日志器，不受该限制。
- **日志器未就绪时该条日志被静默丢弃**：`init()` 失败或已 `shutdown()` 时本模块不产生日志，
  这既**不改变任何返回值**，也**不影响 `last_error()` 错误文本通道**；它不是生命周期保证，不能替代本节开头的调用顺序。
- **`last_error()` 按线程各自一份**：写入只做定长字节拷贝（不格式化、不取日志器），因此本模块日志器未创建、
  已销毁或 IDLog 未初始化时该通道照常可用。缓冲定长 512 字节，超长文本截断到 511 字节，
  调用方不应假定拿到完整原文；成功路径不清空该文本，空串只表示"本线程还没有收到过失败"。
  返回的指针在本线程下次写入或线程退出前有效，不得跨线程保存。
- 初始化与关闭顺序固定：`init()` 为"已初始化快速返回 → `ID::Log::init()` → 本模块日志器 → 其它资源 → 置标志 → 成功 INFO"；
  任一步失败只写 `last_error()` 并返回 `false`（此时不调用日志宏、不关闭共享的 IDLog），可重试。
  `shutdown()` 为"未初始化返回 → 其它资源 → 销毁本模块日志器句柄 → 清标志 → 返回 `true`"。

## 9. 失败与诊断

- **没有错误码**：返回值只表达成败；本插件的失败诊断只有两条通道——本模块日志与 `last_error()` 文本。
- `last_error()` 是失败诊断的可靠通道：它不依赖日志器，日志器未就绪时照常可读（第 8 节）。
- 本模块日志只用于模块自身的生命周期与诊断，不进公开头、不向消费者提供日志入口；其输出目标与级别配置由
  IDLog 的消费者配置决定，本插件不设置任何目标或级别。
- 热路径不打日志；诊断只落在失败冷路径。本插件当前没有业务热路径，也没有实测的日志成本数据（第 11 节）。

## 10. 版本与接口版本

| 项 | 取值 | 来源 |
| --- | --- | --- |
| 插件版本 | `0.1.0` | `ID_RENDERERRHI_VERSION_MAJOR`=0、`ID_RENDERERRHI_VERSION_MINOR`=1、`ID_RENDERERRHI_VERSION_PATCH`=0 |
| 接口版本 | `1` | `ID_RENDERERRHI_API_VERSION`=1 |

两个版本分开表达：插件版本说明"第几个发布"，接口版本说明契约兼容性；破坏性契约变更必须递增接口版本并在本文件说明迁移。
当前公开面只有基础配置的四个入口；RHI 渲染业务接口尚未编写，接口版本 `1` 仍只是骨架预留值，不是已冻结的业务契约面，
业务接口落地时按实际契约重新核对。

## 11. 性能与验证状态

- **性能未测量**：本插件当前只有生命周期入口与日志器，没有 `Benchmark` 正式报告，本文件不给出任何性能数字、
  估算或评级。后续性能结论只来自 `Benchmark` 的正式报告，并写明配置与构建身份。
- **构建验证只覆盖一种配置**：CMake 4.4.4 + GCC 16.2.0（x86_64-w64-mingw32）、生成器 `MinGW Makefiles`、
  `CMAKE_BUILD_TYPE=Debug`、`ID_ON_DEBUG=ON` 的全新构建目录下，本插件目标的 configure 与构建退出码均为 0，
  产物为静态库 `bin/libIDRendererRHI.a`（成员 `IDRendererRHI.cpp.obj`、`Log.cpp.obj`）；目标编译定义为
  `IDRENDERERRHI_DEBUG`（由 `ID_ON_DEBUG` 以 `PRIVATE` 定义）、`ID_RENDERERRHI_STATIC`，以及上游形态宏
  `ID_MATH_STATIC`、`ID_WINDOW_STATIC`。**构建成功只说明该配置下源码可编译、可链接，不代表运行期行为或接口可用**。
- **运行期行为未验证**：四个入口的运行时语义（幂等、失败回滚、错误文本保留、日志静默丢弃）尚未执行任何可执行程序，
  也没有正式测试报告；本文件不声称任何运行结论。
- **其余配置未验证**：MSVC、`Release`、LTO 与其它平台都没有构建或运行证据；本插件是 `STATIC_ONLY`，
  不涉及 `SHARED` 形态。

## 12. 已知限制

- **RHI 渲染业务接口与能力未编写**：选中本插件只得到可被发现、可接入的、带日志与生命周期入口的基础配置骨架，
  不存在任何渲染 API、渲染类型或设备/上下文管理能力。
- **只支持静态形态**（`STATIC_ONLY`）：动态库形态与跨模块二进制边界不适用于当前交付。
- **消费者得不到日志入口**：本模块的日志器与日志宏是私有内容，需要日志的消费者应自行依赖 `IDLog`。
- **`init()` / `shutdown()` 无并发保护**：必须由调用方串行化；并发调用属调用方违约。
- **`last_error()` 文本会被截断**：超过 511 字节的诊断被截到 511 字节，且成功不清空，调用方不能据其非空断定"当前调用失败"。
