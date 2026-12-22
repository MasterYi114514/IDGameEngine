# IDGameWorldECS

游戏世界（ECS）运行时插件：提供编译期组件注册域、生命周期入口、模块私有日志器与线程本地错误文本通道。命名空间 `ID::GameWorldECS`，交付形态 `STATIC`，无第三方依赖。

- 插件版本 `0.1.0`（`ID_GAMEWORLDECS_VERSION_MAJOR` = 0、`MINOR` = 1、`PATCH` = 0）；接口版本 `1`（`ID_GAMEWORLDECS_API_VERSION` = 1）
- 组件类型和集合可以在编译期查询；尚无实体存储、世界和系统调度器。
- 直接依赖：`IDLog`、`IDMath`、`IDPhysics`、`IDWindow`、`IDAsset`（必选上游），外加渲染依赖组 `["IDRendererRHI", "IDRendererOpenGL"]`（至少选一）
- 链接形态约束：清单 `requirements` 为 `STATIC_ONLY`，只能以静态库形态被选择
- 构建入口：本目录手写 `CMakeLists.txt` 声明普通库目标 `IDGameWorldECS`（固定 `STATIC`），可直接由 CMake 构建，不以先运行 `ID` 或读取清单为前提；它由 `IDPlugin/CMakeLists.txt` 的 `add_subdirectory` 接入（该文件 10 条 `add_subdirectory` 中排在 `IDGameWorld` 之后）
- 交付内容：`include/`（公开头）、`src/`（实现、私有生命周期头与私有日志器）、`plugin_config.json`、手写 `CMakeLists.txt`（构建清单）与本文件

本文件只写消费者可观察的行为与代价。**本插件性能未测量**，不给任何数字、量级估计或评级。

## 1. 当前状态

| 项 | 现状 |
| --- | --- |
| 公开接口 | `ComponentTag`、`ComponentRegistry`、`ComponentHandle` 及四个生命周期入口 |
| 公开头 | `IDGameWorldECSCore.hpp`、`IDGameWorldECS.hpp`、`IDGameWorldECS/Component/ComponentRegistry.hpp` |
| 实现 | `src/IDGameWorldECS.cpp`（初始化状态、错误文本通道与四个入口）、`src/IDGameWorldECSLifeCycle.hpp`（模块私有生命周期钩子）、`src/Log/Log.hpp` 与 `src/Log/Log.cpp`（模块私有日志器）；业务实现尚未编写 |
| 运行期接口 | 有：四个生命周期入口；`init()` 与 `shutdown()` 必须串行调用（见 §6） |
| 日志 | 模块私有日志器 `IDGameWorldECS_logger`、级别宏 `IDGAMEWORLDECS_LOG_<级别>` 与断言宏 `IDGAMEWORLDECS_LOG_ASSERT`（由 `IDGAMEWORLDECS_DEBUG` 控制）；日志器与日志宏都在 `src/` 下，**不进公开 include** |
| 选项 | 清单 `options` 为空数组；渲染组派生开关见 §3.3，不写进 `options` |
| 三方资产 | 无：没有 `vendor/`、`shared_vendors`、`files`（无三方许可文件），也没有 `private/` 目录或测试域 |

## 2. 接口清单

| 头 | 内容 |
| --- | --- |
| `IDGameWorldECSCore.hpp` | 插件版本宏 `0/1/0`、接口版本宏 `1`、导出宏 `ID_GAMEWORLDECS_API` 三段式（`ID_GAMEWORLDECS_STATIC` / `ID_GAMEWORLDECS_EXPORTS` / 其余）；不含任何 `#include`，不承载类型 |
| `IDGameWorldECS.hpp` | 聚合入口：只包含 `IDGameWorldECSCore.hpp`，在 `namespace ID::GameWorldECS` 下声明四个导出入口；**不做全量伞包含**，后续业务头由需要它们的消费者自行包含 |

