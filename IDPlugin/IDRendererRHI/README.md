# IDRendererRHI

渲染插件的最小空骨架：清单、公开头骨架、空占位翻译单元与本文件。**当前能力为空，公开接口尚未编写**，
消费者暂时没有可调用的接口；本文件只说明这个骨架对消费者可观察的边界与代价。

- 命名空间：`ID::RendererRHI`（当前为空）
- 交付形态：`STATIC`（清单 `requirements` 为 `STATIC_ONLY`，只能以静态库形态被选择）
- 插件版本：`0.1.0`；接口版本：`1`
- 直接依赖：`IDLog`、`IDMath`、`IDWindow`
- 性能：未测量

## 1. 当前能力

无。`include/IDRendererRHI.hpp` 只声明空的 `ID::RendererRHI` 命名空间，不含任何类型、函数、常量或枚举，
因此本插件当前不提供任何渲染能力，**也不提供示例 API**（没有可引用的签名，样例只会杜撰契约）。

## 2. 交付资产

| 文件 | 内容 |
| --- | --- |
| `plugin_config.json` | 作者维护清单：十项冻结字段（依赖、链接形态约束、include 根、Common 头、源目录、vendor、交付单文件与可选项） |
| `include/IDRendererRHICore.hpp` | 版本宏与三段式导出宏；不含任何 `#include`，不承载类型 |
| `include/IDRendererRHI.hpp` | 聚合入口头：只包含 `IDRendererRHICore.hpp` 并声明空的 `ID::RendererRHI`；不做全量伞包含 |
| `src/IDRendererRHI.cpp` | 空占位翻译单元，只包含聚合入口头，不含业务逻辑 |
| `README.md` | 本文件 |

插件目标的可构建性由工程构建清单负责；本插件不以先运行 `ID` 或读取自身清单为构建前提。

## 3. 链接形态

- `requirements` 为 `["STATIC_ONLY"]`：项目只能以 `static` 形态选择本插件；当前不提供 `SHARED` 形态，
  也不支持作为动态库被替换或卸载。
- `IDRendererRHICore.hpp` 仍按三段式预留导出宏：定义 `ID_RENDERERRHI_STATIC` 时 `ID_RENDERERRHI_API` 展开为空，
  定义 `ID_RENDERERRHI_EXPORTS` 时为导出（Windows `dllexport`、GCC/Clang `visibility("default")`），
  其余为导入（Windows `dllimport`）或空。形态宏由本插件的构建目标传递，消费者不要自行定义；当前没有任何构建路径定义 `ID_RENDERERRHI_EXPORTS`。

## 4. 依赖与链接作用域

- 直接（必选）依赖：`IDLog`、`IDMath`、`IDWindow`，见清单 `dependencies`。当前 `options` 为空，
  没有可选开关、没有条件链接，也没有依赖组。
- 上游一律以 `PRIVATE` 链接：上游只在插件实现内部使用，公开头不暴露上游类型，本插件的链接项
  **不向消费者传播上游的 include 路径与形态宏**。
- 当前公开头不包含任何上游头（`IDRendererRHICore.hpp` 无 `#include`，`IDRendererRHI.hpp` 只包含 Core 头），
  所以消费者此刻包含公开头不需要任何上游依赖。
- **后续公开头一旦使用 `IDMath`（或其它上游）的类型，消费者必须自行在项目中依赖该上游并包含它的公开头**，
  不能靠本插件的链接项获得它的 include 路径、形态宏或链接项。
- 清单 `common_headers` 为 `Core/Core.hpp`；按插件的链接作用域口径，`Common` 头经 `IDCommonHeaders` 以 `PUBLIC` 链接，
  消费者会继承 Common 的 include 路径。当前公开头尚未包含它。

## 5. 与其它插件的关系

- 与 `IDRendererOpenGL` **平行、互不依赖**：本插件不依赖 `IDRendererOpenGL`，也不把两个 Renderer 分层成
  "RHI 抽象 + OpenGL 后端"；本插件不承担 OpenGL 后端契约，`IDRendererOpenGL` 也不是本插件的实现方。
  消费者按项目选择使用哪个渲染插件，本插件不静默替代它。
- **不依赖 `IDPhysics`**：清单 `dependencies` 不含 `IDPhysics`，本插件不把物理能力作为上游。
- 窗口与 OpenGL 上下文由 `IDWindow` 负责：本插件消费 `IDWindow`，**不另接 GLFW、不引入 GL loader、不自行创建 OpenGL 上下文**。
- 连带三方依赖：`vendor_dirs` 与 `shared_vendors` 均为空，当前不携带任何三方目录或三方许可单文件。

## 6. 配置项

无。清单 `options` 为空：没有编译选项变量、没有选项宏、没有条件链接。

## 7. 线程与生命周期前提

当前没有可调用接口，因此没有初始化与清理接口、没有可调用的运行期状态，也不参与初始化顺序。
后续接口落地时，线程前提、初始化是否可失败、失败与清理语义由插件方案与公开头声明。

## 8. 版本与接口版本

| 项 | 取值 | 来源 |
| --- | --- | --- |
| 插件版本 | `0.1.0` | `ID_RENDERERRHI_VERSION_MAJOR`=0、`ID_RENDERERRHI_VERSION_MINOR`=1、`ID_RENDERERRHI_VERSION_PATCH`=0 |
| 接口版本 | `1` | `ID_RENDERERRHI_API_VERSION`=1 |

接口版本表达契约兼容性：破坏性变更必须递增接口版本。公开接口尚未编写，接口版本 `1` 只是骨架预留值，
不是已冻结的契约面；首次公开面落地时按实际契约重新核对。

## 9. 最小示例

不提供。当前没有任何已声明的公开类型或函数，无法给出可编译的示例；示例在公开接口落地后按公开头逐字补写。

## 10. 性能

**未测量**。本插件当前没有实现，本文件不给出任何性能数字、估算或评级。后续性能结论只来自 `Benchmark`
的正式报告，并写明配置与构建身份。

## 11. 已知限制

- 能力为空：选中本插件只得到可被发现、可被接入的最小骨架，不存在可调用的渲染能力。
- 公开接口、线程与生命周期前提、配置项、示例与性能证据均尚未提供。
- 只支持静态形态（`STATIC_ONLY`）；动态库形态与跨模块二进制边界不适用于当前交付。
