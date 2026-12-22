# IDRendererOpenGL

OpenGL 渲染插件。当前只有基础配置（模块日志器与生命周期入口），OpenGL 渲染的业务接口尚未编写。

- 命名空间：`ID::RendererOpenGL`
- 交付形态：固定 `STATIC`（清单 `requirements` 为 `STATIC_ONLY`，只能以静态库形态被选择）
- 直接依赖：`IDLog`、`IDMath`、`IDWindow`
- 上游链接作用域：一律 `PRIVATE`
- 插件版本：`0.1.0`；接口版本：`1`

本文件只写消费者可观察的行为与代价。性能数字一律以 `Benchmark` 的正式报告为准；**本插件当前性能未测量**，本文件不给出任何估算或评级。

## 1. 能力与当前状态

- **已提供基础配置**：四个生命周期入口 `init()`、`shutdown()`、`is_initialized()`、`last_error()`，
  以及一个随 `init()` 创建、随 `shutdown()` 销毁的模块私有日志器（以 `IDRendererOpenGL` 名字向 IDLog 登记，
  创建成功时记一条 `INFO`，`init()` 成功时记一条 `INFO`）。
- **渲染业务能力尚未编写**：没有任何渲染相关的公开类型、常量或函数，当前不能作为渲染实现使用。
  业务公开头与接口由本插件后续补齐，届时本文件同步更新接口清单与示例。
- **日志器不外露**：日志器对象与日志宏是模块私有资产，不进公开 `include/`，消费者无法取得或配置它；
  级别、目标、flush 与终止语义由 `IDLog` 自己的消费者契约规定。

## 2. 公开头

| 头 | 内容 |
| --- | --- |
| `IDRendererOpenGL.hpp` | 聚合入口头：只包含 `IDRendererOpenGLCore.hpp`，声明四个生命周期入口；**不做全量伞包含**，包含它不等于拿到全部能力 |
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

## 3. 接口清单

四个入口都以 `ID_RENDEREROPENGL_API` 导出，全部位于 `ID::RendererOpenGL`：

| 签名 | 语义 |
| --- | --- |
| `bool init()` | 幂等：已初始化时直接返回 `true`；失败返回 `false`，原因见 `last_error()`，可重试。`init()` 与 `shutdown()` 必须串行调用；IDLog 的生命周期必须覆盖本模块的日志使用期 |
| `bool shutdown() noexcept` | 幂等：关闭完成或本就未初始化时返回 `true`。只销毁本模块自己的日志器句柄，**不**调用 `::ID::Log::shutdown()`（IDLog 的生命周期属于上层） |
| `bool is_initialized() noexcept` | 查询初始化标志（原子读） |
| `const char* last_error() noexcept` | 本线程最近一次失败文本：初始为空串，最多保留 511 字节，成功不清空；指针在本线程下次写入或线程退出前有效；日志器未就绪时也可用 |

`init()` 的顺序固定：已初始化快速返回 → `::ID::Log::init()` → 创建本模块日志器 → 其它资源初始化
→ 置初始化标志 → 记 `INFO`。日志器未就绪时不置标志、不产生业务日志，`init()` 返回 `false`
并把错误文本写成 `ID::RendererOpenGL::init: 本模块日志器未就绪，初始化已停止`，可直接重试。

`shutdown()` 的顺序固定：未初始化返回 `true` → 其它资源销毁 → 销毁本模块日志器句柄并把日志器指针置空
→ 清初始化标志 → 返回 `true`。关闭完成后可以再次 `init()`，重新 `init()` 会重新创建日志器。

## 4. 最小示例

```cpp
#include "IDRendererOpenGL.hpp"

int main()
{
    if (!ID::RendererOpenGL::init())
    {
        // 失败诊断走错误文本通道：日志器未就绪时它照常可用
        const char* reason = ID::RendererOpenGL::last_error();
        (void)reason;
        return 1;
    }

    const bool ready = ID::RendererOpenGL::is_initialized();

    if (!ID::RendererOpenGL::shutdown())
    {
        return 1;
    }

    return ready ? 0 : 1;
}
```

示例的签名与 `include/IDRendererOpenGL.hpp` 逐字一致。`::ID::Log::init()` / `::ID::Log::shutdown()`
的时机由产品侧按 `IDLog` 的契约安排：`init()` 内部的 `::ID::Log::init()` 只是幂等的前置动作，
本插件不接管 IDLog 的生命周期，也不调用 `::ID::Log::shutdown()`。

## 5. 依赖与边界

- **直接依赖**：`IDLog`、`IDMath`、`IDWindow`，三者均为必选上游（写在 `plugin_config.json` 的 `dependencies` 里），
  选中本插件时由工具自动补齐这三个上游。
- **上游一律 `PRIVATE` 链接**：上游只在插件自身实现内使用，其 include 路径与形态宏不向消费者传播。
  由此得到的直接后果：**若后续公开头使用了 `IDMath` 的类型，消费者必须自行依赖 `IDMath` 并包含它的公开头**，
  不能靠本插件的链接项获得 `IDMath` 的 include 路径或形态宏。当前公开头没有使用任何上游类型。
- **与 `IDRendererRHI` 平行且互不依赖**：两者依赖集合相同，任一都不依赖另一方；本插件不是 `IDRendererRHI` 的后端实现，
  也不被它调用，两者之间不存在"抽象层 + 后端"的分层关系。使用时必须明确自己用的是哪一个实现，不做静默替换。
- **不依赖 `IDPhysics`**（也不依赖任何几何上游插件）。
- **窗口与 OpenGL 上下文由 `IDWindow` 负责**：本插件消费 `IDWindow` 提供的窗口与上下文，**不另接 GLFW**，
  也不自行创建窗口或 OpenGL 上下文；不提供绕过 `IDWindow` 的自建上下文路径。