| 入口 | 签名 | 语义 |
| --- | --- | --- |
| 初始化 | `ID_GAMEWORLDECS_API bool init()` | 幂等：已初始化时返回 `true`；成功或已初始化返回 `true`，失败返回 `false`，原因见 `last_error()`，可重试。先调用 `::ID::Log::init()`，再创建本模块日志器；日志器未就绪时不置初始化标志、不关闭共享的 IDLog |
| 关闭 | `ID_GAMEWORLDECS_API bool shutdown() noexcept` | 幂等：关闭完成或本就未初始化时返回 `true`。销毁本模块自己的日志器句柄并清空日志器指针；**不**调用 `::ID::Log::shutdown()`（IDLog 的生命周期属于上层）；关闭后可再次 `init()` |
| 查询 | `ID_GAMEWORLDECS_API bool is_initialized() noexcept` | 原子读初始化标志，可在任意线程调用 |
| 错误文本 | `ID_GAMEWORLDECS_API const char* last_error() noexcept` | 本线程最近一次失败文本：初始为空串，最多保留 511 字节，成功调用不清空；指针在本线程下次写入或线程退出前有效；日志器未就绪时也可用 |

导出宏语义：本插件以 `STATIC` 交付，构建清单对目标设置 `ID_GAMEWORLDECS_STATIC`，`ID_GAMEWORLDECS_API` 展开为空；若将来改为 `SHARED`，只需在构建清单里为库自身定义 `ID_GAMEWORLDECS_EXPORTS`，消费者侧无需改代码。形态宏由本插件的构建目标传递，消费者不要自行定义。

日志器指针与日志宏不在公开头内：消费者只能通过上面四个入口观察本模块状态，拿不到日志器、日志器句柄或日志宏。

### 2.1 跨插件追加组件

`ComponentRegistry` 是 `ID::Common::TypeRegistry<ComponentTag>`。引擎、插件和项目始终对同一个域调用 `append<T>()`，直接取得 `ComponentHandle`（64 位 `Common::Handle`）。调用在编译期完成，返回的是普通值，不要求静态变量、初始化、统一类型列表或代码生成。

```cpp
#include "IDGameWorldECS/Component/ComponentRegistry.hpp"

namespace Engine { struct Position; }
namespace Game { struct Health { float current; }; }

void example()
{
    using R = ID::GameWorldECS::ComponentRegistry;
    constexpr auto position = R::append<Engine::Position>();
    constexpr auto health = R::append<Game::Health>();
    using Player = R::Set<position, health>;
    static_assert(std::same_as<R::TypeOf<position>, Engine::Position>);
    static_assert(std::same_as<Player, R::SetOf<Game::Health, Engine::Position>>);
    static_assert(Player::type_count == 2 && Player::has<Game::Health>);

    auto handle = R::append<Game::Health>(); // 普通局部变量也可接收
    (void)Player::contains(handle);
}
```

`R::id<T>` 是 `append<T>()` 的常量简写。`TypeOf` 和 `Set` 接受编译期句柄值，包括临时值和非静态局部常量。反查要求注册表达式在当前翻译单元可见；不能从运行期整数推导 C++ 类型。不同 Tag 的句柄不能混用。

开放域不维护全局计数。`Player::handles`、`Types`、`TypeAt<I>` 按句柄值排序，`With<T...>` / `Without<T...>` 产生新集合。默认 `signature` 是排序后的键数组。只有需要紧凑位图时才用 `using Layout = R::Append<Engine::Position, Game::Health>` 指定本地位顺序；此时 `Layout::Set<health>::signature[0] == 2`。布局不会改变类型句柄。

**跨 DLL**：通过 C 接口传 `std::uint64_t`（`handle.get_id()`），接收方用 `Player::import_id(value)` 验证该集合是否接受，未知值返回无效句柄。不同模块无需注册相同集合或遵循相同顺序。旧的 32 位序号与新句柄不兼容，相关模块须一起重编。

