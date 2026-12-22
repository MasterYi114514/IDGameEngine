# IDRendererOpenGL

OpenGL 渲染插件（当前为空骨架）。

- 命名空间：`ID::RendererOpenGL`
- 交付形态：固定 `STATIC`（清单 `requirements` 为 `STATIC_ONLY`，只能以静态库形态被选择）
- 直接依赖：`IDLog`、`IDMath`、`IDWindow`
- 上游链接作用域：一律 `PRIVATE`
- 插件版本：`0.1.0`；接口版本：`1`

本文件只写消费者可观察的行为与代价。性能数字一律以 `Benchmark` 的正式报告为准；**本插件当前性能未测量**，本文件不给出任何估算或评级。

## 1. 当前状态

- **能力为空，公开接口尚未编写**：本插件目前只有可被工具发现、可被构建系统接入的最小空骨架。
  `include/IDRendererOpenGL.hpp` 只包含本插件的 Core 头并声明空的 `namespace ID::RendererOpenGL`，
  命名空间内没有任何类型、常量或函数声明；渲染接口由插件作者后续补齐。
- **不提供示例 API**：当前没有任何可调用的公开接口，因此本文件不给最小示例，也不杜撰签名。
  公开接口落地后，本文件同步更新接口清单与可编译示例。

## 2. 公开头

| 头 | 内容 |
| --- | --- |
| `IDRendererOpenGL.hpp` | 聚合入口头：只包含 `IDRendererOpenGLCore.hpp` 并声明空的 `ID::RendererOpenGL` 命名空间；**不做全量伞包含**，包含它不等于拿到全部能力 |
| `IDRendererOpenGLCore.hpp` | 版本宏与三段式导出宏；不含任何 `#include`，不承载类型 |

来自 `IDRendererOpenGLCore.hpp` 的编译期常量与宏：

| 宏 | 取值 / 语义 |
| --- | --- |
| `ID_RENDEREROPENGL_VERSION_MAJOR` | `0` |
| `ID_RENDEREROPENGL_VERSION_MINOR` | `1` |
| `ID_RENDEREROPENGL_VERSION_PATCH` | `0` |
| `ID_RENDEREROPENGL_API_VERSION` | `1` |
| `ID_RENDEREROPENGL_API` | 三段式导出宏：定义了 `ID_RENDEREROPENGL_STATIC` 时为空；未定义且由库自身定义 `ID_RENDEREROPENGL_EXPORTS` 时为导出（Windows `__declspec(dllexport)`，GCC/Clang `visibility("default")`）；其余为导入（Windows `__declspec(dllimport)`）或空 |

形态宏由插件目标向消费者传递；消费者不要自行定义 `ID_RENDEREROPENGL_STATIC` 或 `ID_RENDEREROPENGL_EXPORTS`。

## 3. 依赖与边界

- **直接依赖**：`IDLog`、`IDMath`、`IDWindow`，三者均为必选上游（写在 `plugin_config.json` 的 `dependencies` 里），
  选中本插件时由工具自动补齐这三个上游。
- **上游一律 `PRIVATE` 链接**：上游只在插件自身实现内使用，其 include 路径与形态宏不向消费者传播。
  由此得到的直接后果：**若后续公开头使用了 `IDMath` 的类型，消费者必须自行依赖 `IDMath` 并包含它的公开头**，
  不能靠本插件的链接项获得 `IDMath` 的 include 路径或形态宏。
- **与 `IDRendererRHI` 平行且互不依赖**：两者依赖集合相同，任一都不依赖另一方；本插件不是 `IDRendererRHI` 的后端实现，
  也不被它调用，两者之间不存在"抽象层 + 后端"的分层关系。使用时必须明确自己用的是哪一个实现，不做静默替换。
- **不依赖 `IDPhysics`**（也不依赖任何几何上游插件）。
- **窗口与 OpenGL 上下文由 `IDWindow` 负责**：本插件消费 `IDWindow` 提供的窗口与上下文，**不另接 GLFW**，
  也不自行创建窗口或 OpenGL 上下文；不提供绕过 `IDWindow` 的自建上下文路径。
- `Common` 经 `IDCommonHeaders` 以 `PUBLIC` 链接，公开头需要的复用头取自 `IDPlugin/Common`（本插件清单声明 `Core/Core.hpp`）。

## 4. 配置项

当前没有可选项：`plugin_config.json` 的 `options` 为空数组；`vendor_dirs` 与 `shared_vendors` 也为空，
本插件未携带任何三方依赖目录，也没有需要随交付留存的单文件（`files` 为空）。

## 5. 线程与生命周期前提

当前没有可调用的公开接口，因此本插件暂不声明线程前提、初始化或清理阶段，也不提供版本查询或错误查询函数。
这些契约随公开接口一并冻结，届时在本节写明。

## 6. 已知限制

1. **能力为空**：公开接口尚未编写（见第 1 节），当前不能作为渲染实现使用。
2. **只能静态**：清单 `requirements` 为 `STATIC_ONLY`，只能以 `static` 形态被选择；导出宏虽按三段式预留，
   但本插件当前不以 `SHARED` 形态交付。
3. **依赖 `IDWindow` 提供上下文**：没有 `IDWindow` 就没有窗口与 OpenGL 上下文，本插件不提供替代路径。
4. **性能未测量**：本文件不给任何吞吐、延迟数字或评级。

## 7. 版本与接口版本

- 插件版本：`0.1.0`（`ID_RENDEREROPENGL_VERSION_MAJOR` = 0、`ID_RENDEREROPENGL_VERSION_MINOR` = 1、`ID_RENDEREROPENGL_VERSION_PATCH` = 0）。
- 接口版本：`1`（`ID_RENDEREROPENGL_API_VERSION` = 1）。接口版本表达契约兼容性：破坏性变更必须递增接口版本，
  并在本文件写明迁移方式。
- 当前公开面只有版本宏与导出宏；任何公开类型或函数声明尚未存在，因此接口版本 `1` 是空契约的起点。

## 8. 验证状态

- **构建清单就在本目录**：`CMakeLists.txt` 声明静态库目标 `IDRendererOpenGL`（`STATIC`），对外 `PUBLIC` 定义 `ID_RENDEREROPENGL_STATIC`
  并 `PUBLIC` 链接 `IDCommonHeaders`，`PRIVATE` 链接 `IDLog`、`IDMath`、`IDWindow`；归档输出目录为 `${CMAKE_SOURCE_DIR}/bin`，
  目标属性设 `CXX_EXTENSIONS OFF`。
- **现有构建证据**：本机 MinGW GCC 16.2.0（CMake 4.4.4，`MinGW Makefiles` 生成器，`Debug`）已真实构建该目标，
  产物为 `${CMAKE_SOURCE_DIR}/bin/libIDRendererOpenGL.a`（归档内只有一个空占位目标文件）。
- **构建成功不等于接口可用**：空骨架能被编译与归档，不代表存在可调用接口；公开面仍只有版本宏与导出宏。
- **未验证的组合**：MSVC、`Release`、LTO 以及 Linux 等其它工具链与平台当前都没有构建证据。
- **无测试与性能证据**：本插件没有 `Benchmark` 正确性用例，性能未测量；清单字段与资产完整性以本插件根目录的文件为准。
