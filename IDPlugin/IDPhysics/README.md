# IDPhysics

`IDPhysics.hpp` 提供插件生命周期及三维刚体 API。`ID::Physics::RigidBody` 下的管理器独立于
ECS 和日志初始化，负责刚体身份、属性、自由运动、力与冲量、休眠及批量访问。

**当前只交付独立刚体积分器，没有物理世界。** `step` 不做碰撞响应：碰撞体、过滤和材质是供上层
使用的数据；宽相、窄相、接触/关节求解、连续碰撞检测和物理岛管理不属于此刚体积分器，没有外部
求解时刚体会相互穿过。世界、碰撞检测与求解、连续碰撞检测、查询、事件、烘焙、分区流送、保存
加载、回滚以及角色、布娃娃、物理动画与轮式车辆均未实现，公开头里没有对应的类型或入口；不要
按目标设计调用不存在的接口。

## 最小示例

```cpp
#include "IDPhysics.hpp"

int main()
{
    namespace rb = ID::Physics::RigidBody;
    rb::RigidBodyManager bodies;
    bodies.reserve(0, 0, 1024); // 静态、运动学、动态
    rb::DynamicBodyDesc desc;
    desc.user_data = 42; // 例如 ECS 实体 ID
    desc.mass = rb::MassProperties::sphere(2.0f, 1.0f);
    const auto handle = bodies.create_rigid_body(desc);
    auto body = bodies.get_rigid_body(handle);
    if (!body.apply_impulse(rb::Vec3{2, 0, 0})) return 1;
    if (!bodies.step(1.0f / 60)) return 1;
    const auto pose = body.get_pose();
    return pose.position.x() > 0 && bodies.destroy_rigid_body(handle) ? 0 : 1;
}
```

## 数据与生命周期

- 每个世界持有一个不可复制、不可移动的 `RigidBodyManager`。`RigidBody` 只借用管理器，按值
  返回、可跨重排保存，不能超过管理器寿命。`contains` / `is_alive` 检查存活性；句柄
  `is_valid()` 仅排除无效哨兵。失效代理的写操作返回 false，类型为 Count，值查询返回默认值。
- 接口版本 2（插件 0.1.0）：`RigidBodyHandle` 从 32 位改为 64 位，所有消费者须重编译。
  低 24 位槽号，每个世界最多 2²⁴ 个存活刚体；高 40 位代号在同一份已加载的库内按块发放。
  销毁、`clear()` 或切换管理器后旧句柄不会命中新刚体。不得把原始 ID 当 dense 下标、
  序列化到存档或跨 DLL 重载使用。代号或槽位耗尽时创建返回无效句柄。
- `reserve` 预留容量，创建摊销 O(1)，按句柄访问与销毁 O(1)。三类刚体独立紧凑存储，
  动态池的活跃前缀外只放休眠体。删除以尾行补洞；`reset_rigid_body` 用完整描述符切换
  类型或重置状态，保留原句柄。非法参数不提交，分配失败抛异常；扩容可能令旧视图失效。
- `StaticBodyDesc` 只接受显式位姿；`KinematicBodyDesc` 按指定速度运动；
  `DynamicBodyDesc` 响应力和重力。初始休眠要求允许休眠且初速度为零。
  `set_pose` 和 `set_kinematic_poses` 是传送，保留速度。`move_kinematic` 计算下一步所需
  速度，到达后若需停下应显式清零。批写输入不能与目标位姿数组重叠。
- 每个刚体一个局部 `Collider`，可切换球、盒、胶囊、凸包、三角网格和高度场。
  `span` 不拥有几何资源。创建和替换只检查常数时间可验证的参数；调用方负责顶点、索引范围、
  拓扑、采样值和底层存储寿命。变更几何不自动修改质量分布。

## 模拟与并行接入

世界空间以米、千克、秒和弧度计。位姿原点是质心，局部坐标轴为惯性主轴。动态体提供正质量和
三个正主惯量；实心球及轴对齐实心盒可用 `MassProperties` 工厂，其他质量分布由调用方提供。
位姿写入会单位化旋转，力和冲量的作用点用世界坐标。冲量立即改变速度，累积力和力矩只消费一次。
使用固定正步长，选取使单精度中间结果可表示的量级；高速旋转或极端惯量比应细分步长。

`step` 等价于以下三个阶段，常规帧内不分配、不查句柄、不写日志：