默认键取自编译器给出的模板函数签名，适合相同工具链、签名格式及具有外部链接的同名类型。不保证跨编译器、版本或重命名稳定；不要当作存档 ID。需要固定名称时，在所有模块共享的头里、首次注册前声明：

```cpp
template <>
inline constexpr std::string_view
    ID::Common::type_registry_name<ID::GameWorldECS::ComponentTag, Game::Health> = "game.components.Health.v1";
```

名称必须在域内唯一。64 位 FNV-1a 存在碰撞可能，同一翻译单元中不同类型绑定同一键会编译失败；独立模块之间不能仅靠数字检测碰撞或数据布局差异。

## 3. 依赖

### 3.1 直接依赖（必选上游）

`IDLog`、`IDMath`、`IDPhysics`、`IDWindow`、`IDAsset`

- 选中本插件后，工具自动补齐这五个上游及其各自的必选上游。
- 五个都是必选上游，不能在项目里删减其中任意一个。
- 其中 `IDLog` 是固定的基础能力：日志不作为可选项（清单 `options` 里没有 `ENABLE_LOG` 一类开关），模块日志器是本插件的基础配置。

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
- 派生宏只定义在本插件的翻译单元内（`PRIVATE`），取值显式为 `1`（`ON`）或 `0`（`OFF`），不向消费者传播；**当前没有任何代码读取它们**：渲染业务尚未编写，本插件不按渲染后端裁剪二进制。
- 引擎整树（默认两个都 `ON`）与用户项目（按解析结果取值）的两套构建身份不同，这是预期行为；需要一致读数时按实际解析结果判断。

### 3.4 上游一律 `PRIVATE`

- `dependencies` 中的上游（含已启用的渲染组成员）一律 `PRIVATE` 链接：上游只在本插件的实现内使用，其 include 路径与形态宏**不向消费者传播**。
- `Common` 经 `IDCommonHeaders` 以 `PUBLIC` 链接，交付 `Core/Core.hpp`、`IDHandle.hpp` 和 `TypeRegistry.hpp`；`Common` 不写进任何清单的 `dependencies`。
- 由此得到一条直接后果：**后续公开头一旦使用 `IDMath` 或任何其它上游的类型，消费者必须自行依赖该上游并包含它的公开头**，不能靠本插件的链接项获得上游的 include 路径或形态宏。当前公开头不引用任何上游类型：`IDLog` 只出现在 `src/` 下的私有日志头与生命周期头里。

### 3.5 与 `IDGameWorld` 的关系

`IDGameWorldECS` 与 `IDGameWorld` **互相独立、互不依赖，允许在同一项目中同时启用**：两者各自独立检查同一渲染依赖组（各自都需要项目中至少有一个组成员被选中），不互相写进对方的 `dependencies`，也不由其中一个承载另一个的职责。

## 4. 最小示例

消费者链接目标 `IDGameWorldECS`（`target_link_libraries(<target> PRIVATE IDGameWorldECS)`）后：

```cpp
#include "IDGameWorldECS.hpp"

int main()
{
    if (!ID::GameWorldECS::init())
    {
        // 失败原因走错误文本通道：线程本地，日志器未就绪时也可用
        const char* reason = ID::GameWorldECS::last_error();
        (void)reason;
        return 1;
    }

    const bool ready = ID::GameWorldECS::is_initialized();
    (void)ready;

    ID::GameWorldECS::shutdown();
    return 0;
}
```

- 示例不需要消费者自行初始化或关闭 `IDLog`：`init()` 先调用 `::ID::Log::init()` 再创建本模块日志器，`shutdown()` 只销毁本模块自己的句柄。
- 编译期组件注册见 §2.1。

## 5. 配置项

