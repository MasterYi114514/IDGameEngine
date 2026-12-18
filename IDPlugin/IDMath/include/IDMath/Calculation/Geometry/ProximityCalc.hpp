#pragma once

/**
 *  二维 / 三维图元两两最近点与距离查询：结果类型与全部入口声明。
 *
 *  2D 部分（`ID::Math::Geometry2D`）覆盖八类图元（`Line` / `Ray` / `Segment` / `Triangle` / `AABB` / `OBB` /
 *  `Circle` / `Polygon`）的全部 36 个无序对（含同类对）；3D 部分（`ID::Math::Geometry3D`）覆盖九类图元
 *  （`Line` / `Ray` / `Segment` / `Plane` / `Triangle` / `AABB` / `OBB` / `Sphere` / `Frustum`）的全部 45 个
 *  无序对（含同类对）：前八类的 36 对按既有约定，`Frustum` 相关的 9 对为 `Frustum` × `Line` / `Ray` /
 *  `Segment` / `Plane` / `Triangle` / `AABB` / `OBB` / `Sphere` / `Frustum`（`Frustum` 永远在前）。每个无序对 (A, B) 提供三个入口：
 *  - `closest_points(a, b)`：返回 `ProximityResult`，含两侧最近点见证、距离平方与线性图元参数；
 *  - `distance_squared(a, b)`：与 `closest_points` 同一判据，只返回距离平方；
 *  - `distance(a, b)`：`sqrt(distance_squared(a, b))`。
 *  全部入口 `ID_FORCEINLINE constexpr noexcept`，无分配、无异常、无 RTTI。
 *
 *  统一语义：
 *  - 距离是两图元**集合间**的最小欧氏距离（`Line` 是整条直线、`Ray` 是半直线、`Circle` 是填充圆盘、
 *    `Triangle` / `AABB` / `OBB` / `Polygon` 是填充区域，`Segment` 是线段）；
 *  - `point_a` / `point_b` 分别是落在 A / B 上达到该距离的点；
 *  - `distance_squared` 恒等于 `|point_a - point_b|²`（实现由最终见证点算出，不与之独立计算）；
 *  - 参数：`parameter_a` / `parameter_b` 在对应图元是 `Line` / `Ray` / `Segment` 时为其**规范参数**
 *    （与各图元的 `point_at` / `parameter_of` 同一口径：直线 `(-∞, +∞)`、射线 `[0, +∞)`、
 *    线段 `[0, 1]`），取值为 `parameter_of(图元, 侧见证点)`，因此 `point_at(图元, 参数)` 给出同一见证点；
 *    对应图元是其余五类（`Triangle` / `AABB` / `OBB` / `Circle` / `Polygon`，无参数图元）时为 NaN；
 *  - 退化输入（各图元 `is_degenerate` 判据，含任一分量 NaN / ±Inf）返回五个字段全为 NaN 的结果；
 *  - 容差：本头不新增容差取值。包含 / 重叠判定沿用对应图元的 `contains`（含 `geometry_tolerance(scale)`），
 *    线性图元的平行判据沿用 `|cross(d_a, d_b)| <= kGeometryRelativeEpsilon * |d_a| * |d_b|`
 *    （与相交层同口径）；圆对形状的距离用精确判据 `|q - center| <= radius`（圆不套用 `geometry_tolerance`，
 *    与 `Circle` 的退化口径一致）。因此与 `contains` 一致地，落在对方容差内的近接触按重叠处理
 *    （`distance_squared == 0`）。
 *
 *  重叠 / 相交（含包含）时的确定性见证规则（`distance_squared == 0`，两侧见证为同一个公共点）：
 *  - 线性 × 线性：唯一交点落在两个参数定义域内时取该交点；否则按固定顺序枚举候选（A 的参数下界、
 *    A 的参数上界、B 的参数下界、B 的参数上界，两侧都无界时再取 A 原点投到 B 与 B 原点投到 A），
 *    `distance_squared` 严格更小时替换、并列保留先枚举到的候选；共线重叠时的公共点即该规则选出的点；
 *  - 线性 × 圆：取线性图元上离圆心最近的点（`t = clamp(parameter_of(center))` 的参数点）；
 *  - 线性 × `Triangle` / `AABB` / `OBB` / `Polygon`：线性图元的规范原点（`t = 0` 的参数点）落在该图元内
 *    （`contains`）时取该原点；否则按边下标升序扫描边对，取第一个使距离降到 0 的边对的线性侧最近点；
 *  - `Triangle` / `AABB` / `OBB` × `Circle`：圆心在形状内（`contains`）时取圆心；否则取形状上离圆心最近点
 *    `q`，`|q - center| <= radius` 时取 `q`；
 *  - `Circle` × `Polygon`：圆心在填充多边形内（奇偶规则）时取圆心；否则取多边形（含边界）上离圆心最近点
 *    `q`，`|q - center| <= radius` 时取 `q`；
 *  - 凸多边形 × 凸多边形（`Triangle` / `AABB` / `OBB` 两两，含同类）：先按顶点下标升序检查 A 的顶点是否在
 *    B 内，再检查 B 的顶点是否在 A 内（`contains`），命中时取该顶点；否则按 A 边下标升序、B 边下标升序
 *    扫描边对（第一个使距离降到 0 的边对的见证）；
 *  - 凸多边形 / `Polygon` × `Polygon`：规则同上（先 A 顶点在 B 内、再 B 顶点在 A 内、再边对扫描）；
 *  - `AABB` × `AABB`：逐轴解析；两盒重叠（含相切）时取重叠区间的逐轴下界 `(max(a.min, b.min))`；
 *  - `Circle` × `Circle`：两圆心逐位重合时取 A 圆心；否则 B 圆心在 A 内取 B 圆心、A 圆心在 B 内取 A 圆心、
 *    两圆相交取 A 边界上朝 B 圆心的点。
 *
 *  复杂度（`n` / `m` 为 `Polygon` 顶点数，其余图元是常数个特征）：
 *  - 线性 / 圆 / 凸多边形两两（`Triangle` 3 边、`AABB` / `OBB` 4 边）都是 O(1) 解析式或固定常数个
 *    顶点检查与边对（`AABB` × `OBB` 与 `OBB` × `OBB` 各 16 对边，`AABB` × `AABB` 逐轴解析）；
 *  - `Polygon` 相关对：线性 × `Polygon` 与 `Circle` × `Polygon` 为 O(n)（单趟 / 每条边一次线性核）；
 *    凸多边形 × `Polygon` 与 `Polygon` × `Polygon` 为 O(n·m)（顶点包含判定 + 边对扫描，无空间加速）；
 *  - `Polygon` 只借用调用方顶点（`std::span`），不复制、不分配；顶点生命周期是调用方前提。
 *
 *  性能取舍：
 *  - 能解析求解的对（线性 × 线性、`AABB` × `AABB`、`Circle` × `Circle`）不做边对扫描；
 *  - `distance_squared` 不开方，只有 `distance` 开一次；见证比较全程用平方长度；
 *  - 每条边直接以「起点 + 边向量 + 参数域 `[0, 1]`」进入内部线性核，不构造临时 `Segment` 对象；
 *  - `Polygon` 的点查询只走一趟单趟扫描（复用 `PolygonCalcImpl` 的内部单趟查询辅助），不重复构造
 *    `std::span`、不重复扫描顶点；
 *  - 边对扫描在距离降到 0 时提前结束。
 *
 *  3D 部分与 2D 同构：同样 45 个无序对 × 3 入口；`ProximityResult` 五个字段与语义相同（`Position` 是
 *  `Geometry3D::Position`，两个 12 字节 `Position` + 三个 4 字节标量，共 36 字节）；线性图元的规范参数与
 *  3D `point_at` / `parameter_of` 一致（直线 `(-∞, +∞)`、射线 `[0, +∞)`、线段 `[0, 1]`），`Plane` /
 *  `Triangle` / `AABB` / `OBB` / `Sphere` 的参数为 NaN；退化 / 非有限输入五字段全 NaN；`distance_squared`
 *  同样只由最终见证点算出。`Frustum` 相关的 9 对里，`parameter_a`（视锥侧）恒为 NaN，`parameter_b` 在
 *  另一侧为 `Line` / `Ray` / `Segment` 时为其规范参数、为其余五类图元时为 NaN。
 *
 *  3D 部分的区域语义与容差：
 *  - 图元集合：`Line` 整条直线、`Ray` 半直线、`Segment` 线段、`Plane` 整张平面、`Triangle` 填充三角形面
 *    （含边界与平面容差）、`AABB` / `OBB` 填充实体（含边界）、`Sphere` 填充球（含内部）；
 *  - 线性图元的平行判据同 2D（`|cross(d_a, d_b)| <= kGeometryRelativeEpsilon * |d_a| * |d_b|`）；
 *    线性 × 平面的平行判据为 `|dot(d, n)| <= kGeometryRelativeEpsilon * |d| * |n|`，平面 × 平面的平行判据
 *    为 `|cross(n_a, n_b)| <= kGeometryRelativeEpsilon * |n_a| * |n_b|`；平行判据用相对 eps，不属于精确比较；
 *  - 线性 × `Triangle` / `AABB` / `OBB` 与形状 × `Plane` / `Sphere` 的“落在容差内按重叠处理”沿用公开
 *    `contains`（含 `geometry_tolerance(scale)`）；凸区域两两的穿透 / 面相交判定（盒 × 盒 15 轴 SAT、
 *    三角 × 盒 13 轴 SAT、三角 × 三角 11 轴 SAT 加共面边法向补充轴）的区间重叠与见证构造、线性 × 线性
 *    判为相交的驻点合并同样用 `geometry_tolerance(scale)`；`Sphere` 的半径判据 `|q - center| <= radius`、
 *    线性 × `AABB` / `OBB` 的 slab 相交判定与 `AABB` × `AABB` 的逐轴判定用精确比较（与 `Sphere` 的退化
 *    口径一致，不套 `geometry_tolerance`）。
 *
 *  3D 重叠 / 相交（含包含）时的确定性见证规则（两侧见证统一构造为同一个公共见证点，`point_a == point_b`，
 *  `distance_squared` 严格为 `0`；仅因容差内判为近重叠时，公共见证点可能落在两侧各自容差邻域内）：
 *  - 线性 × 线性：非平行时取无约束驻点（唯一最小点；落在两个参数定义域内即最近点对）；否则按固定顺序
 *    枚举候选（A 的参数下界、A 的参数上界、B 的参数下界、B 的参数上界，两侧都无界时再取 A 原点投到 B
 *    与 B 原点投到 A），严格更小时替换、并列保留先枚举到的候选；两侧驻点距离平方不超过
 *    `geometry_tolerance(scale)²`（`scale` 取两侧规范原点与有限参数端点分量绝对值的最大者）时判为相交，
 *    统一取两侧驻点中点作为同一公共见证点；
 *  - 线性 × `Plane`：交点参数落在定义域内时取该交点为同一公共点；平行且线性规范原点落在平面容差内
 *    （`contains`）时取该原点；否则见证为线性侧点（定义域外交点夹到定义域、或平行时的规范原点）与其
 *    平面投影；
 *  - 线性 × `Sphere`：取线性上离球心最近点 `q`（投影参数夹到定义域）；`|q - center| <= radius` 时取 `q`
 *    为同一公共点；否则取 `q` 与球面上朝 `q` 的点；
 *  - 线性 × `Triangle`：规范原点在三角形内（`contains`）时取原点；否则线性穿过三角形平面、交点落在
 *    定义域内且在三角形内（`contains`）时取该交点为同一公共点；否则取定义域端点（有限时）到三角形的
 *    最近点与三条边对中的最优见证（边下标升序，严格更小时替换、并列保留先枚举到的候选；边对交会时由
 *    线性 × 线性规则统一为同一公共点）；
 *  - 线性 × `AABB` / `OBB`：规范原点在盒内（`contains`）时取原点；否则在局部坐标求解：与闭盒相交（含
 *    相切）时取满足相交的最小参数 `t`（进入点；线段 / 射线起点已在盒内时为 `t_min`），该进入点同时作为
 *    两侧公共见证点（`distance_squared` 严格为 0，见证点位于盒的容差邻域内）；不相交时取最小距离、并列
 *    取参数更小者；
 *  - `Plane` × `Plane`：非平行时取两平面交线上离原点最近的点（`alpha * n_a + beta * n_b` 的 2x2
 *    最小长度解）为同一公共点；平行时平面 A 上离原点最近点落在平面 B 容差内（`contains`，含重合）时取
 *    该点为同一公共点，否则见证为该点与其在平面 B 上的投影；
 *  - `Plane` × `Triangle` / `AABB` / `OBB`：按顶点下标升序取首个落在平面容差内（`contains`）的顶点为
 *    公共点；否则按边表顺序取首个跨越平面的边上的穿越点为公共点；否则最小距离在带符号距离绝对值最小的
 *    顶点处达到（并列取下标最小者），见证为该顶点与其平面投影；
 *  - `Plane` × `Sphere`：取球心在平面上的投影 `q`；`|q - center| <= radius` 或球心落在平面容差内
 *    （`contains`）时取 `q` 为同一公共点；否则见证为 `q` 与球面上朝 `q` 的点；
 *  - 凸区域两两（`Triangle` / `AABB` / `OBB` 两两，含同类）：先按顶点下标升序检查 A 的顶点是否在 B 内、
 *    再检查 B 的顶点是否在 A 内（`contains`），命中时取该顶点；再按顶点下标升序取“顶点到对方区域
 *    最近点”候选；再按边下标升序扫描边对（首个使距离降到 0 的边对，或全局最小者）；候选仍为正时再按
 *    区域类型做穿透 / 面相交判定：盒 × 盒 15 轴 SAT；三角 × 盒 13 轴 SAT（见证为三角形裁切到盒的容差
 *    扩张局部半空间后所得多边形的平均值）；三角 × 三角 11 轴 SAT 加共面 6 个面内边法向补充轴（非共面
 *    见证为两平面交线上两侧区间重叠的中点，共面见证为 A 裁切到 B 三边半平面后的平均值）；盒 × 盒见证
 *    顺序为 A 中心在 B 内 → B 中心在 A 内 → A 的边在 B 局部 slab 命中 → B 的边在 A 局部 slab 命中 →
 *    候选对中点；判为重叠时统一返回同一公共见证点（`distance_squared` 严格为 0）；
 *  - `AABB` × `AABB`：逐轴解析（三维逐轴；重叠含相切时取重叠区间的逐轴下界）；
 *  - `Triangle` / `AABB` / `OBB` × `Sphere`：只做 1 次区域最近点查询 `q`；`|center - q|` 在形状 `contains`
 *    容差内时取球心为同一公共点；否则 `|q - center| <= radius` 时取 `q` 为同一公共点；否则见证为 `q` 与
 *    球面上朝 `q` 的点；
 *  - `Sphere` × `Sphere`：两球心逐位重合时取 A 球心；否则 B 球心在 A 内取 B 球心、A 球心在 B 内取 A 球心、
 *    两球相交取 A 球面上朝 B 球心的点。
 *
 *  `Frustum` 相关的 9 对（冻结朝向见 `Geometry/3D/Frustum.hpp`：六平面法向指向视锥内部，视锥区域是
 *  六个闭半空间的交集；平面顺序不约束、能否围成有效视锥不校验）：
 *  - 失败语义：视锥退化（任一面法向退化或含非有限分量）、另一侧图元退化 / 非有限，或**视锥区域无界**
 *    （无法围成有界区域，判据见 `Calculation/Geometry/FrustumCalc.hpp` 的 `closest_point`）时，9 对全部返回五字段全 NaN 的结果；
 *  - 容差尺度：`tol = geometry_tolerance(scale)`，`scale` 取参与计算的六平面 `normal` 与 `point` 全部分量
 *    与另一侧图元自身的全部输入分量（线性图元取原点与方向，`Plane` 取 `normal` 与 `point` 或 `offset`，
 *    `Triangle` 取三个顶点，`AABB` 取换算后的 `min` / `max`，`OBB` 取中心 / 半尺寸 / 朝向分量，`Sphere`
 *    取 `center` / `radius`，`Frustum` 取另一组六平面）的绝对值最大者；
 *  - `Frustum` × 线性：视锥与线性图元相交（线性参数区间对六个半空间逐面裁剪后非空，容差内相切算相交）
 *    时取裁剪区间内最靠近参数 `0` 的点作为同一公共见证点；否则枚举候选：视锥顶点投到线性图元、线性图元
 *    上到各面的驻点投影（投影点落在视锥内时有效）、线性的有限定义域端点、视锥棱与线性的最近点对；
 *  - `Frustum` × `Plane`：平面带符号距离在凸多面体上的极值取在顶点；极值区间含 0（容差内）时重叠，
 *    公共见证取「顶点字典序首个满足 `|signed_distance| <= tol` 的顶点」；否则取最小 / 最大顶点连线上按
 *    `min / (min - max)` 插值出平面上的点（该点在凸视锥内）；不重叠时见证为极值顶点与其平面投影；
 *  - `Frustum` × `Sphere`：球心落在视锥容差内（`contains`）时取球心；否则取视锥上离球心最近点 `q`：
 *    `|q - center| <= radius`（精确判据）时取 `q`，否则 B 侧见证取球面上朝 `q` 的点；
 *  - 凸多面体区域两两（`Frustum` × `Triangle` / `AABB` / `OBB` / `Frustum`）：两侧各枚举顶点（视锥取
 *    `C(6,3)` 中落在视锥内的三平面交点、上限 20）与棱（视锥取 `C(6,2)` 交线按六半空间裁剪的区间、上限 15；
 *    三角形 3 顶点 3 棱、盒 8 顶点 12 棱），按固定顺序枚举候选：① 视锥顶点到另一侧的最近点、② 另一侧顶点
 *    到视锥的最近点、③ 棱对棱（`proximity_linear_linear`）、④ 一条棱划入对方半空间的穿越点（取裁剪
 *    区间的进入点）；严格更小时替换、并列保留先枚举到的候选，距离平方降到 0 时提前结束；候选集对凸
 *    多面体间距是完备的（面面平行的退化极小族可移到其边界，边界上至少一侧是顶点或棱），重叠时若既无
 *    顶点落入对方也无棱对距离为 0，则必有一条棱穿过对方区域，由 ④ 覆盖；
 *  - 复杂度（全部 O(1)、无分配）：视锥的顶点 / 棱枚举为 O(1) 但常数较大（`C(6,3) = 20` 次三平面解算、
 *    `C(6,2) = 15` 次交线裁剪）；`Frustum` × 凸区域最多 `20 + 8 = 28` 次区域最近点查询、`15 × 12 = 180`
 *    个棱对与两次穿越扫描；`Frustum` × `Frustum` 最多 40 次区域最近点查询与 `15 × 15 = 225` 个棱对；
 *    `Frustum` × 线性除一次顶点 / 棱枚举外只额外做 6 次面驻点投影与至多 15 个棱对；
 *
 *  3D 复杂度与性能取舍（全部 O(1) 常数特征数、无分配、无循环依赖输入规模）：
 *  - 解析对：线性 × 线性（1 次叉积 + 1 个 2x2 求解）、线性 × `Plane` / `Sphere`、`Plane` × `Plane` /
 *    `Sphere`、`Sphere` × `Sphere`、`AABB` × `AABB`（逐轴）；
 *  - 线性 × `Triangle`：1 次平面求交 + 至多 2 个定义域端点候选 + 3 条边对；
 *  - 线性 × `AABB` / `OBB`：局部空间求解（固定 27 个活动轴状态组合，每组合常数次算术）；`OBB` 的朝向
 *    四元数只转换一次（`obb3_axes`），原点 / 方向换算到局部坐标后再求解；
 *  - `Plane` × `Triangle` / `AABB` / `OBB`：3 / 8 个顶点的 `contains` 命中判定与带符号距离 + 至多
 *    3 / 12 条边的跨越扫描；
 *  - 凸区域两两：顶点到对方区域（3 或 8 个顶点）与边对扫描（3x3、3x12、12x12），候选仍为正时再做穿透 /
 *    面相交判定（盒 × 盒 15 轴、三角 × 盒 13 轴、三角 × 三角 11 轴加共面 6 轴 SAT，加至多 9 顶点的固定
 *    数组多边形裁切或 12 边 slab 命中）；`OBB` 的顶点 / 边只从提取一次的局部标架展开，不在循环里重复
 *    `convert_structure`；
 *  - `Triangle` / `AABB` / `OBB` × `Sphere`：各 1 次区域最近点查询（球心是否在区域内由同一次最近点结果
 *    按 `contains` 同口径的容差判定给出）；
 *  - 未做空间加速或特征裁剪；是否需要专用核或 SIMD 由 Benchmark 测量决定，未测量。
 *  - 视锥相关对的内部辅助（半空间表示、有界判定、线性区间裁剪、顶点 / 棱枚举）与 `FrustumCalcImpl`
 *    共用同一份（`frustum_*` 前缀），不重复实现。
 *
 *  实现放在 `IDMath/Detail/ProximityCalcImpl.hpp`（本头末尾包含）。容差口径的唯一来源是
 *  `IDMath/Calculation/Geometry/GeometryTolerance.hpp`，消费者不要另定 eps。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Position.hpp"
#include "IDMath/Geometry/2D/Segment.hpp"
#include "IDMath/Geometry/2D/Ray.hpp"
#include "IDMath/Geometry/2D/Line.hpp"
#include "IDMath/Geometry/2D/Triangle.hpp"
#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/2D/OBB.hpp"
#include "IDMath/Geometry/2D/Circle.hpp"
#include "IDMath/Geometry/2D/Polygon.hpp"

#include "IDMath/Geometry/3D/Position.hpp"
#include "IDMath/Geometry/3D/Segment.hpp"
#include "IDMath/Geometry/3D/Ray.hpp"
#include "IDMath/Geometry/3D/Line.hpp"
#include "IDMath/Geometry/3D/Plane.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"
#include "IDMath/Geometry/3D/Sphere.hpp"
#include "IDMath/Geometry/3D/Frustum.hpp"

#include "IDMath/Calculation/Geometry/GeometryTolerance.hpp"
#include "IDMath/Calculation/Geometry/SegmentCalc.hpp"
#include "IDMath/Calculation/Geometry/RayCalc.hpp"
#include "IDMath/Calculation/Geometry/LineCalc.hpp"
#include "IDMath/Calculation/Geometry/TriangleCalc.hpp"
#include "IDMath/Calculation/Geometry/AABBCalc.hpp"
#include "IDMath/Calculation/Geometry/OBBCalc.hpp"
#include "IDMath/Calculation/Geometry/CircleCalc.hpp"
#include "IDMath/Calculation/Geometry/PolygonCalc.hpp"
#include "IDMath/Calculation/Geometry/PlaneCalc.hpp"
#include "IDMath/Calculation/Geometry/SphereCalc.hpp"
#include "IDMath/Calculation/Geometry/FrustumCalc.hpp"

#include <type_traits>

namespace ID::Math::Geometry2D
{
    /**
     *  @brief 两个 2D 图元的最近点对与距离（按值返回的小 POD）
     *  @note `point_a` / `point_b` 分别是第一个 / 第二个图元上的最近点见证，`distance_squared` 恒等于
     *        `|point_a - point_b|²`；`parameter_a` / `parameter_b` 是对应图元为 `Line` / `Ray` /
     *        `Segment` 时的规范参数，其余图元为 NaN；重叠 / 相交时为同一个公共点、距离平方为 `0`；
     *        退化 / 非有限输入时五个字段全为 NaN。纯数据：无成员函数、平凡可拷贝、standard layout，
     *        紧凑无填充（两个 8 字节 `Position` + 三个 4 字节标量，共 28 字节）
     */
    struct ProximityResult
    {
        Position point_a;
        Position point_b;
        float    distance_squared;
        float    parameter_a;
        float    parameter_b;
    };

    static_assert(std::is_trivially_copyable_v<ProximityResult> && std::is_standard_layout_v<ProximityResult>,
                  "ProximityResult 必须是平凡可拷贝的 standard layout 小 POD，否则按值返回与跨模块传递失效");

    // ---------------------------------------------------------------- 线性 × 线性
    /**
     *  @brief 两直线的最近点对
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，`distance_squared = |point_a - point_b|²`，
     *          `parameter_a` / `parameter_b` 为各自规范参数；任一输入退化或非有限时五个字段全为 NaN
     *  @note 平行判据 `|cross(d_a, d_b)| <= kGeometryRelativeEpsilon * |d_a| * |d_b|`；不平行时两直线必有
     *        唯一交点（见证为该交点、距离平方为 0），平行时见证为垂足对、距离为两直线间距
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept;

    /**
     *  @brief 两直线距离的平方
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @return `closest_points(line_a, line_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept;

    /**
     *  @brief 两直线的距离
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @return `sqrt(distance_squared(line_a, line_b))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept;

    /**
     *  @brief 直线与射线的最近点对
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @return `point_a` 在直线上、`point_b` 在射线上，`parameter_a` / `parameter_b` 为各自规范参数；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 不平行且唯一交点落在射线参数域内时距离平方为 0；否则最近对落在射线原点或直线垂足上
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Ray& ray) noexcept;

    /**
     *  @brief 直线与射线距离的平方
     *  @param line 直线（任意表示）
     *  @param ray 射线
     *  @return `closest_points(line, ray).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Ray& ray) noexcept;

    /**
     *  @brief 直线与射线的距离
     *  @param line 直线（任意表示）
     *  @param ray 射线
     *  @return `sqrt(distance_squared(line, ray))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Ray& ray) noexcept;

    /**
     *  @brief 直线与线段的最近点对
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @return `point_a` 在直线上、`point_b` 在线段上，`parameter_a` / `parameter_b` 为各自规范参数；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 不平行且唯一交点落在线段参数域内时距离平方为 0；否则最近对落在某端点与直线垂足上
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 直线与线段距离的平方
     *  @param line 直线（任意表示）
     *  @param segment 线段（任意表示）
     *  @return `closest_points(line, segment).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 直线与线段的距离
     *  @param line 直线（任意表示）
     *  @param segment 线段（任意表示）
     *  @return `sqrt(distance_squared(line, segment))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两射线的最近点对
     *  @param ray_a 第一条射线（参数域 `[0, +∞)`）
     *  @param ray_b 第二条射线（参数域 `[0, +∞)`）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，`parameter_a` / `parameter_b` 为各自规范参数
     *          （均 `>= 0`）；任一输入退化或非有限时五个字段全为 NaN
     *  @note 唯一交点落在两条射线的参数域内时距离平方为 0；共线重叠时取公共点（确定规则见文件顶部）
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray_a, const Ray& ray_b) noexcept;

    /**
     *  @brief 两射线距离的平方
     *  @param ray_a 第一条射线
     *  @param ray_b 第二条射线
     *  @return `closest_points(ray_a, ray_b).distance_squared`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray_a, const Ray& ray_b) noexcept;

    /**
     *  @brief 两射线的距离
     *  @param ray_a 第一条射线
     *  @param ray_b 第二条射线
     *  @return `sqrt(distance_squared(ray_a, ray_b))`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Ray& ray_a, const Ray& ray_b) noexcept;

    /**
     *  @brief 射线与线段的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @return `point_a` 在射线上、`point_b` 在线段上，`parameter_a` / `parameter_b` 为各自规范参数；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 唯一交点落在两个参数域内时距离平方为 0；否则最近对落在射线上 / 线段上的边界候选
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 射线与线段距离的平方
     *  @param ray 射线
     *  @param segment 线段（任意表示）
     *  @return `closest_points(ray, segment).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 射线与线段的距离
     *  @param ray 射线
     *  @param segment 线段（任意表示）
     *  @return `sqrt(distance_squared(ray, segment))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两线段的最近点对
     *  @param segment_a 第一条线段（任意表示，参数域 `[0, 1]`）
     *  @param segment_b 第二条线段（任意表示，参数域 `[0, 1]`）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，`parameter_a` / `parameter_b` 在 `[0, 1]` 内；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 相交或共线重叠时距离平方为 0（公共点取文件顶部规则的确定性选择）；否则最近对为端点 / 垂足组合
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept;

    /**
     *  @brief 两线段距离的平方
     *  @param segment_a 第一条线段（任意表示）
     *  @param segment_b 第二条线段（任意表示）
     *  @return `closest_points(segment_a, segment_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept;

    /**
     *  @brief 两线段的距离
     *  @param segment_a 第一条线段（任意表示）
     *  @param segment_b 第二条线段（任意表示）
     *  @return `sqrt(distance_squared(segment_a, segment_b))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept;

    // ---------------------------------------------------------------- 线性 × 三角形
    /**
     *  @brief 直线与三角形的最近点对
     *  @param line 直线（任意表示）
     *  @param triangle 三角形（任意表示，填充区域）
     *  @return `point_a` 在直线上、`point_b` 在三角形上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 直线规范原点在三角形内（`contains`）时取原点；否则最小距离在三角形边界上达到，
     *        按边下标升序扫描 3 条边，距离平方为 0 时取该边的线性侧最近点
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 直线与三角形距离的平方
     *  @param line 直线（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `closest_points(line, triangle).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 直线与三角形的距离
     *  @param line 直线（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `sqrt(distance_squared(line, triangle))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 射线与三角形的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param triangle 三角形（任意表示，填充区域）
     *  @return `point_a` 在射线上、`point_b` 在三角形上，`parameter_a >= 0`、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 射线原点在三角形内（`contains`）时取原点；否则按边下标升序扫描 3 条边
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 射线与三角形距离的平方
     *  @param ray 射线
     *  @param triangle 三角形（任意表示）
     *  @return `closest_points(ray, triangle).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 射线与三角形的距离
     *  @param ray 射线
     *  @param triangle 三角形（任意表示）
     *  @return `sqrt(distance_squared(ray, triangle))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 线段与三角形的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param triangle 三角形（任意表示，填充区域）
     *  @return `point_a` 在线段上、`point_b` 在三角形上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 线段起点在三角形内（`contains`）时取起点（整条线段被包含时距离同为 0）；否则按边下标升序扫描 3 条边
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 线段与三角形距离的平方
     *  @param segment 线段（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `closest_points(segment, triangle).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 线段与三角形的距离
     *  @param segment 线段（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `sqrt(distance_squared(segment, triangle))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept;

    // ---------------------------------------------------------------- 线性 × AABB
    /**
     *  @brief 直线与 AABB 的最近点对
     *  @param line 直线（任意表示）
     *  @param box 包围盒（任意表示，填充区域）
     *  @return `point_a` 在直线上、`point_b` 在盒上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 直线规范原点在盒内（`contains`）时取原点；否则按边下标升序扫描盒的 4 条边
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 直线与 AABB 距离的平方
     *  @param line 直线（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(line, box).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 直线与 AABB 的距离
     *  @param line 直线（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(line, box))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 射线与 AABB 的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param box 包围盒（任意表示，填充区域）
     *  @return `point_a` 在射线上、`point_b` 在盒上，`parameter_a >= 0`、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 射线原点在盒内（`contains`）时取原点；否则按边下标升序扫描盒的 4 条边
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 射线与 AABB 距离的平方
     *  @param ray 射线
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(ray, box).distance_squared`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 射线与 AABB 的距离
     *  @param ray 射线
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(ray, box))`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 线段与 AABB 的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param box 包围盒（任意表示，填充区域）
     *  @return `point_a` 在线段上、`point_b` 在盒上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 线段起点在盒内（`contains`）时取起点；否则按边下标升序扫描盒的 4 条边
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 线段与 AABB 距离的平方
     *  @param segment 线段（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(segment, box).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 线段与 AABB 的距离
     *  @param segment 线段（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(segment, box))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept;

    // ---------------------------------------------------------------- 线性 × OBB
    /**
     *  @brief 直线与 OBB 的最近点对
     *  @param line 直线（任意表示）
     *  @param obb 有向包围盒（任意表示，填充区域）
     *  @return `point_a` 在直线上、`point_b` 在盒上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 直线规范原点在盒内（`contains`）时取原点；否则按边下标升序扫描盒的 4 条边
     *        （边由 `center ± axis_x * half_extent.x ± axis_y * half_extent.y` 给出）
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 直线与 OBB 距离的平方
     *  @param line 直线（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(line, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 直线与 OBB 的距离
     *  @param line 直线（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(line, obb))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 射线与 OBB 的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param obb 有向包围盒（任意表示，填充区域）
     *  @return `point_a` 在射线上、`point_b` 在盒上，`parameter_a >= 0`、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 射线原点在盒内（`contains`）时取原点；否则按边下标升序扫描盒的 4 条边
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 射线与 OBB 距离的平方
     *  @param ray 射线
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(ray, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 射线与 OBB 的距离
     *  @param ray 射线
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(ray, obb))`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 线段与 OBB 的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param obb 有向包围盒（任意表示，填充区域）
     *  @return `point_a` 在线段上、`point_b` 在盒上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 线段起点在盒内（`contains`）时取起点；否则按边下标升序扫描盒的 4 条边
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 线段与 OBB 距离的平方
     *  @param segment 线段（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(segment, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 线段与 OBB 的距离
     *  @param segment 线段（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(segment, obb))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept;

    // ---------------------------------------------------------------- 线性 × 圆
    /**
     *  @brief 直线与圆（填充圆盘）的最近点对
     *  @param line 直线（任意表示）
     *  @param circle 圆
     *  @return `point_a` 在直线上、`point_b` 在圆上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 取线性图元上离圆心最近点 `q`：`|q - center| <= radius` 时两图元重叠，见证取 `q`
     *        （它同时在直线与圆盘内）；否则 `point_a = q`、`point_b` 为圆边界上朝 `q` 的点
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Circle& circle) noexcept;

    /**
     *  @brief 直线与圆距离的平方
     *  @param line 直线（任意表示）
     *  @param circle 圆
     *  @return `closest_points(line, circle).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Circle& circle) noexcept;

    /**
     *  @brief 直线与圆的距离
     *  @param line 直线（任意表示）
     *  @param circle 圆
     *  @return `sqrt(distance_squared(line, circle))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Circle& circle) noexcept;

    /**
     *  @brief 射线与圆（填充圆盘）的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param circle 圆
     *  @return `point_a` 在射线上、`point_b` 在圆上，`parameter_a >= 0`、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 规则同直线 × 圆：`q` 为射线（夹到 `[0, +∞)`）上离圆心最近点
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Circle& circle) noexcept;

    /**
     *  @brief 射线与圆距离的平方
     *  @param ray 射线
     *  @param circle 圆
     *  @return `closest_points(ray, circle).distance_squared`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Circle& circle) noexcept;

    /**
     *  @brief 射线与圆的距离
     *  @param ray 射线
     *  @param circle 圆
     *  @return `sqrt(distance_squared(ray, circle))`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Circle& circle) noexcept;

    /**
     *  @brief 线段与圆（填充圆盘）的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param circle 圆
     *  @return `point_a` 在线段上、`point_b` 在圆上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 规则同直线 × 圆：`q` 为线段（夹到 `[0, 1]`）上离圆心最近点
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructure>& segment, const Circle& circle) noexcept;

    /**
     *  @brief 线段与圆距离的平方
     *  @param segment 线段（任意表示）
     *  @param circle 圆
     *  @return `closest_points(segment, circle).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Circle& circle) noexcept;

    /**
     *  @brief 线段与圆的距离
     *  @param segment 线段（任意表示）
     *  @param circle 圆
     *  @return `sqrt(distance_squared(segment, circle))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Circle& circle) noexcept;

    // ---------------------------------------------------------------- 线性 × 多边形
    /**
     *  @brief 直线与多边形的最近点对
     *  @param line 直线（任意表示）
     *  @param polygon 多边形（填充区域，奇偶规则；只借用顶点）
     *  @return `point_a` 在直线上、`point_b` 在多边形上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 复杂度 O(n)。直线规范原点在多边形内（`contains`）时取原点；否则按边下标升序扫描 n 条边，
     *        距离平方为 0 时取该边的线性侧最近点
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Polygon& polygon) noexcept;

    /**
     *  @brief 直线与多边形距离的平方
     *  @param line 直线（任意表示）
     *  @param polygon 多边形
     *  @return `closest_points(line, polygon).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Polygon& polygon) noexcept;

    /**
     *  @brief 直线与多边形的距离
     *  @param line 直线（任意表示）
     *  @param polygon 多边形
     *  @return `sqrt(distance_squared(line, polygon))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Polygon& polygon) noexcept;

    /**
     *  @brief 射线与多边形的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param polygon 多边形（填充区域，奇偶规则；只借用顶点）
     *  @return `point_a` 在射线上、`point_b` 在多边形上，`parameter_a >= 0`、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 复杂度 O(n)。射线原点在多边形内（`contains`）时取原点；否则按边下标升序扫描 n 条边
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Polygon& polygon) noexcept;

    /**
     *  @brief 射线与多边形距离的平方
     *  @param ray 射线
     *  @param polygon 多边形
     *  @return `closest_points(ray, polygon).distance_squared`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Polygon& polygon) noexcept;

    /**
     *  @brief 射线与多边形的距离
     *  @param ray 射线
     *  @param polygon 多边形
     *  @return `sqrt(distance_squared(ray, polygon))`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Polygon& polygon) noexcept;

    /**
     *  @brief 线段与多边形的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param polygon 多边形（填充区域，奇偶规则；只借用顶点）
     *  @return `point_a` 在线段上、`point_b` 在多边形上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 复杂度 O(n)。线段起点在多边形内（`contains`）时取起点；否则按边下标升序扫描 n 条边
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructure>& segment, const Polygon& polygon) noexcept;

    /**
     *  @brief 线段与多边形距离的平方
     *  @param segment 线段（任意表示）
     *  @param polygon 多边形
     *  @return `closest_points(segment, polygon).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Polygon& polygon) noexcept;

    /**
     *  @brief 线段与多边形的距离
     *  @param segment 线段（任意表示）
     *  @param polygon 多边形
     *  @return `sqrt(distance_squared(segment, polygon))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Polygon& polygon) noexcept;

    /**
     *  @brief 两三角形的最近点对
     *  @param triangle_a 第一个三角形（任意表示，填充区域）
     *  @param triangle_b 第二个三角形（任意表示，填充区域）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，`parameter_a` / `parameter_b` 为 NaN；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 先按顶点下标升序做包含判定（A 的顶点在 B 内、再 B 的顶点在 A 内），命中时见证为该顶点；
     *        否则扫描 3 × 3 条边对（首个距离降到 0 的边对，或全局最小者）
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept;

    /**
     *  @brief 两三角形距离的平方
     *  @param triangle_a 第一个三角形（任意表示）
     *  @param triangle_b 第二个三角形（任意表示）
     *  @return `closest_points(triangle_a, triangle_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept;

    /**
     *  @brief 两三角形的距离
     *  @param triangle_a 第一个三角形（任意表示）
     *  @param triangle_b 第二个三角形（任意表示）
     *  @return `sqrt(distance_squared(triangle_a, triangle_b))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept;

    /**
     *  @brief 三角形与 AABB 的最近点对
     *  @param triangle 三角形（任意表示，填充区域）
     *  @param box 包围盒（任意表示，填充区域）
     *  @return `point_a` 在三角形上、`point_b` 在盒上，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 先做包含判定（顶点在对方内），否则扫描 3 × 4 条边对
     */
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 三角形与 AABB 距离的平方
     *  @param triangle 三角形（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(triangle, box).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 三角形与 AABB 的距离
     *  @param triangle 三角形（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(triangle, box))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 三角形与 OBB 的最近点对
     *  @param triangle 三角形（任意表示，填充区域）
     *  @param obb 有向包围盒（任意表示，填充区域）
     *  @return `point_a` 在三角形上、`point_b` 在盒上，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 先做包含判定（顶点在对方内），否则扫描 3 × 4 条边对
     */
    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief 三角形与 OBB 距离的平方
     *  @param triangle 三角形（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(triangle, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief 三角形与 OBB 的距离
     *  @param triangle 三角形（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(triangle, obb))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief 三角形与圆（填充圆盘）的最近点对
     *  @param triangle 三角形（任意表示，填充区域）
     *  @param circle 圆
     *  @return `point_a` 在三角形上、`point_b` 在圆上，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 圆心在三角形内（`contains`）时取圆心；否则取三角形上离圆心最近点 `q`，
     *        `|q - center| <= radius` 时取 `q`；否则取圆边界上朝 `q` 的点
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructure>& triangle, const Circle& circle) noexcept;

    /**
     *  @brief 三角形与圆距离的平方
     *  @param triangle 三角形（任意表示）
     *  @param circle 圆
     *  @return `closest_points(triangle, circle).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Circle& circle) noexcept;

    /**
     *  @brief 三角形与圆的距离
     *  @param triangle 三角形（任意表示）
     *  @param circle 圆
     *  @return `sqrt(distance_squared(triangle, circle))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Circle& circle) noexcept;

    /**
     *  @brief 三角形与多边形的最近点对
     *  @param triangle 三角形（任意表示，填充区域）
     *  @param polygon 多边形（填充区域，奇偶规则；只借用顶点）
     *  @return `point_a` 在三角形上、`point_b` 在多边形上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 复杂度 O(n)。先做包含判定（三角形顶点在多边形内、多边形顶点在三角形内），否则扫描 3 × n 条边对
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructure>& triangle, const Polygon& polygon) noexcept;

    /**
     *  @brief 三角形与多边形距离的平方
     *  @param triangle 三角形（任意表示）
     *  @param polygon 多边形
     *  @return `closest_points(triangle, polygon).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Polygon& polygon) noexcept;

    /**
     *  @brief 三角形与多边形的距离
     *  @param triangle 三角形（任意表示）
     *  @param polygon 多边形
     *  @return `sqrt(distance_squared(triangle, polygon))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Polygon& polygon) noexcept;

    // ---------------------------------------------------------------- AABB × AABB
    /**
     *  @brief 两 AABB 的最近点对（逐轴解析，不做边对扫描）
     *  @param box_a 第一个包围盒（任意表示）
     *  @param box_b 第二个包围盒（任意表示）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 逐轴独立：重叠（含相切）取重叠区间下界并令两侧同坐标；分离取各自朝向对方的边界坐标。
     *        两盒重叠时两侧见证是同一点（重叠区间的逐轴下界）→ 距离平方为 0
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief 两 AABB 距离的平方
     *  @param box_a 第一个包围盒（任意表示）
     *  @param box_b 第二个包围盒（任意表示）
     *  @return `closest_points(box_a, box_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief 两 AABB 的距离
     *  @param box_a 第一个包围盒（任意表示）
     *  @param box_b 第二个包围盒（任意表示）
     *  @return `sqrt(distance_squared(box_a, box_b))`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief AABB 与 OBB 的最近点对
     *  @param box 包围盒（任意表示，填充区域）
     *  @param obb 有向包围盒（任意表示，填充区域）
     *  @return `point_a` 在 `box` 上、`point_b` 在 `obb` 上，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 先做包含判定（`box` 的 4 个角点在 `obb` 内、再 `obb` 的 4 个角点在 `box` 内），否则扫描 4 × 4 条边对
     */
    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief AABB 与 OBB 距离的平方
     *  @param box 包围盒（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(box, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief AABB 与 OBB 的距离
     *  @param box 包围盒（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(box, obb))`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief AABB 与圆（填充圆盘）的最近点对
     *  @param box 包围盒（任意表示，填充区域）
     *  @param circle 圆
     *  @return `point_a` 在盒上、`point_b` 在圆上，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 圆心在盒内（`contains`）时取圆心；否则取盒上离圆心最近点 `q`，`|q - center| <= radius`
     *        时取 `q`；否则取圆边界上朝 `q` 的点
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructure>& box, const Circle& circle) noexcept;

    /**
     *  @brief AABB 与圆距离的平方
     *  @param box 包围盒（任意表示）
     *  @param circle 圆
     *  @return `closest_points(box, circle).distance_squared`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Circle& circle) noexcept;

    /**
     *  @brief AABB 与圆的距离
     *  @param box 包围盒（任意表示）
     *  @param circle 圆
     *  @return `sqrt(distance_squared(box, circle))`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Circle& circle) noexcept;

    /**
     *  @brief AABB 与多边形的最近点对
     *  @param box 包围盒（任意表示，填充区域）
     *  @param polygon 多边形（填充区域，奇偶规则；只借用顶点）
     *  @return `point_a` 在盒上、`point_b` 在多边形上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 复杂度 O(n)。先做包含判定（盒的 4 个角点在多边形内、多边形顶点在盒内），否则扫描 4 × n 条边对
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructure>& box, const Polygon& polygon) noexcept;

    /**
     *  @brief AABB 与多边形距离的平方
     *  @param box 包围盒（任意表示）
     *  @param polygon 多边形
     *  @return `closest_points(box, polygon).distance_squared`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Polygon& polygon) noexcept;

    /**
     *  @brief AABB 与多边形的距离
     *  @param box 包围盒（任意表示）
     *  @param polygon 多边形
     *  @return `sqrt(distance_squared(box, polygon))`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Polygon& polygon) noexcept;

    // ---------------------------------------------------------------- OBB × OBB
    /**
     *  @brief 两 OBB 的最近点对
     *  @param obb_a 第一个有向包围盒（任意表示，填充区域）
     *  @param obb_b 第二个有向包围盒（任意表示，填充区域）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 先做包含判定（A 的 4 个角点在 B 内、再 B 的 4 个角点在 A 内），否则扫描 4 × 4 条边对
     *  @note 轴正交 / 单位与半尺寸非负是调用方前提（见 `OBB` 数据头）
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept;

    /**
     *  @brief 两 OBB 距离的平方
     *  @param obb_a 第一个有向包围盒（任意表示）
     *  @param obb_b 第二个有向包围盒（任意表示）
     *  @return `closest_points(obb_a, obb_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept;

    /**
     *  @brief 两 OBB 的距离
     *  @param obb_a 第一个有向包围盒（任意表示）
     *  @param obb_b 第二个有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(obb_a, obb_b))`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept;

    /**
     *  @brief OBB 与圆（填充圆盘）的最近点对
     *  @param obb 有向包围盒（任意表示，填充区域）
     *  @param circle 圆
     *  @return `point_a` 在盒上、`point_b` 在圆上，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 圆心在盒内（`contains`）时取圆心；否则取盒上离圆心最近点 `q`，`|q - center| <= radius`
     *        时取 `q`；否则取圆边界上朝 `q` 的点
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructure>& obb, const Circle& circle) noexcept;

    /**
     *  @brief OBB 与圆距离的平方
     *  @param obb 有向包围盒（任意表示）
     *  @param circle 圆
     *  @return `closest_points(obb, circle).distance_squared`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Circle& circle) noexcept;

    /**
     *  @brief OBB 与圆的距离
     *  @param obb 有向包围盒（任意表示）
     *  @param circle 圆
     *  @return `sqrt(distance_squared(obb, circle))`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Circle& circle) noexcept;

    /**
     *  @brief OBB 与多边形的最近点对
     *  @param obb 有向包围盒（任意表示，填充区域）
     *  @param polygon 多边形（填充区域，奇偶规则；只借用顶点）
     *  @return `point_a` 在盒上、`point_b` 在多边形上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 复杂度 O(n)。先做包含判定（盒的 4 个角点在多边形内、多边形顶点在盒内），否则扫描 4 × n 条边对
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructure>& obb, const Polygon& polygon) noexcept;

    /**
     *  @brief OBB 与多边形距离的平方
     *  @param obb 有向包围盒（任意表示）
     *  @param polygon 多边形
     *  @return `closest_points(obb, polygon).distance_squared`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Polygon& polygon) noexcept;

    /**
     *  @brief OBB 与多边形的距离
     *  @param obb 有向包围盒（任意表示）
     *  @param polygon 多边形
     *  @return `sqrt(distance_squared(obb, polygon))`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Polygon& polygon) noexcept;

    // ---------------------------------------------------------------- 圆 × 圆
    /**
     *  @brief 两圆（填充圆盘）的最近点对
     *  @param circle_a 第一个圆
     *  @param circle_b 第二个圆
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均为 NaN；任一输入退化（`!(radius > 0)`
     *          或非有限分量）时五个字段全为 NaN
     *  @note 解析式：两圆心逐位重合时见证取 A 圆心；否则 B 圆心在 A 内取 B 圆心（距离平方 0）、
     *        A 圆心在 B 内取 A 圆心（距离平方 0）、两圆相交取 A 边界上朝 B 圆心的点（距离平方 0）；
     *        相离时取两圆边界上相向的两个点，距离为 `|c_b - c_a| - r_a - r_b`
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Circle& circle_a, const Circle& circle_b) noexcept;

    /**
     *  @brief 两圆距离的平方
     *  @param circle_a 第一个圆
     *  @param circle_b 第二个圆
     *  @return `closest_points(circle_a, circle_b).distance_squared`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Circle& circle_a, const Circle& circle_b) noexcept;

    /**
     *  @brief 两圆的距离
     *  @param circle_a 第一个圆
     *  @param circle_b 第二个圆
     *  @return `sqrt(distance_squared(circle_a, circle_b))`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Circle& circle_a, const Circle& circle_b) noexcept;

    // ---------------------------------------------------------------- 圆 × 多边形
    /**
     *  @brief 圆（填充圆盘）与多边形的最近点对
     *  @param circle 圆
     *  @param polygon 多边形（填充区域，奇偶规则；只借用顶点）
     *  @return `point_a` 在圆上、`point_b` 在多边形上，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 复杂度 O(n)、多边形只扫描一趟：圆心在填充多边形内（奇偶规则）时取圆心；否则取多边形（含边界）
     *        上离圆心最近点 `q`，`|q - center| <= radius` 时取 `q`；否则取圆边界上朝 `q` 的点
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Circle& circle, const Polygon& polygon) noexcept;

    /**
     *  @brief 圆与多边形距离的平方
     *  @param circle 圆
     *  @param polygon 多边形
     *  @return `closest_points(circle, polygon).distance_squared`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Circle& circle, const Polygon& polygon) noexcept;

    /**
     *  @brief 圆与多边形的距离
     *  @param circle 圆
     *  @param polygon 多边形
     *  @return `sqrt(distance_squared(circle, polygon))`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Circle& circle, const Polygon& polygon) noexcept;

    // ---------------------------------------------------------------- 多边形 × 多边形
    /**
     *  @brief 两多边形的最近点对
     *  @param polygon_a 第一个多边形（填充区域，奇偶规则；只借用顶点）
     *  @param polygon_b 第二个多边形（填充区域，奇偶规则；只借用顶点）
     *  @return `point_a` 在 A 上、`point_b` 在 B 上，两侧参数均为 NaN；任一输入退化或非有限时五字段全 NaN
     *  @note 复杂度 O(n·m)、不分配：先做包含判定（A 的顶点在 B 内、再 B 的顶点在 A 内），否则按边下标升序
     *        扫描 n × m 条边对；距离平方降到 0 时提前结束
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Polygon& polygon_a, const Polygon& polygon_b) noexcept;

    /**
     *  @brief 两多边形距离的平方
     *  @param polygon_a 第一个多边形
     *  @param polygon_b 第二个多边形
     *  @return `closest_points(polygon_a, polygon_b).distance_squared`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Polygon& polygon_a, const Polygon& polygon_b) noexcept;

    /**
     *  @brief 两多边形的距离
     *  @param polygon_a 第一个多边形
     *  @param polygon_b 第二个多边形
     *  @return `sqrt(distance_squared(polygon_a, polygon_b))`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Polygon& polygon_a, const Polygon& polygon_b) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    /**
     *  @brief 两个 3D 图元的最近点对与距离（按值返回的小 POD）
     *  @note `point_a` / `point_b` 分别是第一个 / 第二个图元上的最近点见证，`distance_squared` 恒等于
     *        `|point_a - point_b|²`；`parameter_a` / `parameter_b` 是对应图元为 `Line` / `Ray` /
     *        `Segment` 时的规范参数，其余图元（`Plane` / `Triangle` / `AABB` / `OBB` / `Sphere`）为 NaN；
     *        重叠 / 相交时两侧见证统一构造为同一个公共点（`point_a == point_b`）、距离平方严格为 `0`；
     *        仅因容差内判为近重叠时该公共点可能落在两侧各自容差邻域内；退化 / 非有限输入时五个字段全为
     *        NaN。纯数据：无成员函数、平凡可拷贝、standard layout，紧凑无填充（两个 12 字节 `Position` +
     *        三个 4 字节标量，共 36 字节）
     */
    struct ProximityResult
    {
        Position point_a;
        Position point_b;
        float    distance_squared;
        float    parameter_a;
        float    parameter_b;
    };

    static_assert(std::is_trivially_copyable_v<ProximityResult> && std::is_standard_layout_v<ProximityResult>,
                  "ProximityResult 必须是平凡可拷贝的 standard layout 小 POD，否则按值传递与跨模块传递失效");

    // ---------------------------------------------------------------- 线性 × 线性
    /**
     *  @brief 两直线的最近点对
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，`parameter_a` / `parameter_b` 为各自规范参数；
     *          任一输入退化或非有限时五个字段全为 NaN
     *  @note 非平行时两直线异面也有唯一最小点对（最近点连线同时垂直于两条方向），相交时见证为该交点、
     *        距离平方为 0；平行判据 `|cross(d_a, d_b)| <= kGeometryRelativeEpsilon * |d_a| * |d_b|`
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept;

    /**
     *  @brief 两直线距离的平方
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @return `closest_points(line_a, line_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept;

    /**
     *  @brief 两直线的距离
     *  @param line_a 第一条直线（任意表示）
     *  @param line_b 第二条直线（任意表示）
     *  @return `sqrt(distance_squared(line_a, line_b))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructureA, LineDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructureA>& line_a, const Line<DataStructureB>& line_b) noexcept;

    /**
     *  @brief 直线与射线的最近点对
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @return `point_a` 在直线上、`point_b` 在射线上，`parameter_a` / `parameter_b` 为各自规范参数
     *          （`parameter_b >= 0`）；任一输入退化或非有限时五个字段全为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Ray& ray) noexcept;

    /**
     *  @brief 直线与射线距离的平方
     *  @param line 直线（任意表示）
     *  @param ray 射线
     *  @return `closest_points(line, ray).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Ray& ray) noexcept;

    /**
     *  @brief 直线与射线的距离
     *  @param line 直线（任意表示）
     *  @param ray 射线
     *  @return `sqrt(distance_squared(line, ray))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Ray& ray) noexcept;

    /**
     *  @brief 直线与线段的最近点对
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @return `point_a` 在直线上、`point_b` 在线段上，`parameter_b` 在 `[0, 1]` 内；退化或非有限时五字段全 NaN
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 直线与线段距离的平方
     *  @param line 直线（任意表示）
     *  @param segment 线段（任意表示）
     *  @return `closest_points(line, segment).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 直线与线段的距离
     *  @param line 直线（任意表示）
     *  @param segment 线段（任意表示）
     *  @return `sqrt(distance_squared(line, segment))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两射线的最近点对
     *  @param ray_a 第一条射线（参数域 `[0, +∞)`）
     *  @param ray_b 第二条射线（参数域 `[0, +∞)`）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均 `>= 0`；退化或非有限时五字段全 NaN
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray_a, const Ray& ray_b) noexcept;

    /**
     *  @brief 两射线距离的平方
     *  @param ray_a 第一条射线
     *  @param ray_b 第二条射线
     *  @return `closest_points(ray_a, ray_b).distance_squared`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray_a, const Ray& ray_b) noexcept;

    /**
     *  @brief 两射线的距离
     *  @param ray_a 第一条射线
     *  @param ray_b 第二条射线
     *  @return `sqrt(distance_squared(ray_a, ray_b))`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Ray& ray_a, const Ray& ray_b) noexcept;

    /**
     *  @brief 射线与线段的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @return `point_a` 在射线上、`point_b` 在线段上，`parameter_a >= 0`、`parameter_b` 在 `[0, 1]` 内；
     *          退化或非有限时五字段全 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 射线与线段距离的平方
     *  @param ray 射线
     *  @param segment 线段（任意表示）
     *  @return `closest_points(ray, segment).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 射线与线段的距离
     *  @param ray 射线
     *  @param segment 线段（任意表示）
     *  @return `sqrt(distance_squared(ray, segment))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 两线段的最近点对
     *  @param segment_a 第一条线段（任意表示，参数域 `[0, 1]`）
     *  @param segment_b 第二条线段（任意表示，参数域 `[0, 1]`）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均在 `[0, 1]` 内；退化或非有限时
     *          五字段全 NaN
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept;

    /**
     *  @brief 两线段距离的平方
     *  @param segment_a 第一条线段（任意表示）
     *  @param segment_b 第二条线段（任意表示）
     *  @return `closest_points(segment_a, segment_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept;

    /**
     *  @brief 两线段的距离
     *  @param segment_a 第一条线段（任意表示）
     *  @param segment_b 第二条线段（任意表示）
     *  @return `sqrt(distance_squared(segment_a, segment_b))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructureA, SegmentDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructureA>& segment_a, const Segment<DataStructureB>& segment_b) noexcept;

    // ---------------------------------------------------------------- 线性 × 平面
    /**
     *  @brief 直线与平面的最近点对
     *  @param line 直线（任意表示）
     *  @param plane 平面（任意表示，整张平面）
     *  @return `point_a` 在直线上、`point_b` 在平面上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     *  @note 与平面不平行时取交点参数（在定义域内则见证为交点、距离平方 0）；平行时距离处处相同，
     *        规范原点落在平面容差内（`contains`）则见证为该原点
     */
    template <LineDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Plane<PlaneDS>& plane) noexcept;

    /**
     *  @brief 直线与平面距离的平方
     *  @param line 直线（任意表示）
     *  @param plane 平面（任意表示）
     *  @return `closest_points(line, plane).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Plane<PlaneDS>& plane) noexcept;

    /**
     *  @brief 直线与平面的距离
     *  @param line 直线（任意表示）
     *  @param plane 平面（任意表示）
     *  @return `sqrt(distance_squared(line, plane))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Plane<PlaneDS>& plane) noexcept;

    /**
     *  @brief 射线与平面的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param plane 平面（任意表示，整张平面）
     *  @return `point_a` 在射线上、`point_b` 在平面上，`parameter_a >= 0`、`parameter_b` 为 NaN；退化或
     *          非有限时五字段全 NaN
     *  @note 交点参数落在 `[0, +∞)` 内时见证为交点；否则见证为射线原点或其平面投影（平行情形）
     */
    template <PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Plane<PlaneDS>& plane) noexcept;

    /**
     *  @brief 射线与平面距离的平方
     *  @param ray 射线
     *  @param plane 平面（任意表示）
     *  @return `closest_points(ray, plane).distance_squared`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Plane<PlaneDS>& plane) noexcept;

    /**
     *  @brief 射线与平面的距离
     *  @param ray 射线
     *  @param plane 平面（任意表示）
     *  @return `sqrt(distance_squared(ray, plane))`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Plane<PlaneDS>& plane) noexcept;

    /**
     *  @brief 线段与平面的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param plane 平面（任意表示，整张平面）
     *  @return `point_a` 在线段上、`point_b` 在平面上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     */
    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane) noexcept;

    /**
     *  @brief 线段与平面距离的平方
     *  @param segment 线段（任意表示）
     *  @param plane 平面（任意表示）
     *  @return `closest_points(segment, plane).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane) noexcept;

    /**
     *  @brief 线段与平面的距离
     *  @param segment 线段（任意表示）
     *  @param plane 平面（任意表示）
     *  @return `sqrt(distance_squared(segment, plane))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure, PlaneDataStructure PlaneDS>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Plane<PlaneDS>& plane) noexcept;

    // ---------------------------------------------------------------- 线性 × 三角形
    /**
     *  @brief 直线与三角形的最近点对
     *  @param line 直线（任意表示）
     *  @param triangle 三角形（任意表示，填充三角形面，含边界与平面容差）
     *  @return `point_a` 在直线上、`point_b` 在三角形上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     *  @note 规范原点在三角形内（`contains`）时取原点；否则先查线性穿过三角形平面的交点（在定义域内
     *        且在三角形内则见证为该交点为同一公共点），再枚举定义域端点与三条边对（边对交会时由线性 ×
     *        线性规则统一为同一公共点）
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 直线与三角形距离的平方
     *  @param line 直线（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `closest_points(line, triangle).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 直线与三角形的距离
     *  @param line 直线（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `sqrt(distance_squared(line, triangle))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 射线与三角形的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param triangle 三角形（任意表示，填充三角形面，含边界与平面容差）
     *  @return `point_a` 在射线上、`point_b` 在三角形上，`parameter_a >= 0`、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 射线与三角形距离的平方
     *  @param ray 射线
     *  @param triangle 三角形（任意表示）
     *  @return `closest_points(ray, triangle).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 射线与三角形的距离
     *  @param ray 射线
     *  @param triangle 三角形（任意表示）
     *  @return `sqrt(distance_squared(ray, triangle))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 线段与三角形的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param triangle 三角形（任意表示，填充三角形面，含边界与平面容差）
     *  @return `point_a` 在线段上、`point_b` 在三角形上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 线段与三角形距离的平方
     *  @param segment 线段（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `closest_points(segment, triangle).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 线段与三角形的距离
     *  @param segment 线段（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `sqrt(distance_squared(segment, triangle))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const Triangle<DataStructure>& triangle) noexcept;

    // ---------------------------------------------------------------- 线性 × AABB
    /**
     *  @brief 直线与 AABB 的最近点对
     *  @param line 直线（任意表示）
     *  @param box 包围盒（任意表示，填充实体）
     *  @return `point_a` 在直线上、`point_b` 在盒上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     *  @note 规范原点在盒内（`contains`）时取原点；否则在盒的局部坐标求解（相交取满足相交的最小参数，
     *        不相交取最小距离、并列取参数更小者）
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 直线与 AABB 距离的平方
     *  @param line 直线（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(line, box).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 直线与 AABB 的距离
     *  @param line 直线（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(line, box))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 射线与 AABB 的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param box 包围盒（任意表示，填充实体）
     *  @return `point_a` 在射线上、`point_b` 在盒上，`parameter_a >= 0`、`parameter_b` 为 NaN；退化或
     *          非有限时五字段全 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 射线与 AABB 距离的平方
     *  @param ray 射线
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(ray, box).distance_squared`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 射线与 AABB 的距离
     *  @param ray 射线
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(ray, box))`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 线段与 AABB 的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param box 包围盒（任意表示，填充实体）
     *  @return `point_a` 在线段上、`point_b` 在盒上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 线段与 AABB 距离的平方
     *  @param segment 线段（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(segment, box).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 线段与 AABB 的距离
     *  @param segment 线段（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(segment, box))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const AABB<DataStructure>& box) noexcept;

    // ---------------------------------------------------------------- 线性 × OBB
    /**
     *  @brief 直线与 OBB 的最近点对
     *  @param line 直线（任意表示）
     *  @param obb 有向包围盒（任意表示，填充实体）
     *  @return `point_a` 在直线上、`point_b` 在盒上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     *  @note 朝向四元数只转换一次（`Detail::obb3_axes`），原点 / 方向换算到局部坐标后走与 `AABB` 相同的
     *        局部盒求解；轴正交单位与半尺寸非负是调用方前提（见 `OBB` 数据头）
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 直线与 OBB 距离的平方
     *  @param line 直线（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(line, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 直线与 OBB 的距离
     *  @param line 直线（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(line, obb))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure LineDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<LineDS>& line, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 射线与 OBB 的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param obb 有向包围盒（任意表示，填充实体）
     *  @return `point_a` 在射线上、`point_b` 在盒上，`parameter_a >= 0`、`parameter_b` 为 NaN；退化或
     *          非有限时五字段全 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 射线与 OBB 距离的平方
     *  @param ray 射线
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(ray, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 射线与 OBB 的距离
     *  @param ray 射线
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(ray, obb))`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 线段与 OBB 的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param obb 有向包围盒（任意表示，填充实体）
     *  @return `point_a` 在线段上、`point_b` 在盒上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 线段与 OBB 距离的平方
     *  @param segment 线段（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(segment, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 线段与 OBB 的距离
     *  @param segment 线段（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(segment, obb))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure SegmentDS, OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<SegmentDS>& segment, const OBB<DataStructure>& obb) noexcept;

    // ---------------------------------------------------------------- 线性 × 球
    /**
     *  @brief 直线与球（填充球）的最近点对
     *  @param line 直线（任意表示）
     *  @param sphere 球
     *  @return `point_a` 在直线上、`point_b` 在球上，`parameter_a` 为直线规范参数、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     *  @note 取直线上离球心最近点 `q`；`|q - center| <= radius`（精确判据）时取 `q`，否则取球面上朝 `q` 的点
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Line<DataStructure>& line, const Sphere& sphere) noexcept;

    /**
     *  @brief 直线与球距离的平方
     *  @param line 直线（任意表示）
     *  @param sphere 球
     *  @return `closest_points(line, sphere).distance_squared`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Line<DataStructure>& line, const Sphere& sphere) noexcept;

    /**
     *  @brief 直线与球的距离
     *  @param line 直线（任意表示）
     *  @param sphere 球
     *  @return `sqrt(distance_squared(line, sphere))`；退化或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Line<DataStructure>& line, const Sphere& sphere) noexcept;

    /**
     *  @brief 射线与球（填充球）的最近点对
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @param sphere 球
     *  @return `point_a` 在射线上、`point_b` 在球上，`parameter_a >= 0`、`parameter_b` 为 NaN；退化或
     *          非有限时五字段全 NaN
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Ray& ray, const Sphere& sphere) noexcept;

    /**
     *  @brief 射线与球距离的平方
     *  @param ray 射线
     *  @param sphere 球
     *  @return `closest_points(ray, sphere).distance_squared`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Ray& ray, const Sphere& sphere) noexcept;

    /**
     *  @brief 射线与球的距离
     *  @param ray 射线
     *  @param sphere 球
     *  @return `sqrt(distance_squared(ray, sphere))`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Ray& ray, const Sphere& sphere) noexcept;

    /**
     *  @brief 线段与球（填充球）的最近点对
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @param sphere 球
     *  @return `point_a` 在线段上、`point_b` 在球上，`parameter_a` 在 `[0, 1]` 内、`parameter_b` 为 NaN；
     *          退化或非有限时五字段全 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Segment<DataStructure>& segment, const Sphere& sphere) noexcept;

    /**
     *  @brief 线段与球距离的平方
     *  @param segment 线段（任意表示）
     *  @param sphere 球
     *  @return `closest_points(segment, sphere).distance_squared`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Segment<DataStructure>& segment, const Sphere& sphere) noexcept;

    /**
     *  @brief 线段与球的距离
     *  @param segment 线段（任意表示）
     *  @param sphere 球
     *  @return `sqrt(distance_squared(segment, sphere))`；退化或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Segment<DataStructure>& segment, const Sphere& sphere) noexcept;

    // ---------------------------------------------------------------- 平面 × 平面
    /**
     *  @brief 两平面的最近点对
     *  @param plane_a 第一个平面（任意表示）
     *  @param plane_b 第二个平面（任意表示）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 非平行时两平面必相交于一条直线（见证为交线上离原点最近的点为同一公共点、距离平方 0）；
     *        平行时平面 A 上离原点最近点落在平面 B 容差内（`contains`，含重合）时取该点为同一公共点，
     *        否则见证为该点与其在平面 B 上的投影，距离为两平面间距
     */
    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept;

    /**
     *  @brief 两平面距离的平方
     *  @param plane_a 第一个平面（任意表示）
     *  @param plane_b 第二个平面（任意表示）
     *  @return `closest_points(plane_a, plane_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept;

    /**
     *  @brief 两平面的距离
     *  @param plane_a 第一个平面（任意表示）
     *  @param plane_b 第二个平面（任意表示）
     *  @return `sqrt(distance_squared(plane_a, plane_b))`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure DataStructureA, PlaneDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Plane<DataStructureA>& plane_a, const Plane<DataStructureB>& plane_b) noexcept;

    // ---------------------------------------------------------------- 平面 × 三角形 / AABB / OBB
    /**
     *  @brief 平面与三角形的最近点对
     *  @param plane 平面（任意表示，整张平面）
     *  @param triangle 三角形（任意表示，填充三角形面，含边界与平面容差）
     *  @return `point_a` 在平面上、`point_b` 在三角形上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 顶点容差命中（`contains`）为同一公共点 → 边跨越扫描的穿越点为同一公共点 → 带符号距离绝对值
     *        最小的顶点与其平面投影
     */
    template <PlaneDataStructure PlaneDS, TriangleDataStructure TriangleDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<PlaneDS>& plane, const Triangle<TriangleDS>& triangle) noexcept;

    /**
     *  @brief 平面与三角形距离的平方
     *  @param plane 平面（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `closest_points(plane, triangle).distance_squared`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure PlaneDS, TriangleDataStructure TriangleDS>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<PlaneDS>& plane, const Triangle<TriangleDS>& triangle) noexcept;

    /**
     *  @brief 平面与三角形的距离
     *  @param plane 平面（任意表示）
     *  @param triangle 三角形（任意表示）
     *  @return `sqrt(distance_squared(plane, triangle))`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure PlaneDS, TriangleDataStructure TriangleDS>
    ID_FORCEINLINE constexpr float distance(const Plane<PlaneDS>& plane, const Triangle<TriangleDS>& triangle) noexcept;

    /**
     *  @brief 平面与 AABB 的最近点对
     *  @param plane 平面（任意表示，整张平面）
     *  @param box 包围盒（任意表示，填充实体）
     *  @return `point_a` 在平面上、`point_b` 在盒上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 规则同平面 × 三角形：8 个角点容差命中（下标升序）→ 12 条边跨越扫描 → 最近角点与其平面投影
     */
    template <PlaneDataStructure PlaneDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<PlaneDS>& plane, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 平面与 AABB 距离的平方
     *  @param plane 平面（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(plane, box).distance_squared`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure PlaneDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<PlaneDS>& plane, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 平面与 AABB 的距离
     *  @param plane 平面（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(plane, box))`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure PlaneDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance(const Plane<PlaneDS>& plane, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 平面与 OBB 的最近点对
     *  @param plane 平面（任意表示，整张平面）
     *  @param obb 有向包围盒（任意表示，填充实体）
     *  @return `point_a` 在平面上、`point_b` 在盒上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 规则同平面 × AABB；朝向四元数只转换一次；轴正交单位与半尺寸非负是调用方前提
     */
    template <PlaneDataStructure PlaneDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<PlaneDS>& plane, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief 平面与 OBB 距离的平方
     *  @param plane 平面（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(plane, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure PlaneDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<PlaneDS>& plane, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief 平面与 OBB 的距离
     *  @param plane 平面（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(plane, obb))`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure PlaneDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const Plane<PlaneDS>& plane, const OBB<OBBDS>& obb) noexcept;

    // ---------------------------------------------------------------- 平面 × 球
    /**
     *  @brief 平面与球（填充球）的最近点对
     *  @param plane 平面（任意表示）
     *  @param sphere 球
     *  @return `point_a` 在平面上、`point_b` 在球上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 取球心在平面上的投影 `q`；`|q - center| <= radius`（精确判据）或球心落在平面容差内
     *        （`contains`）时取 `q` 为同一公共点；否则取 `q` 与球面上朝 `q` 的点
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Plane<DataStructure>& plane, const Sphere& sphere) noexcept;

    /**
     *  @brief 平面与球距离的平方
     *  @param plane 平面（任意表示）
     *  @param sphere 球
     *  @return `closest_points(plane, sphere).distance_squared`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Plane<DataStructure>& plane, const Sphere& sphere) noexcept;

    /**
     *  @brief 平面与球的距离
     *  @param plane 平面（任意表示）
     *  @param sphere 球
     *  @return `sqrt(distance_squared(plane, sphere))`；退化或非有限输入为 NaN
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Plane<DataStructure>& plane, const Sphere& sphere) noexcept;

    // ---------------------------------------------------------------- 三角形 × 三角形 / AABB / OBB
    /**
     *  @brief 两三角形的最近点对
     *  @param triangle_a 第一个三角形（任意表示，填充三角形面，含边界与平面容差）
     *  @param triangle_b 第二个三角形（任意表示，填充三角形面，含边界与平面容差）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 顶点包含（`contains`，下标升序）→ 顶点到对方区域的最近点 → 3x3 边对（边下标升序）覆盖顶点 /
     *        边 / 面内特征与平行面最近点对；候选仍为正时做 11 轴 SAT 加共面 6 个面内边法向补充轴，
     *        重叠时返回同一公共见证点（非共面取两平面交线上区间重叠中点，共面取裁切多边形平均值）
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept;

    /**
     *  @brief 两三角形距离的平方
     *  @param triangle_a 第一个三角形（任意表示）
     *  @param triangle_b 第二个三角形（任意表示）
     *  @return `closest_points(triangle_a, triangle_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept;

    /**
     *  @brief 两三角形的距离
     *  @param triangle_a 第一个三角形（任意表示）
     *  @param triangle_b 第二个三角形（任意表示）
     *  @return `sqrt(distance_squared(triangle_a, triangle_b))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructureA, TriangleDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructureA>& triangle_a, const Triangle<DataStructureB>& triangle_b) noexcept;

    /**
     *  @brief 三角形与 AABB 的最近点对
     *  @param triangle 三角形（任意表示，填充三角形面，含边界与平面容差）
     *  @param box 包围盒（任意表示，填充实体）
     *  @return `point_a` 在三角形上、`point_b` 在盒上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 顶点包含（`contains`）→ 3 个三角形顶点到盒、8 个盒角点到三角形的最近点 → 3x12 边对扫描；
     *        候选仍为正时做 13 轴 SAT（盒 3 轴 + 三角形法向 + 3×3 边×盒轴）并在重叠时返回同一公共见证点
     *        （三角形裁切到盒的容差扩张局部半空间所得多边形的平均值）
     */
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 三角形与 AABB 距离的平方
     *  @param triangle 三角形（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(triangle, box).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 三角形与 AABB 的距离
     *  @param triangle 三角形（任意表示）
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(triangle, box))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure TriangleDS, AABBDataStructure AABBDS>
    ID_FORCEINLINE constexpr float distance(const Triangle<TriangleDS>& triangle, const AABB<AABBDS>& box) noexcept;

    /**
     *  @brief 三角形与 OBB 的最近点对
     *  @param triangle 三角形（任意表示，填充三角形面，含边界与平面容差）
     *  @param obb 有向包围盒（任意表示，填充实体）
     *  @return `point_a` 在三角形上、`point_b` 在盒上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 规则同三角形 × AABB（含 13 轴 SAT 与重叠公共见证）；`OBB` 的朝向四元数只转换一次
     *        （顶点与边只展开一次）
     */
    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief 三角形与 OBB 距离的平方
     *  @param triangle 三角形（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(triangle, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief 三角形与 OBB 的距离
     *  @param triangle 三角形（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(triangle, obb))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure TriangleDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const Triangle<TriangleDS>& triangle, const OBB<OBBDS>& obb) noexcept;

    // ---------------------------------------------------------------- 三角形 × 球
    /**
     *  @brief 三角形与球（填充球）的最近点对
     *  @param triangle 三角形（任意表示，填充三角形面，含边界与平面容差）
     *  @param sphere 球
     *  @return `point_a` 在三角形上、`point_b` 在球上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 只做 1 次三角形最近点查询 `q`；`|center - q|` 在三角形 `contains` 容差内时取球心为同一公共点；
     *        否则 `|q - center| <= radius`（精确判据）时取 `q` 为同一公共点，否则取 `q` 与球面上朝 `q` 的点
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Triangle<DataStructure>& triangle, const Sphere& sphere) noexcept;

    /**
     *  @brief 三角形与球距离的平方
     *  @param triangle 三角形（任意表示）
     *  @param sphere 球
     *  @return `closest_points(triangle, sphere).distance_squared`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Triangle<DataStructure>& triangle, const Sphere& sphere) noexcept;

    /**
     *  @brief 三角形与球的距离
     *  @param triangle 三角形（任意表示）
     *  @param sphere 球
     *  @return `sqrt(distance_squared(triangle, sphere))`；退化或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Triangle<DataStructure>& triangle, const Sphere& sphere) noexcept;

    // ---------------------------------------------------------------- AABB × AABB / OBB / 球
    /**
     *  @brief 两 AABB 的最近点对（逐轴解析，不做顶点 / 边对扫描）
     *  @param box_a 第一个包围盒（任意表示）
     *  @param box_b 第二个包围盒（任意表示）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 逐轴独立：重叠（含相切）取重叠区间下界并令两侧同坐标；分离取各自朝向对方的边界坐标
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief 两 AABB 距离的平方
     *  @param box_a 第一个包围盒（任意表示）
     *  @param box_b 第二个包围盒（任意表示）
     *  @return `closest_points(box_a, box_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief 两 AABB 的距离
     *  @param box_a 第一个包围盒（任意表示）
     *  @param box_b 第二个包围盒（任意表示）
     *  @return `sqrt(distance_squared(box_a, box_b))`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructureA, AABBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructureA>& box_a, const AABB<DataStructureB>& box_b) noexcept;

    /**
     *  @brief AABB 与 OBB 的最近点对
     *  @param box 包围盒（任意表示，填充实体）
     *  @param obb 有向包围盒（任意表示，填充实体）
     *  @return `point_a` 在 `box` 上、`point_b` 在 `obb` 上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 顶点包含（`contains`）→ 8 x 2 个顶点到对方区域的最近点 → 12 x 12 边对扫描；候选仍为正时
     *        做 15 轴 SAT（两盒各 3 轴 + 3×3 轴叉积）并在重叠时返回同一公共见证点；`OBB` 的顶点与边只
     *        展开一次（朝向四元数只转换一次）
     */
    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief AABB 与 OBB 距离的平方
     *  @param box 包围盒（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(box, obb).distance_squared`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief AABB 与 OBB 的距离
     *  @param box 包围盒（任意表示）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(box, obb))`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure AABBDS, OBBDataStructure OBBDS>
    ID_FORCEINLINE constexpr float distance(const AABB<AABBDS>& box, const OBB<OBBDS>& obb) noexcept;

    /**
     *  @brief AABB 与球（填充球）的最近点对
     *  @param box 包围盒（任意表示，填充实体）
     *  @param sphere 球
     *  @return `point_a` 在盒上、`point_b` 在球上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const AABB<DataStructure>& box, const Sphere& sphere) noexcept;

    /**
     *  @brief AABB 与球距离的平方
     *  @param box 包围盒（任意表示）
     *  @param sphere 球
     *  @return `closest_points(box, sphere).distance_squared`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const AABB<DataStructure>& box, const Sphere& sphere) noexcept;

    /**
     *  @brief AABB 与球的距离
     *  @param box 包围盒（任意表示）
     *  @param sphere 球
     *  @return `sqrt(distance_squared(box, sphere))`；退化或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const AABB<DataStructure>& box, const Sphere& sphere) noexcept;

    // ---------------------------------------------------------------- OBB × OBB / 球
    /**
     *  @brief 两 OBB 的最近点对
     *  @param obb_a 第一个有向包围盒（任意表示，填充实体）
     *  @param obb_b 第二个有向包围盒（任意表示，填充实体）
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     *  @note 规则同 AABB × OBB（顶点包含 + 顶点到对方 + 12 x 12 边对 + 15 轴 SAT 与重叠公共见证）；
     *        两侧朝向四元数各只转换一次
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept;

    /**
     *  @brief 两 OBB 距离的平方
     *  @param obb_a 第一个有向包围盒（任意表示）
     *  @param obb_b 第二个有向包围盒（任意表示）
     *  @return `closest_points(obb_a, obb_b).distance_squared`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept;

    /**
     *  @brief 两 OBB 的距离
     *  @param obb_a 第一个有向包围盒（任意表示）
     *  @param obb_b 第二个有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(obb_a, obb_b))`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructureA, OBBDataStructure DataStructureB>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructureA>& obb_a, const OBB<DataStructureB>& obb_b) noexcept;

    /**
     *  @brief OBB 与球（填充球）的最近点对
     *  @param obb 有向包围盒（任意表示，填充实体）
     *  @param sphere 球
     *  @return `point_a` 在盒上、`point_b` 在球上，两侧参数均为 NaN；退化或非有限时五字段全 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const OBB<DataStructure>& obb, const Sphere& sphere) noexcept;

    /**
     *  @brief OBB 与球距离的平方
     *  @param obb 有向包围盒（任意表示）
     *  @param sphere 球
     *  @return `closest_points(obb, sphere).distance_squared`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const OBB<DataStructure>& obb, const Sphere& sphere) noexcept;

    /**
     *  @brief OBB 与球的距离
     *  @param obb 有向包围盒（任意表示）
     *  @param sphere 球
     *  @return `sqrt(distance_squared(obb, sphere))`；退化或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const OBB<DataStructure>& obb, const Sphere& sphere) noexcept;

    // ---------------------------------------------------------------- 球 × 球
    /**
     *  @brief 两球（填充球）的最近点对（解析式）
     *  @param sphere_a 第一个球
     *  @param sphere_b 第二个球
     *  @return `point_a` / `point_b` 为各自上的最近点见证，两侧参数均为 NaN；任一输入退化（`!(radius > 0)`
     *          或非有限分量）时五个字段全为 NaN
     *  @note 两球心逐位重合时取 A 球心；否则 B 球心在 A 内取 B 球心、A 球心在 B 内取 A 球心、两球相交取
     *        A 球面上朝 B 球心的点；相离时取两球面上相向的两个点，距离为 `|c_b - c_a| - r_a - r_b`
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Sphere& sphere_a, const Sphere& sphere_b) noexcept;

    /**
     *  @brief 两球距离的平方
     *  @param sphere_a 第一个球
     *  @param sphere_b 第二个球
     *  @return `closest_points(sphere_a, sphere_b).distance_squared`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Sphere& sphere_a, const Sphere& sphere_b) noexcept;

    /**
     *  @brief 两球的距离
     *  @param sphere_a 第一个球
     *  @param sphere_b 第二个球
     *  @return `sqrt(distance_squared(sphere_a, sphere_b))`；退化或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Sphere& sphere_a, const Sphere& sphere_b) noexcept;

    // ---------------------------------------------------------------- 视锥 × 线性
    /**
     *  @brief 视锥体与直线的最近点对
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param line 直线（任意表示，参数域 `(-∞, +∞)`）
     *  @return `point_a` 在视锥上、`point_b` 在直线上，`parameter_a` 为 NaN、`parameter_b` 为直线的规范参数；
     *          视锥退化 / 无界、直线退化或非有限时五字段全 NaN
     *  @note 直线与视锥相交（六半空间裁剪区间非空，容差内相切算相交）时取区间内最靠近参数 `0` 的点作为
     *        同一公共见证点（`distance_squared` 为 `0`）；否则枚举候选：视锥顶点投到直线、直线上到各面的
     *        驻点投影（投影点落在视锥内时有效）、视锥棱与直线的最近点对（边下标升序）；严格更小时替换、
     *        并列保留先枚举到的候选；`tol = geometry_tolerance(scale)`，`scale` 取六平面 `normal` / `point`
     *        与直线原点 / 方向全部分量绝对值最大者
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 视锥体与直线距离的平方
     *  @param frustum 视锥体（区域须有界）
     *  @param line 直线（任意表示）
     *  @return `closest_points(frustum, line).distance_squared`；退化 / 无界或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 视锥体与直线的距离
     *  @param frustum 视锥体（区域须有界）
     *  @param line 直线（任意表示）
     *  @return `sqrt(distance_squared(frustum, line))`；退化 / 无界或非有限输入为 NaN
     */
    template <LineDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Line<DataStructure>& line) noexcept;

    /**
     *  @brief 视锥体与射线的最近点对
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param ray 射线（参数域 `[0, +∞)`）
     *  @return `point_a` 在视锥上、`point_b` 在射线上，`parameter_a` 为 NaN、`parameter_b` 为射线规范参数
     *          （`>= 0`）；失败语义同 `closest_points(Frustum, Line)`
     *  @note 相交时取裁剪区间内最靠近参数 `0` 的点（即射线进入点为 `t_near`）；否则除直线那一套候选外
     *        还加入有限定义域端点 `t = 0` 到视锥的最近点；`tol` 与 `scale` 构成同 `closest_points(Frustum, Line)`
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Ray& ray) noexcept;

    /**
     *  @brief 视锥体与射线距离的平方
     *  @param frustum 视锥体（区域须有界）
     *  @param ray 射线
     *  @return `closest_points(frustum, ray).distance_squared`；退化 / 无界或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Ray& ray) noexcept;

    /**
     *  @brief 视锥体与射线的距离
     *  @param frustum 视锥体（区域须有界）
     *  @param ray 射线
     *  @return `sqrt(distance_squared(frustum, ray))`；退化 / 无界或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Ray& ray) noexcept;

    /**
     *  @brief 视锥体与线段的最近点对
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param segment 线段（任意表示，参数域 `[0, 1]`）
     *  @return `point_a` 在视锥上、`point_b` 在线段上，`parameter_a` 为 NaN、`parameter_b` 为线段规范参数
     *          （`[0, 1]`）；失败语义同 `closest_points(Frustum, Line)`
     *  @note 候选除直线那一套外还加入两个有限定义域端点（`t = 0` 与 `t = 1`）到视锥的最近点；`tol` 与
     *        `scale` 构成同 `closest_points(Frustum, Line)`
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 视锥体与线段距离的平方
     *  @param frustum 视锥体（区域须有界）
     *  @param segment 线段（任意表示）
     *  @return `closest_points(frustum, segment).distance_squared`；退化 / 无界或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Segment<DataStructure>& segment) noexcept;

    /**
     *  @brief 视锥体与线段的距离
     *  @param frustum 视锥体（区域须有界）
     *  @param segment 线段（任意表示）
     *  @return `sqrt(distance_squared(frustum, segment))`；退化 / 无界或非有限输入为 NaN
     */
    template <SegmentDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Segment<DataStructure>& segment) noexcept;

    // ---------------------------------------------------------------- 视锥 × 平面
    /**
     *  @brief 视锥体与平面的最近点对
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param plane 平面（任意表示）
     *  @return `point_a` 在视锥上、`point_b` 在平面上，`parameter_a` / `parameter_b` 均为 NaN；
     *          视锥退化 / 无界、平面退化或非有限时五字段全 NaN
     *  @note 平面带符号距离在凸多面体上的极值取在顶点上；极值区间与 `[-tol, tol]` 相交即重叠：公共见证取
     *        「顶点字典序首个满足 `|signed_distance| <= tol` 的顶点」，均不满足时取最小 / 最大带符号距离
     *        顶点连线上按 `min / (min - max)` 插值出平面上的点（该点在凸视锥内）；不重叠时见证为极值顶点
     *        与其平面投影（`closest_point(plane, vertex)`）；`tol` 与 `scale` 构成同 `closest_points(Frustum, Line)`
     *        （另一侧取平面的 `normal` 与 `point` 或 `offset`）
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 视锥体与平面距离的平方
     *  @param frustum 视锥体（区域须有界）
     *  @param plane 平面（任意表示）
     *  @return `closest_points(frustum, plane).distance_squared`；退化 / 无界或非有限输入为 NaN
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Plane<DataStructure>& plane) noexcept;

    /**
     *  @brief 视锥体与平面的距离
     *  @param frustum 视锥体（区域须有界）
     *  @param plane 平面（任意表示）
     *  @return `sqrt(distance_squared(frustum, plane))`；退化 / 无界或非有限输入为 NaN
     */
    template <PlaneDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Plane<DataStructure>& plane) noexcept;

    // ---------------------------------------------------------------- 视锥 × 三角形 / AABB / OBB
    /**
     *  @brief 视锥体与三角形的最近点对
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param triangle 三角形（任意表示，填充区域含边界）
     *  @return `point_a` 在视锥上、`point_b` 在三角形上，`parameter_a` / `parameter_b` 均为 NaN；
     *          视锥退化 / 无界、三角形退化或非有限时五字段全 NaN
     *  @note 两侧都枚举凸多面体特征（视锥顶点 / 棱、3 顶点 / 3 棱），按固定顺序枚举候选：① 视锥顶点到
     *        三角形的最近点、② 三角形顶点到视锥的最近点、③ 棱对棱、④ 一条棱划入对方半空间的穿越点；
     *        严格更小时替换、并列保留先枚举到的候选，距离平方降到 0 时提前结束；相交 / 包含时两侧见证为
     *        同一公共点（`distance_squared` 为 `0`）；边对扫描上限 `15 × 3 = 45`；`tol` 与 `scale` 构成同
     *        `closest_points(Frustum, Line)`（另一侧取三个顶点分量）
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 视锥体与三角形距离的平方
     *  @param frustum 视锥体（区域须有界）
     *  @param triangle 三角形（任意表示）
     *  @return `closest_points(frustum, triangle).distance_squared`；退化 / 无界或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 视锥体与三角形的距离
     *  @param frustum 视锥体（区域须有界）
     *  @param triangle 三角形（任意表示）
     *  @return `sqrt(distance_squared(frustum, triangle))`；退化 / 无界或非有限输入为 NaN
     */
    template <TriangleDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Triangle<DataStructure>& triangle) noexcept;

    /**
     *  @brief 视锥体与 AABB 的最近点对
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param box 包围盒（任意表示，填充实体）
     *  @return `point_a` 在视锥上、`point_b` 在盒上，`parameter_a` / `parameter_b` 均为 NaN；
     *          视锥退化 / 无界、盒退化或非有限时五字段全 NaN
     *  @note 候选规则同 `closest_points(Frustum, Triangle)`（另一侧为 8 顶点 / 12 棱，边对上限 `15 × 12 = 180`）；
     *        `tol` 与 `scale` 构成同 `closest_points(Frustum, Line)`（另一侧取盒换算后的 `min` / `max`）
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 视锥体与 AABB 距离的平方
     *  @param frustum 视锥体（区域须有界）
     *  @param box 包围盒（任意表示）
     *  @return `closest_points(frustum, box).distance_squared`；退化 / 无界或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 视锥体与 AABB 的距离
     *  @param frustum 视锥体（区域须有界）
     *  @param box 包围盒（任意表示）
     *  @return `sqrt(distance_squared(frustum, box))`；退化 / 无界或非有限输入为 NaN
     */
    template <AABBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const AABB<DataStructure>& box) noexcept;

    /**
     *  @brief 视锥体与 OBB 的最近点对
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param obb 有向包围盒（任意表示，填充实体）
     *  @return `point_a` 在视锥上、`point_b` 在盒上，`parameter_a` / `parameter_b` 均为 NaN；
     *          视锥退化 / 无界、盒退化或非有限时五字段全 NaN
     *  @note 候选规则同 `closest_points(Frustum, Triangle)`；`OBB` 的朝向四元数只转换一次（局部标架）；
     *        `tol` 与 `scale` 构成同 `closest_points(Frustum, Line)`（另一侧取中心 / 半尺寸 / 朝向分量）
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 视锥体与 OBB 距离的平方
     *  @param frustum 视锥体（区域须有界）
     *  @param obb 有向包围盒（任意表示）
     *  @return `closest_points(frustum, obb).distance_squared`；退化 / 无界或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const OBB<DataStructure>& obb) noexcept;

    /**
     *  @brief 视锥体与 OBB 的距离
     *  @param frustum 视锥体（区域须有界）
     *  @param obb 有向包围盒（任意表示）
     *  @return `sqrt(distance_squared(frustum, obb))`；退化 / 无界或非有限输入为 NaN
     */
    template <OBBDataStructure DataStructure>
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const OBB<DataStructure>& obb) noexcept;

    // ---------------------------------------------------------------- 视锥 × 球
    /**
     *  @brief 视锥体与球（填充球）的最近点对
     *  @param frustum 视锥体（六平面法向指向内部，区域须有界）
     *  @param sphere 球
     *  @return `point_a` 在视锥上、`point_b` 在球上，`parameter_a` / `parameter_b` 均为 NaN；
     *          视锥退化 / 无界、球退化或非有限时五字段全 NaN
     *  @note 球心落在视锥容差内（`contains`）时取球心为同一公共点；否则取视锥上离球心最近点 `q`：
     *        `|q - center| <= radius`（精确判据）时取 `q` 为同一公共点，否则 `point_a = q`、`point_b` 取
     *        球面上朝 `q` 的点
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum, const Sphere& sphere) noexcept;

    /**
     *  @brief 视锥体与球距离的平方
     *  @param frustum 视锥体（区域须有界）
     *  @param sphere 球
     *  @return `closest_points(frustum, sphere).distance_squared`；退化 / 无界或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum, const Sphere& sphere) noexcept;

    /**
     *  @brief 视锥体与球的距离
     *  @param frustum 视锥体（区域须有界）
     *  @param sphere 球
     *  @return `sqrt(distance_squared(frustum, sphere))`；退化 / 无界或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum, const Sphere& sphere) noexcept;

    // ---------------------------------------------------------------- 视锥 × 视锥
    /**
     *  @brief 两视锥体（两凸多面体区域）的最近点对
     *  @param frustum_a 第一个视锥体（六平面法向指向内部，区域须有界）
     *  @param frustum_b 第二个视锥体（同上）
     *  @return `point_a` 在 `frustum_a` 上、`point_b` 在 `frustum_b` 上，`parameter_a` / `parameter_b` 均为 NaN；
     *          任一侧退化 / 无界或非有限时五字段全 NaN
     *  @note 两侧各枚举顶点（上限 20）与棱（上限 15），按固定顺序枚举候选：① A 顶点到 B 的最近点、
     *        ② B 顶点到 A 的最近点、③ 棱对棱（上限 `15 × 15 = 225`）、④ 一条棱划入另一侧半空间的穿越点；
     *        严格更小时替换、并列保留先枚举到的候选，距离平方降到 0 时提前结束；重叠时两侧见证为同一
     *        公共点；`tol` 与 `scale` 构成同 `closest_points(Frustum, Line)`（另一侧为另一组六平面）
     */
    ID_FORCEINLINE constexpr ProximityResult closest_points(const Frustum& frustum_a, const Frustum& frustum_b) noexcept;

    /**
     *  @brief 两视锥体距离的平方
     *  @param frustum_a 第一个视锥体（区域须有界）
     *  @param frustum_b 第二个视锥体（区域须有界）
     *  @return `closest_points(frustum_a, frustum_b).distance_squared`；退化 / 无界或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance_squared(const Frustum& frustum_a, const Frustum& frustum_b) noexcept;

    /**
     *  @brief 两视锥体的距离
     *  @param frustum_a 第一个视锥体（区域须有界）
     *  @param frustum_b 第二个视锥体（区域须有界）
     *  @return `sqrt(distance_squared(frustum_a, frustum_b))`；退化 / 无界或非有限输入为 NaN
     */
    ID_FORCEINLINE constexpr float distance(const Frustum& frustum_a, const Frustum& frustum_b) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/ProximityCalcImpl.hpp"