1. `integrate_velocities(dt, gravity)`：对清醒动态体施加重力、力和力矩，使用隐式线性阻尼
   `1 / (1 + damping * dt)`，清空累积器。可在此阶段后用 `solver_view()` 读取位姿、逆质量和
   逆惯量并原地修正速度，写入方负责有限性。
2. `integrate_poses(dt)`：半隐式欧拉平移、四元数指数映射旋转；非球对称刚体用中点姿态估计角速度，
   从世界角动量还原新姿态下的角速度。
3. `update_sleep(dt, settings)`：两种速度连续低于阈值达指定时长后休眠，清空速度和力。
   非零外力/冲量、修改位姿或运动参数会唤醒。改变世界重力或外部接触关系时由上层唤醒受影响对象。
   有约束岛的世界可以不用该自动阶段，改由外部统一调用 `sleep` / `wake_up`。

不同管理器可独立运行。同一管理器默认单写者；任务系统可在同阶段并行调用带 `first, count`
的重载，范围必须位于 `view(type).active_count` 内、互不重叠并覆盖所需行。速度阶段仅动态池，
位姿阶段分别处理动态和运动学池。每阶段结束后同步，再进入下一阶段。休眠和结构变更必须串行。
`view(type)` 各列同序，静态速度列为空；ECS 可通过 `user_data` 批量回写位姿。不要长期保存
下标或 span；预留、增删、重配置、休眠和唤醒后重新获取。只同步活跃区时需另行处理刚休眠或传送的对象。

## 世界坐标

`IDPhysics/World/WorldPoint.hpp` 提供世界坐标值类型与坐标运算，可单独包含；不依赖日志初始化，
也不要求包含其它世界头。

- 类型（命名空间 `ID::Physics`）：`CellCoord{int64 x,y,z}`、`WorldPoint{CellCoord cell; Position local;}`、
  `WorldPose{WorldPoint position; Quat rotation;}`。
- 接口：`is_supported_cell_size(double)`、`normalize_world_point`、`make_world_point`、
  `world_delta`、`world_delta_float`、`translate_world_point`；全部 `[[nodiscard]]`，按值返回
  `WorldPointResult<T>{ value, error }`，`ok()` 为真时 `value` 有效。
- 约定：右手系、+Y 向上、单位米、四元数 `(x,y,z,w)` 且 `parent * local`。格边长由调用方传入
  （世界默认 256 m），只支持二幂格长 `2^-125 .. 2^127`（`L <= FLT_MAX`、`L/2 >= FLT_MIN`，检查在转
  `float` 之前完成），否则 `UnsupportedCellSize`；局部坐标合法区间是 `[-L/2, L/2)`。
- 规范化按 `cell + local` 分解逐轴进行：以 `trunc(value / L)` 取整数格步长（`L` 是二次幂，除以它是
  精确尺度变换），与原值相减取精确余数，余数落到 `[-L/2, L/2)` 后转 `float`；**余量转 float 后
  若舍入到右界 `L/2` 再进一格**并折回 `-L/2`。进位基于原值，不在大数上加减 `L/2`；负坐标与正坐标
  同规则。格号加减溢出 `int64`（含 `INT64_MIN`/`INT64_MAX` 边界）返回 `CellOverflow`；整数格步长
  超过 `2^53` 返回 `PrecisionLoss`；局部坐标非有限返回 `NonFinite`。
- `world_delta(from, to, L)` 返回 `double` 三元组（米）：先在整数域做受检 `int64` 格差
  （`|格差| > 2^53` 即拒绝），再对 `格差 * L` 与两个局部坐标做 TwoSum 多项式精确展开后**正确舍入**成
  一个 `double`：二幂处上下间距不等，按尾差方向取该侧中点，恰好中点按 ties-to-even。**精度保证**：
  成功时返回值就是精确值的正确舍入；`格差` 超 `2^53`、结果超出 `float` 范围、尾差越过相邻可表示数
  或舍入不能确证返回 `PrecisionLoss`，不静默给出截断结果；位置含非有限值返回 `NonFinite`。不构造
  全局坐标，也不先把绝对世界点转 float 再相减。
- `world_delta_float(from, to, L, max_abs_error_m)` 在 `world_delta` 之后按 `float` 交付并核对逐分量
  绝对误差预算：计入前步 double 正确舍入上界（精确值为 0，否则保守取 `0.5 ulp(double 结果)`）加实际
  缩窄误差 `|double(float(值)) - 值|`，超出预算返回 `PrecisionLoss`，预算为负或非有限返回
  `InvalidArgument`；预算为 0 时只有精确且能被 float 表示的差才通过。正常近场输入（小格差、常规
  局部量级）在常规预算下可用。