| 配置 | 取值 | 默认 | 作用 |
| --- | --- | --- | --- |
| 插件清单 `options` | 空数组 | — | 本插件当前没有自有选项 |
| `IDGAMEWORLDECS_ENABLE_IDRENDERERRHI` | `ON` / `OFF` | 插件 `CMakeLists.txt` 为 `ON`；用户项目取解析结果 | 是否启用 `IDRendererRHI` 后端；对应派生宏 `ID_GAMEWORLDECS_ENABLE_IDRENDERERRHI` 取 `1` / `0` |
| `IDGAMEWORLDECS_ENABLE_IDRENDEREROPENGL` | `ON` / `OFF` | 插件 `CMakeLists.txt` 为 `ON`；用户项目取解析结果 | 是否启用 `IDRendererOpenGL` 后端；对应派生宏 `ID_GAMEWORLDECS_ENABLE_IDRENDEREROPENGL` 取 `1` / `0` |
| 宏 `ID_GAMEWORLDECS_STATIC` | 定义 / 不定义 | 由目标 `PUBLIC` 传递 | 静态形态下把 `ID_GAMEWORLDECS_API` 展开为空；消费者不要自行定义 |
| 宏 `ID_GAMEWORLDECS_EXPORTS` | 定义 / 不定义 | 只由构建清单为库自身定义 | 将来的 `SHARED` 形态用；消费者不要自行定义 |
| 宏 `IDGAMEWORLDECS_DEBUG` | 定义 / 不定义 | 由本插件构建清单在 `ID_ON_DEBUG` 为真时 `PRIVATE` 定义 | 控制模块私有断言宏 `IDGAMEWORLDECS_LOG_ASSERT` 的 debug 分支（未定义时该宏展开为空、条件与参数都不求值）；只作用于本插件的翻译单元，消费者不可见 |

两个渲染组开关都属于依赖组派生，不是清单 `options` 条目；不存在第三个开关，也不会合并成一个开关。

本插件不提供日志目标配置入口：终端/文件目标、阈值与路径配置属于 `IDLog`；本插件只创建名为 `IDGameWorldECS` 的日志器并使用其默认配置，不读配置文件与环境变量。

## 6. 线程与生命周期前提

- **`init()` 与 `shutdown()` 必须串行调用**，不得并发：初始化标志是 `std::atomic<bool>`、用于查询，不承担并发保护。
- **幂等与重入**：`init()` 已初始化时直接返回 `true`；`shutdown()` 未初始化时直接返回 `true`；`shutdown()` 之后可以再次 `init()`，会重新创建本模块日志器。
- **失败与重试**：`init()` 失败返回 `false` 且不置初始化标志，可用 `last_error()` 取原因后重试；失败回滚只写错误文本，不调用日志宏，也不调用 `::ID::Log::shutdown()`。
- **IDLog 生命周期必须覆盖本模块日志使用期**：本模块 `init()` 先调用 `::ID::Log::init()`，`shutdown()` 只销毁自己的日志器句柄、**不**调用 `::ID::Log::shutdown()`。上层调用 `::ID::Log::shutdown()` 之后不得再调用本模块任何日志宏，也不得在本模块仍初始化时调用它。
- **日志器未就绪时日志静默丢弃**：`init()` 失败或已 `shutdown()` 后，本模块日志宏（含断言宏）的该条记录被静默丢弃——不改变调用方返回值，也不影响 `last_error()` 错误文本通道。静默丢弃只是兜底，不替代上面的初始化顺序。
- **`last_error()` 线程本地**：每个线程只看到自己写入的最近一次失败文本；初始为空串，最多保留 511 字节（超长截断），成功调用不清空；返回的指针在本线程下次写入或线程退出前有效，调用方不得跨线程保存或释放。失败诊断一律走这条通道，本模块不另立错误码枚举。
- **`is_initialized()`** 是原子读，可在任意线程调用。
- **日志器与日志宏不进公开头**：消费者不能经本插件拿到日志器指针、句柄或日志宏，也不应另立一套与本模块并行的日志配置。

## 7. 已知限制