- `Common` 经 `IDCommonHeaders` 以 `PUBLIC` 链接，公开头需要的复用头取自 `IDPlugin/Common`（本插件清单声明 `Core/Core.hpp`）。

## 6. 配置项

当前没有可选项：`plugin_config.json` 的 `options` 为空数组；`vendor_dirs` 与 `shared_vendors` 也为空，
本插件未携带任何三方依赖目录，也没有需要随交付留存的单文件（`files` 为空）。
日志器没有消费者可配置的字段：它的级别与目标配置归产品侧的 `IDLog` 使用方式，不由本插件提供开关或配置文件。

## 7. 线程与生命周期前提

- **串行调用**：`init()` 与 `shutdown()` 必须由调用方串行执行，不得彼此并发调用。
- **IDLog 生命周期覆盖**：IDLog 的生命周期必须覆盖本模块的日志使用期。本模块日志器只在一次 `init()` 到
  `shutdown()` 之间有效；`::ID::Log::shutdown()` 之后不得再让本模块打日志——日志器已失效，判空挡不住，属未定义行为。
  `shutdown()` 不调用 `::ID::Log::shutdown()`，IDLog 的关闭时机与释放顺序由产品决定。
- **日志静默丢弃**：日志器未就绪（`init()` 失败或已 `shutdown()`）时，本模块产生的每条日志都被静默丢弃，
  既不改变调用方返回值，也不影响 `last_error()`。静默丢弃只是兜底，不能替代上一条的生命周期前提，
  也不构成失败诊断通道。
- **失败诊断通道**：`last_error()` 返回线程本地文本，每个线程各持一份，读到的是调用线程自己的最近一次失败；
  初始为空串、最多保留 511 字节、成功不清空，指针在本线程下次写入或线程退出前有效。它只做定长字节拷贝，
  不格式化、不取日志器，因此日志器未就绪时同样可用。诊断信息（对象、期望、实际）写在这里，不编码进返回值。
- **状态查询**：`is_initialized()` 做原子读，可在其它线程观察；`init()` / `shutdown()` 改写状态期间读者可能看到旧值，
  它不构成线程同步手段。
- **不依赖静态析构**：清理必须由 `shutdown()` 显式执行；进程退出前的释放顺序由产品决定，不由本插件假定。

## 8. 已知限制

1. **渲染能力尚未编写**：没有任何渲染业务接口（见第 1 节），当前不能作为渲染实现使用。
2. **只能静态**：清单 `requirements` 为 `STATIC_ONLY`，只能以 `static` 形态被选择；导出宏虽按三段式预留，
   但本插件当前不以 `SHARED` 形态交付。
3. **日志依赖 IDLog 先就绪**：日志器由 `init()` 经 IDLog 创建，创建失败时 `init()` 返回 `false` 并只留错误文本；
   本插件不重试、不回退到其它日志后端。
4. **依赖 `IDWindow` 提供上下文**：没有 `IDWindow` 就没有窗口与 OpenGL 上下文，本插件不提供替代路径。
5. **性能未测量**：本文件不给任何吞吐、延迟数字或评级。

## 9. 版本与接口版本

- 插件版本：`0.1.0`（`ID_RENDEREROPENGL_VERSION_MAJOR` = 0、`ID_RENDEREROPENGL_VERSION_MINOR` = 1、`ID_RENDEREROPENGL_VERSION_PATCH` = 0）。
- 接口版本：`1`（`ID_RENDEREROPENGL_API_VERSION` = 1）。接口版本表达契约兼容性：破坏性变更必须递增接口版本，
  并在本文件写明迁移方式。
- 接口版本 `1` 覆盖当前公开面：版本宏、导出宏与四个生命周期入口。渲染业务公开面落地时按契约递增接口版本。

## 10. 验证状态

- **构建清单就在本目录**：`CMakeLists.txt` 声明静态库目标 `IDRendererOpenGL`（`STATIC`），对外 `PUBLIC` 定义 `ID_RENDEREROPENGL_STATIC`
  并 `PUBLIC` 链接 `IDCommonHeaders`，`PRIVATE` 链接 `IDLog`、`IDMath`、`IDWindow`；归档输出目录为 `${CMAKE_SOURCE_DIR}/bin`，
  目标属性设 `CXX_EXTENSIONS OFF`。
- **已构建验证，仅覆盖一种配置**：MinGW GCC 16.2.0（`x86_64-w64-mingw32`）/ CMake 4.4.4 / `MinGW Makefiles` / `Debug` 下，
  configure 与 `IDRendererOpenGL` 目标构建的退出码都是 0，产物是静态库 `bin/libIDRendererOpenGL.a`
  （成员 `IDRendererOpenGL.cpp.obj` 与 `Log.cpp.obj`）。该次构建中 `IDRENDEREROPENGL_DEBUG` 由 `ID_ON_DEBUG` 在
  `PRIVATE` 作用域定义，不向其它目标传播。
- **构建成功不代表运行可用**：上述证据只说明当前源码在该配置下能编译并归档。四个生命周期入口与模块日志器的
  运行期行为**尚未运行验证**（本插件没有任何已运行的 exe 证据），接口可用性未经运行期确认。
- **未验证的组合**：`MSVC`、`Release`、LTO 以及 Linux 等其它工具链与平台都没有本插件的构建证据；
  本插件清单为 `STATIC_ONLY`，不涉及 `SHARED` 形态的验证。
- **无测试与性能证据**：本插件没有 `Benchmark` 正确性用例，性能未测量；清单字段与资产完整性以本插件根目录的文件为准。