- `translate_world_point` 先把位移拆成整数格与精确小余量，小余量再与原局部相加后折进格号：
  可精确表示的小余量不会被巨大的整数位移吞掉，负的微小位移不会被 floor/fmod 舍入成 `-1` 格；
  不先算全局 `double` 或 `float`。位置或位移非有限返回 `NonFinite`。
- 从局部 `Position` 转入世界点只能用 `make_world_point` 显式指定 `CellCoord`，不存在隐式丢弃
  格号的转换。所有运算不抛异常、失败不修改输入。
- 这些是纯附加接口：接口版本仍是 2；插件仍没有 `PhysicsWorld`/`PhysicsContext`，世界、碰撞检测、
  求解、查询、事件等能力仍未实现。

## 构建与链接

`IDPhysics` 为 C++20 库，默认静态，`IDPHYSICS_BUILD_SHARED=ON` 切换动态库。目标的链接作用域是
`PUBLIC IDCommonHeaders` 与 `PRIVATE IDMath IDLog`：上游的 include 路径与形态宏不随 `IDPhysics`
传播，消费者要自己声明并链接所需的上游。

- 公开头 `IDPhysics/RigidBody/CollisionShape.hpp` 使用 `IDMath` 的 `Position`、`OBB`、`Sphere`、
  `Segment` 类型，因此**每个消费者都必须显式链接 `IDMath`**：
  `target_link_libraries(<consumer> PRIVATE IDPhysics IDMath)`。
- `IDLog` 是私有依赖。只有消费者自己的代码直接调用日志（例如 `ID::Log::init()` 或
  `ID::Log::create_logger`）时才需要显式链接 `IDLog`；只用刚体 API 时不需要。
- `IDCommonHeaders` 是公开依赖，随 `IDPhysics` 传递，消费者不需要单独声明。

插件级 `init()` / `shutdown()` 必须串行，`IDLog` 生命周期覆盖本模块的日志使用期；
`last_error()` 返回线程本地错误文本。刚体操作通过返回值报告错误，不改写该文本。

在引擎根目录执行（MinGW 示例）：

```powershell
cmake -S . -B out/build/RigidBodyRelease -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build out/build/RigidBodyRelease --target IDPhysics --parallel
```

## 验证状态

- 接口版本 2 的独立刚体管理器、自由积分器与 `IDPhysics/World/WorldPoint.hpp` 坐标接口，已在
  **Windows x64、Release、MinGW GCC 与 MSVC 两个编译器 × STATIC / SHARED 四个变体**上实测
  （只消费公开头的独立夹具，非正式 `Benchmark` 域）：`--correctness` 各 331 通过 / 0 失败
  （原始 PASS 行构成：217 条非 `wp.*` 的刚体与夹具用例 + 114 条 `wp.*` 世界坐标用例），`--baseline`
  各 10 通过 / 0 失败（这 10 项全部是 setup 检查，不是计时项），CTest 各 1/1。详细命令、退出码与
  产物见 `out/verify/T263/world-final/README.md` 与 `out/verify/T264/world-final-retry.md`。
- 角动量读数分两个指标：10,000 步非球惯量的**终态**相对漂移 9.646e-04；**全程最大**（峰值）
  9.659e-04 出现在 tick 9858（阈值均 1.000e-03）。两者含义不同，不能互相替代。
- 坐标接口的 `world_delta_float` 按**保守上界**计入误差（前步 double 正确舍入上界 + 实际缩窄误差），
  夹具中的 32 m 预算样例验收的是该保守上界，**不是实际误差**。近邻 double（如 1024 与
  `nextafter(1024,0)`）在 `%.3e` 显示下相同，用例通过依据是逐位精确比较与 `nextafter`，不是显示精度；
  四变体本次读数一致只是单次观察，不构成跨编译器、跨架构或长期的逐位一致保证。
- 11 项 raw 计时为 `grading=none` 原始记录，**不作评级**，不给出长期或架构性能结论。
- 仍未验证：Linux 与非 x64 平台、正式 `Benchmark` 物理域（未接线）、共享库跨模块所有权之外的
  集成场景。插件仍没有 `PhysicsWorld`/`PhysicsContext`，接口版本仍为 2。
- 更早的构建记录只对应接口版本 1 的骨架（公开命名空间为空），不覆盖当前实现。