1. **尚无 ECS 运行时存储**：编译期集合只描述类型，不创建实体或组件实例。
2. **无运行期版本查询**：版本只以编译期宏提供（`IDGameWorldECSCore.hpp`），本插件不提供版本查询函数。
3. **派生开关当前无人读取**：业务代码不读取渲染组派生宏，本插件不按渲染后端裁剪任何二进制；只有后续业务代码真正按派生宏裁剪后，不同开关组合的二进制才会不同。
4. **性能未测量**：没有 `Benchmark` 报告；本文件不给任何性能数字、量级估计或评级。
5. **上游全部 `PRIVATE`**：见 §3.4，消费者拿不到上游的 include 路径与形态宏。
6. **渲染组不自动补齐**：只选本插件而不在 `plugins.json` 里选 Renderer 时解析失败是设计行为，不是缺陷。
7. **运行期日志输出很少**：当前只有两条 `INFO`（日志器创建成功、`init()` 成功），没有业务日志；日志写失败由 `IDLog` 的契约处理，本模块不提供逐条返回值。
8. 注册表有独立 DLL 夹具，尚未覆盖插件生命周期。

## 8. 版本与接口版本

- 插件版本 `0.1.0`：`ID_GAMEWORLDECS_VERSION_MAJOR` = 0、`ID_GAMEWORLDECS_VERSION_MINOR` = 1、`ID_GAMEWORLDECS_VERSION_PATCH` = 0。插件版本说明"第几个发布"。
- 接口版本 `1`：`ID_GAMEWORLDECS_API_VERSION` = 1。接口版本说明契约兼容性；破坏性变更必须递增接口版本，并在本文件写明迁移。
- 清单 `plugin_config.json` 没有版本字段（模型缺口），版本号只在 `IDGameWorldECSCore.hpp` 的宏里，不在清单与构建描述里重复维护。

## 9. 验证状态

- **已构建验证（仅 `MinGW GCC 16.2.0` / `Debug` / 静态形态）**：本插件的基础配置（`include/IDGameWorldECS.hpp`、`src/IDGameWorldECS.cpp`、`src/IDGameWorldECSLifeCycle.hpp`、`src/Log/Log.hpp`、`src/Log/Log.cpp`）已在引擎整树中完成一次真实构建——`MinGW GCC 16.2.0`（x86_64-w64-mingw32）、`CMake 4.4.4`、生成器 `MinGW Makefiles`、`Debug` 配置、全新的构建目录；configure 与目标 `IDGameWorldECS` 的构建退出码均为 0，构建日志中没有编译或链接警告与错误，产出静态库 `bin/libIDGameWorldECS.a`（成员为主实现与 `Log.cpp` 两个对象）。该次构建中 `IDGAMEWORLDECS_DEBUG` 由本插件构建清单在 `ID_ON_DEBUG` 为真时 `PRIVATE` 定义；两个渲染组派生宏在默认两个 `option()` 都为 `ON` 时取 `1`（`ID_GAMEWORLDECS_ENABLE_IDRENDERERRHI=1`、`ID_GAMEWORLDECS_ENABLE_IDRENDEREROPENGL=1`），只出现在本插件的翻译单元，不向其它目标传播。
- **构建成功不代表运行期行为已验证**：上面的证据只覆盖 configure 与编译链接，没有链接可执行文件，也没有运行任何程序。四个生命周期入口（`init()`、`shutdown()`、`is_initialized()`、`last_error()`）的运行期行为、日志器的创建与销毁、错误文本通道、§6 的各项调用前提与断言分支都尚未运行验证，本文件不声称它们已通过。
- **未验证的配置**：MSVC、`Release`、LTO、其它平台，以及渲染组开关的其它组合（只启用其中一个成员、以及 `ID_ON_DEBUG` 为假的构建）都没有构建证据；本插件清单 `requirements` 为 `STATIC_ONLY`，共享形态不在支持范围，其构建与运行期加载 / 符号导出也没有证据。
- **注册表测试**：独立 CMake 工程 `Benchmark/fixtures/type-registry` 的 CTest 覆盖 EXE 与两个 DLL 独立、乱序注册，局部句柄反查、未知键拒绝及跨 64 位的组件签名。它不验证物理、渲染或生命周期，也不提供性能数据。
