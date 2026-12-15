# IDMath

数学库插件。命名空间 `ID::Math`，交付形态 `STATIC`，无第三方依赖。

- 插件版本 `0.7.0`；接口版本 `7`
- 依赖：无第三方依赖与上游插件（`plugin_config.json` 的 `dependencies` / `vendor_dirs` / `shared_vendors` 均为空）；`common_headers` 为 `Core/Core.hpp`（`ID_FORCEINLINE` 等公共宏来自 Common）
- 构建入口：本目录的 CMake 普通库目标 `IDMath`，`cxx_std_20`
- 交付内容：`include/`（公开头：类型、模板、`constexpr` 实现）、`src/`（非 `constexpr` 实现与显式实例化）、构建清单与本文件

## 1. 能力概述

| 能力 | 说明 |
| --- | --- |
| 向量 | `Vector<T, N>`：任意维度，`Vec2/Vec3/Vec4` 与 `Vec2d/Vec3d/Vec4d`；点积、叉积、长度、单位化（含零安全版本）、逐分量与标量运算 |
| 矩阵 | `Matrix<T, R, C>`：任意行列，`Mat2/Mat3/Mat4` 与 double 版本；乘法（矩阵、向量）、转置、行列式、求逆（含失败通道） |
| 四元数 | `Quaternion<T>`：轴角 / 欧拉角构造、Hamilton 积、旋转向量、导出 3x3 / 4x4 旋转矩阵、`nlerp` / `slerp` |
| 几何位置 | `Geometry2D::Position` / `Geometry3D::Position`：与位移在类型上区分的点，带点 + 位移、点 − 点、`distance`、`lerp` |
| 坐标系与变换 | `Geometry3D::Coordinate` 刚体标架（点 / 方向往返、组合、插值、`forward`/`up` 构造）、`Calculation/MatrixCalc.hpp` 的 `translation` / `scaling` / `rotation_*_radians` / `is_affine` / 齐次点 / 方向 / 法线变换 |
| 几何图元 | 数据表示 + `convert_structure` 结构转换：2D 有 `Line`（两点 / 点 + 方向 / 点 + 法向）、`Triangle`、`AABB`、`OBB`、`Circle`、`Polygon`（`std::span` 非拥有视图）；3D 有 `Line`、`Plane`（点 + 法向 / 法向 + 偏移）、`Triangle`、`AABB`、`OBB`（轴表示 / 朝向四元数表示）、`Sphere`、`Frustum`（六平面）；2D 与 3D 同概念共享一份 `XxxCalc` / `XxxCalcImpl` |
| 图元运算 | 容差口径 `Calculation/Geometry/GeometryTolerance.hpp`；逐图元的退化判定 `is_degenerate`、包围盒 `bounds_of`、包含 `contains`、最近点 `closest_point`、`distance_squared` / `distance`，三角形的 `area` / `barycentric`（3D 另有 `triangle_normal`）与多边形的 `area` |
| 图元相交 | `Calculation/Geometry/IntersectCalc.hpp`：2D 线性图元（`Line` / `Ray` / `Segment`）两两求唯一交点、线性图元×`Circle` 参数区间、`Circle`×`Circle` 交点，`AABB`×`AABB` / `OBB`×`OBB` / `Triangle`×`Triangle` 区域重叠 SAT；3D 线性图元×`Plane` / `Triangle` / `AABB` / `OBB` / `Sphere`，`AABB`×`AABB` / `OBB`×`OBB` / `Sphere`×`Sphere` / `AABB` / `OBB` / `Plane`、`Plane`×`Triangle` / `AABB` 区域重叠；6 个结果类型（`LinearIntersection` / `LinearTriangleIntersection` / `LinearInterval` / `CircleIntersection`） |
| 标量与向量函数 | `sqrt`（编译期可用）、`is_close`、`abs/min/max/clamp/saturate/lerp`、`dot/cross/length/distance/reflect/refract` |
| CPU 加速 | x86/x64 SSE2 基线（x64 上恒可用）、`__FMA__` / MSVC `/arch:AVX2` 时启用 FMA；其余平台自动回落到标量路径 |

不提供的能力：`look_at_*`、`perspective_*`、`orthographic_*`、clip / NDC / viewport 变换、深度约定、从 VP 矩阵提取视锥体、相机本体。这些依赖消费方的相机与渲染管线约定，归渲染层（未来 Renderer 插件）提供；图元相交层当前不提供：3D 线性图元两两相交 / 最近距离、平面×平面交线、图元间距离与最近点对、2D `AABB`×`OBB`、`Circle` / `Polygon` 与其它图元的区域相交、共线 / 共面重叠的区间或额外见证，以及 `Frustum` 的任何相交与 `Frustum` 的 `contains` / `closest_point` / `distance` / `bounds_of`（六平面的法向量朝向未约定，需先冻结朝向约定）；此外不提供批量 / SoA 接口、运行期 CPU 派发、序列化与格式化。

归属判据：出现 near / far / fov / aspect / depth / clip / NDC / viewport / 屏幕像素 / 相机约定 → 渲染层；只有代数与几何（平移、旋转、缩放、TRS 组合、齐次点与方向、仿射判定） → IDMath。

## 2. 接口清单

| 头 | 内容 |
| --- | --- |
| `IDMathCore.hpp` | 插件版本宏 `0/7/0`、接口版本宏 `7`、导出宏 `ID_MATH_API` |
| `IDMath.hpp` | 聚合入口：按依赖顺序包含下列全部公开头 |
| `IDMath/Container/Vector.hpp` | `Vector<T, N>`、`Vec2/Vec3/Vec4`、`Vec2d/Vec3d/Vec4d`、`UninitializedTag` |
| `IDMath/Container/Matrix.hpp` | `Matrix<T, R, C>`、`Mat2/Mat3/Mat4`、`Mat2d/Mat3d/Mat4d` |
| `IDMath/Container/Quaternion.hpp` | `Quaternion<T>`、`Quat`、`Quatd` |
| `IDMath/Container/ContainerWrapper.hpp` | `ContainerWrapper<T>`（定长容器的具名访问外壳）与概念 `IsContainerWrappable` |
| `IDMath/Geometry/2D/Position.hpp` | `Geometry2D::Position`（二维点）与 `Geometry2D` 下的位置运算符 / `distance` / `lerp` |
| `IDMath/Geometry/3D/Position.hpp` | `Geometry3D::Position`（三维点）与 `Geometry3D` 下的位置运算符 / `distance` / `lerp` |
| `IDMath/Geometry/3D/Coordinate.hpp` | `Geometry3D::Coordinate`（刚体标架）与 `Geometry3D` 下的 `compose` / `lerp` |
| `IDMath/Geometry/2D/Line.hpp` | `Geometry2D::Line`（`TwoPoints` / `PointAndDirection` / `PointAndNormal`）与 `LineDataStructure` |
| `IDMath/Geometry/2D/Triangle.hpp` | `Geometry2D::Triangle`（`ThreePoints` / `PointAndEdges`）与 `TriangleDataStructure` |
| `IDMath/Geometry/2D/AABB.hpp` | `Geometry2D::AABB`（`MinMax` / `CenterAndHalfExtent`）与 `AABBDataStructure` |
| `IDMath/Geometry/2D/OBB.hpp` | `Geometry2D::OBB`（`CenterAndAxes` / `CenterAndXAxis`）与 `OBBDataStructure` |
| `IDMath/Geometry/2D/Circle.hpp` | `Geometry2D::Circle`（中心 + 半径） |
| `IDMath/Geometry/2D/Polygon.hpp` | `Geometry2D::Polygon`（`std::span<const Position>` 非拥有视图） |
| `IDMath/Geometry/3D/Line.hpp` | `Geometry3D::Line`（`TwoPoints` / `PointAndDirection`）与 `LineDataStructure` |
| `IDMath/Geometry/3D/Plane.hpp` | `Geometry3D::Plane`（`PointAndNormal` / `NormalAndOffset`）与 `PlaneDataStructure` |
| `IDMath/Geometry/3D/Triangle.hpp` | `Geometry3D::Triangle`（`ThreePoints` / `PointAndEdges`）与 `TriangleDataStructure` |
| `IDMath/Geometry/3D/AABB.hpp` | `Geometry3D::AABB`（`MinMax` / `CenterAndHalfExtent`）与 `AABBDataStructure` |
| `IDMath/Geometry/3D/OBB.hpp` | `Geometry3D::OBB`（`CenterAndAxes` / `CenterHalfExtentOrientation`）与 `OBBDataStructure` |
| `IDMath/Geometry/3D/Sphere.hpp` | `Geometry3D::Sphere`（中心 + 半径） |
| `IDMath/Geometry/3D/Frustum.hpp` | `Geometry3D::Frustum`（六个 `Plane<PointAndNormal>` 面） |
| `IDMath/Calculation/ScalarCalc.hpp` | `sqrt` / `is_close` / `abs` / `min` / `max` / `clamp` / `saturate` / `lerp` |
| `IDMath/Calculation/Geometry/GeometryTolerance.hpp` | 几何容差口径：`kGeometryZeroTolerance` / `kGeometryZeroToleranceSquared` / `kGeometryRelativeEpsilon` 与尺度化容差 `geometry_tolerance(scale)` |
| `IDMath/Calculation/Container/VectorCalc.hpp` | `dot` / `cross` / `length` / `length_squared` / `distance` / `distance_squared` / `normalize` / `lerp` / `min` / `max` / `clamp` / `abs` / `saturate` / `reflect` / `refract` |
| `IDMath/Calculation/Container/MatrixCalc.hpp` | `translation` / `scaling` / `rotation_x|y|z_radians` / `is_affine` / `transform_point` / `transform_direction` / `transform_normal` / `kHomogeneousWTolerance` |
| `IDMath/Calculation/Geometry/SegmentCalc.hpp` | 2D / 3D `Segment` 的 `convert_structure` 与 `is_degenerate` / `bounds_of` / `contains` / `closest_point` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/RayCalc.hpp` | 2D / 3D `Ray` 的 `is_degenerate` / `contains` / `closest_point` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/LineCalc.hpp` | 2D / 3D `Line` 的 `convert_structure` 与 `is_degenerate` / `contains` / `closest_point` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/TriangleCalc.hpp` | 2D / 3D `Triangle` 的 `convert_structure` 与 `is_degenerate` / `bounds_of` / `contains` / `closest_point` / `distance_squared` / `distance` / `area` / `barycentric`，3D 另有 `triangle_normal` |
| `IDMath/Calculation/Geometry/AABBCalc.hpp` | 2D / 3D `AABB` 的 `convert_structure` 与 `is_degenerate` / `bounds_of` / `contains` / `closest_point` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/OBBCalc.hpp` | 2D / 3D `OBB` 的 `convert_structure` 与 `is_degenerate` / `bounds_of` / `contains` / `closest_point` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/CircleCalc.hpp` | 2D `Circle` 的 `is_degenerate` / `bounds_of` / `contains` / `closest_point` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/PolygonCalc.hpp` | 2D `Polygon` 的 `is_degenerate` / `bounds_of` / `contains` / `closest_point` / `distance_squared` / `distance` / `area` |
| `IDMath/Calculation/Geometry/PlaneCalc.hpp` | 3D `Plane` 的 `convert_structure` 与 `is_degenerate` / `contains` / `closest_point` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/SphereCalc.hpp` | 3D `Sphere` 的 `is_degenerate` / `bounds_of` / `contains` / `closest_point` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/FrustumCalc.hpp` | 3D `Frustum` 的 `is_degenerate`（仅退化判定；其余运算待六平面朝向约定冻结） |
| `IDMath/Calculation/Geometry/IntersectCalc.hpp` | 2D / 3D 图元相交层：结果类型 `LinearIntersection` / `LinearTriangleIntersection` / `LinearInterval` / `CircleIntersection`，2D 线性×线性 / 线性×圆 / 圆×圆与区域重叠 SAT，3D 线性×平面 / 三角形 / AABB / OBB / 球与区域重叠（`intersects` 与 `intersect(..., out)`；区域重叠只提供 `intersects`） |
| `IDMath/Detail/` | 实现细节，**不属于公开契约**，消费者不要包含：`XxxImpl.hpp`（对应公开头的模板 / `constexpr` 实现，含 `IntersectCalcImpl.hpp` 的相交辅助与实现，由公开头在末尾自行包含）、`Simd.hpp`（SIMD 层）、`ScalarMath.hpp`（标量数学）、`GeoCalcChecker.hpp`（图元 `convert_structure` 完整性的编译期检查） |

公开头只是接口：声明 + 一行式访问器（`operator[]` / `data()` / 迭代器 / 具名分量）以及静态常量。
带逻辑的实现全部在同名的 `IDMath/Detail/XxxImpl.hpp` 中（两处例外：`ContainerWrapper.hpp` 的成员全是
单表达式转发，没有需要搬迁的实现；`GeometryTolerance.hpp` 只有三个常量与一行 `constexpr` 的
`geometry_tolerance`，没有对应的 Detail 头），由公开头在**末尾**包含，
因此包含公开头就已自包含；`IDMath.hpp` 只列公开头，不列任何 `Detail/` 文件。

`ID_MATH_API` 是三段式导出宏：定义 `ID_MATH_STATIC` 时展开为空；`ID_MATH_EXPORTS` 时为导出方；其余为消费方。
静态形态宏由本插件的构建目标向消费者传递，消费者不要自行定义任一形态宏。

### 2.1 `include/` 与 `src/` 的分工

“什么必须留在头里”只有两条理由：**是模板**，或者**必须能在常量表达式里求值**。
其余实现一律放在 `src/`，公开头只留声明。

| 位置 | 内容 | 为什么在这里 |
| --- | --- | --- |
| `include/`（公开头） | 类型 / 函数签名、类型别名、常量、一行式访问器 | 接口；“看清楚能调什么”不需要读实现 |
| `include/IDMath/Detail/XxxImpl.hpp` | `Vector` / `Matrix` / `Quaternion` 的模板实现与 `ContainerWrapper` 派生类（`Position`）的成员实现，`ScalarCalc` / `VectorCalc`，以及刚体标架、矩阵变换、图元结构转换与图元相交（`Coordinate3DImpl.hpp` / `MatrixCalcImpl.hpp` / `XxxCalcImpl.hpp` / `IntersectCalcImpl.hpp`） —— 每个公开头末尾包含自己那份（2D 与 3D 的 `Position` 各自一份：`Position2DImpl.hpp` / `Position3DImpl.hpp`） | 模板；或 `constexpr` 函数——定义不可见的 `constexpr` 调用无法在编译期求值，只能在头里（但不必留在公开头） |
| `src/Container/Quaternion.cpp` | `from_axis_angle` / `from_euler_xyz` / `slerp` | 依赖 `sin`/`cos`/`acos`，同上 |
| `src/IDMath.cpp` | 契约自检：布局、平凡可拷贝、standard layout、常量表达式（含标架往返、仿射求逆、图元 `convert_structure` 往返、图元运算与图元相交结果布局 / 常量表达式用例） | 把本文件第 3、7 节的承诺变成 `static_assert`，改坏时在构建库阶段就失败 |

结论：**包含 `Quaternion.hpp` 并调用 `from_axis_angle` / `from_euler_xyz` / `slerp` 的消费者必须链接 `IDMath`**；
纯 `Vector` / `Matrix` / `Quaternion` 的 `constexpr` 用法（含 `rotate` / `to_matrix3`）仍然可以只靠头文件完成。
显式实例化只有 `float` / `double` 两份（`IsDecimal` 已把模板参数限定为这两者），
因此不会出现“消费者实例化了别的类型、链接期找不到符号”的缺口。

## 3. 约定（容易踩的点）

- **存储与乘法**：矩阵行优先存储，`m * v` 是标准列向量约定（结果 = M·v），
  复合顺序是“右边的先作用”：`compose(lhs, rhs)` 与 `q1 * q2` 一样是**先 `rhs` 后 `lhs`**。
- **齐次坐标的 `w`**：`w = 1` 是点（带平移），`w = 0` 是方向（忽略平移）。
  `transform_point` 会做齐次除法，`|w| <= kHomogeneousWTolerance` 时判定为退化；
  要判定成功 / 失败请用返回 `bool` 的重载，值返回重载在退化时给出 NaN 分量。
- **角度一律弧度**：`rotation_*_radians`、`Coordinate::from_axis_angle` / `from_euler_xyz`、
  `Quat::from_axis_angle` / `from_euler_xyz` 都收弧度；欧拉顺序与 `Quat::from_euler_xyz` 一致（`Rz * Ry * Rx`）。
- **法线与方向**：刚体标架下线性部分只有旋转，逆转置等于旋转本身，因此局部法线直接走
  `Coordinate::to_parent` / `to_local` 的 `Vec3` 重载即可；**非均匀缩放要另走仿射入口**，
  用 `transform_normal`（线性部分的逆转置）。同一矩阵的逆转置应当按矩阵复用，
  不要在逐法线循环里反复调 `transform_normal`。
- **标架语义**：`Geometry3D::Coordinate` 只承载刚体变换（原点 + 单位四元数朝向），
  不承载手性、单位与父标架；`try_from_forward_up` 的约定是局部 +Z 对准 `forward`、
  局部 +X = `up × forward`（右手基），`forward` 保持精确、`up` 被 Gram–Schmidt 正交化。
  镜像 / 手性翻转的唯一通道是 `scaling` 的负分量。
- **求逆**：`invert(Matrix&)` 返回是否成功，失败时不修改输出；`inverted()` 是便捷形式，
  失败时返回零矩阵。奇异判定用**尺度相关**阈值（`|det| > eps × 各行最大元素之积`），
  因此“整体数值很小但条件数正常”的矩阵不会被误判。4x4 且末行为 `(0,0,0,1)` 时
  走仿射快路径：只对左上 3x3 求逆，平移列换成 `−A⁻¹·t`（`t` 是原矩阵的平移列）；
  只有纯平移（`A = I`）时它才等于“把平移列取反”。签名与失败语义不变。
- **四元数**：默认构造是单位四元数；`q1 * q2` 表示先 `q2` 后 `q1`，与矩阵同序；
  `rotate` / `to_matrix3` 假定已单位化。
- **图元是纯数据**：`Geometry/2D` 与 `Geometry/3D` 的图元都是平凡可拷贝、standard layout 的
  数据载体，不带成员函数、不做校验；结构换算统一走 `Calculation/Geometry/XxxCalc.hpp` 的
  `convert_structure<From, To>`（多表示图元给出 `From != To` 的全部有向特化）。
- **图元运算的容差口径**：唯一口径在 `Calculation/Geometry/GeometryTolerance.hpp`，消费者不要另定 eps。
  退化判据（零方向 / 零法向 / 共线三角形 / 非法 AABB / 零朝向四元数等）用零容差
  `kGeometryZeroTolerance`（`1e-6`）及其平方 `kGeometryZeroToleranceSquared`（`1e-12`）；
  `Circle` / `Sphere` 退化以 `!(radius > 0)` 判定（零半径、负半径、NaN 都是退化，正半径不套用零容差）；
  边界近似判定用 `tol = geometry_tolerance(scale) = kGeometryRelativeEpsilon * max(1, |scale|)`，
  `kGeometryRelativeEpsilon` 为 `1e-5`；每个函数的 `scale` 取该次调用参与计算的全部输入数值
  （入参点、图元位置 / 半径 / 半尺寸 / 轴 / 平面 `offset` 等）的绝对值最大值，具体构成写在各函数文档块里。
- **图元运算的失败语义**：退化输入不抛异常、不设错误码——`contains` 返回 `false`，
  `closest_point` / `distance_squared` / `distance` / `area` / `triangle_normal` / `barycentric`
  返回 `quiet_NaN()`（`Position` / `Vec3` 为各分量 NaN）；`bounds_of` 不做退化失败，按字段 / 顶点直接计算，
  只有空 `Polygon`（0 个顶点）返回全 NaN 的 AABB。
- **`contains` 的等价定义**：每个图元的 `contains(prim, point)` 严格等价于
  `distance_squared(prim, point) <= tol * tol`（同一 `scale` 定义），不是逐轴独立放宽的容差，
  否则盒角点附近会与距离判定不一致。
- **实体与 1D 图元的最近点**：`closest_point` 对 2D 实体（`Triangle` / `AABB` / `OBB` / `Circle` / `Polygon`）
  与 3D `AABB` / `OBB` / `Sphere` 的内部点返回 `point` 本身（逐位相等；`OBB` 在全部
  `|dot(point - center, axis_i)| <= half_extent_i` 时直接返回 `point`，否则夹取局部坐标后重建）；
  3D `Triangle` 先按法向投影到三角形平面，内部区为平面投影点（点在平面上时与 `point` 相同，否则不承诺逐位相等）；
  对 1D 图元取投影参数后的点（`Segment` 夹到 `[0, 1]`、`Ray` 夹到 `[0, +∞)`、`Line` 不夹）；
  `Plane` 返回正交投影点；`distance_squared` 内部不开方，`distance` 才是 `sqrt(distance_squared)`。
- **图元相交的结果类型与布局**：2D 有 `LinearIntersection`（`float t`、`float s`、`Position point`，16 字节）、
  `LinearInterval`（`float t_near`、`float t_far`，8 字节）、`CircleIntersection`（`Position point0`、`Position point1`，16 字节）；
  3D 有 `LinearIntersection`（`float t`、`Position point`，16 字节）、`LinearTriangleIntersection`
  （`float t`、`float u`、`float v`、`Position point`，24 字节）、`LinearInterval`（8 字节）；
  均为纯数据，平凡可拷贝且 standard layout。
- **相交层的线性图元规范参数**：`Line` 的 `o = point`（`TwoPoints` 为 `first`、`d = second - first`；
  2D `PointAndNormal` 的 `d` 与 `convert_structure` 到 `PointAndDirection` 一致）、`Ray` 的 `o = origin`、
  `d = direction`、`Segment` 的 `o = start`、`d = end - start`（或 `direction`）；
  参数域分别为 `Line`：`(-∞, +∞)`、`Ray`：`[0, +∞)`、`Segment`：`[0, 1]`。
- **`intersects` 与 `intersect` 的关系**：每个非区域重叠 pair 的 `intersects(...)` 与
  `intersect(..., out)` 判据完全相同，只是前者不接收出参；区域重叠类 pair 只提供 `intersects`；
  所有函数都是 `ID_FORCEINLINE constexpr noexcept`。
- **相交层的失败语义**：退化输入、平行（2D 线性×线性 `|cross(d1, d2)| <= kGeometryRelativeEpsilon * |d1| * |d2|`、
  3D 线性×平面 `|dot(normal, d)| <= kGeometryRelativeEpsilon * |normal| * |d|`、线性×三角形用 `det` 尺度化判据）、
  相离或无重叠、以及相交但没有唯一见证（共线、共面内重叠、线在平面内、射线平行于三角形平面）都返回 `false`
  且不修改 `out`；`LinearInterval` 的 `t_near <= t_far`，相切时两者相等，无界情形可取 `±infinity`。
- **相交层的参数容差与见证重建**：线性图元的参数在 `kGeometryZeroTolerance`（`1e-6`）内越出定义域时
  夹到定义域边界，超出容差返回 `false`；2D 线性×线性同时收敛 `t` 与 `s`，`point` 用第一个图元
  夹取后的 `t` 重建；3D 线性×平面 / 三角形 / 盒 / 球用夹取后的 `t`；3D 线性×三角形的 `u` / `v`
  重心容差同为 `kGeometryZeroTolerance`（`u + v` 上界为 `1 + 2 * kGeometryZeroTolerance`），不夹取，
  容差内可轻微越界。
- **区域重叠的容差**：`tol = geometry_tolerance(scale)`，`scale` 取两图元全部坐标分量、半径、半尺寸分量
  （以及 OBB 局部轴 / 朝向四元数分量）的绝对值最大者；逐轴 / 投影分离判定按单位轴投影距离带 `tol`
  比较，容差内相切算 `true`；`AABB`×`AABB` 逐轴、2D `OBB` 4 轴、2D `Triangle` 6 边法向、
  3D `OBB` 15 轴（`|axis|² <= kGeometryZeroToleranceSquared` 的叉积轴跳过）SAT 与距离 / 带符号距离判定。
- **`Polygon` 的填充区域语义**：不要求凸，内部判定用奇偶（even-odd）规则；`closest_point`
  在内部返回 `point` 本身、在外部返回闭合边界（各边）上的最近点；`area` 用鞋带公式取绝对值一半；
  `Polygon` 仍是 `std::span` 非拥有视图，顶点生命周期必须覆盖使用。
- **`Frustum` 目前只有 `is_degenerate`**（六个平面任一退化即退化）：`contains` / `closest_point` /
  `distance` / `bounds_of` 需先冻结六平面的法向量朝向约定，尚未提供。
- **2D 直线与射线**：直线无界，`TwoPoints` 的两点是直线上两个不同点而不是端点；法向与
  方向的垂直关系固定为逆时针 90°——`normal = ccw(direction)`（`(x, y) → (−y, x)`）、
  `direction = cw(normal)`（`(x, y) → (y, −x)`），方向与法向都不要求单位长度；
  `Geometry2D::Ray::direction` 是 `Vec2`（2D 方向），射线半无界且方向不要求单位长度。
- **AABB / OBB 的轴与半尺寸**：`AABB` 轴对齐，`MinMax` 的合法前提是逐轴 `min <= max`，
  `half_extent` 是逐轴半尺寸（合法前提非负）；`OBB` 的 `axis_*` 是两两正交的单位向量、
  `half_extent` 沿局部轴；2D `OBB<CenterAndXAxis>` 的局部 Y 轴由 `ccw(axis_x)` 得到。
- **3D OBB 的朝向**：`orientation` 与 `Quat::rotate` / `to_matrix3` 一致——
  `axis_i = orientation.rotate(e_i)`，即 `to_matrix3()` 的三列依次为 `axis_x` / `axis_y` / `axis_z`；
  `CenterAndAxes → CenterHalfExtentOrientation` 要求三轴为正交右手单位基，非正交输入结果未定义。
- **平面**：`Plane<NormalAndOffset>` 的方程是 `dot(normal, x) + offset == 0`（`x` 为空间点坐标）；
  `normal` 不要求单位长度、合法前提非零，法线朝向（哪侧为正）不另行约定；零法向量转
  `PointAndNormal` 按浮点语义产生 NaN 分量（数据层没有失败通道）。
- **`Polygon` 是非拥有视图**：只借用调用方的顶点数组（`std::span`，不分配、不复制），
  顶点存储生命周期必须覆盖 `Polygon` 及其全部使用；顶点按环绕顺序，闭合边由尾点连回头点隐含、
  不重复存首点。
- **`Frustum` 只是六平面**：`left` / `right` / `bottom` / `top` / `near_plane` / `far_plane`
  只表示六个面的几何位置，不约定法向量朝内还是朝外，也不携带 near / far 深度约定、
  投影参数或裁剪规则。

## 4. 示例

```cpp
#include "IDMath.hpp"
using namespace ID::Math;

// 矩阵求逆：明确的失败通道
const Mat4 m{ 2, 0, 0, 0,
              0, 4, 0, 0,
              0, 0, 5, 0,
              0, 0, 0, 1 };
Mat4 inv;
if (!m.invert(inv))
{
    // 数值奇异，调用方决定怎么处理
}

// 四元数：Hamilton 积、旋转向量、导出矩阵
const Quat q = Quat::from_axis_angle(Vec3{ 0, 1, 0 }, 0.5f);
const Vec3 v = q.rotate(Vec3{ 0, 0, 1 });
const Mat3 r = q.to_matrix3();

// 刚体标架：local -> parent、组合、逆标架，以及与齐次矩阵的一致性
const Geometry3D::Coordinate frame{ Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, q };
const Geometry3D::Position parent = frame.to_parent(Geometry3D::Position{ 4.0f, -1.0f, 2.0f });
const Geometry3D::Coordinate world = compose(frame, Geometry3D::Coordinate::identity());
[[maybe_unused]] const Geometry3D::Coordinate back = world.inverted();
[[maybe_unused]] const Mat4 frame_matrix = frame.to_matrix4(); // 与 to_parent 等价：矩阵形式

// 齐次变换：点走齐次除法，方向忽略平移，法线走线性部分的逆转置
Geometry3D::Position transformed;
if (!transform_point(translation(Vec3{ 0, 0, 5 }), parent, transformed))
{
    // |w| 太小：transformed 未被修改，调用方决定怎么处理
}
[[maybe_unused]] const Vec3 direction = transform_direction(rotation_y_radians(0.5f), Vec3{ 0, 0, 1 });
Vec3 normal;
if (!transform_normal(scaling(Vec3{ 2.0f, 1.0f, 1.0f }), Vec3{ 1, 1, 0 }, normal))
{
    // 线性部分奇异：normal 未被修改（非均匀缩放下的法线不是简单乘线性部分）
}

// 编译期求值（C++20 里 std::sqrt 不是 constexpr，这里用库内的常量版本）
static_assert(Vec3{ 3, 4, 0 }.length() == 5.0f);
```

## 5. 配置项

清单 `options` 为空：没有由构建层定义的插件专属宏。消费者可以在自己的构建里定义
`ID_MATH_NO_SIMD` 关闭 `Detail/Simd.hpp` 的 SSE/FMA 路径（用于基线对比或排查），
库随即回落到纯标量实现，公开接口与结果不变。注意：该宏会改变生成代码，属于消费者侧选择，
不是本插件的清单选项。

## 6. 线程与生命周期前提

- 完全无状态：没有初始化、更新或清理阶段，不参与初始化顺序，也不需要显式清理。
- 所有接口都是纯函数或纯值类型操作；并发只受调用方对同一对象的写访问约束。
- 类型都满足 `trivially copyable`，可以自由 `memcpy`、放进共享内存或整体上传 GPU。

## 7. 已知限制

1. **Windows x64 的按值传参**：12/16 字节聚合在该 ABI 下一律按引用传递，`Vec3`/`Vec4`
   按值传参仍会经过内存。`Vec4`/`Mat4`/`Mat2`/`Quat` 现在是 `alignas(16)`，但
   `Vec3` 为保持“12 字节可直接上传顶点缓冲”的约定仍是自然对齐。热路径请用
   `const&`；库内部已把数据搬进寄存器后再算，不依赖外部对齐。
2. **`Vec3` 是 12 字节**：数组步长 12，跨元素自动向量化困难；批量向量运算（如批量顶点处理）
   需要显式 SoA 接口（尚未提供）。
3. **`slerp` / `from_axis_angle` / `from_euler_xyz` / `rotation_x|y|z_radians` 不在常量表达式内**：
   它们依赖 `sin`/`cos`/`acos`，C++20 里不是 constexpr；`Quat` 的三份实现放在 `src/`（见 2.1），
   调用方必须链接 `IDMath`；`rotation_*_radians` 与 `Coordinate::from_axis_angle` /
   `from_euler_xyz` 是 `inline` 实现头里的非 `constexpr` 函数，同样只在运行期可用。
   `identity`、`conjugate`、`operator*`、`rotate`、`to_matrix3/4`、`Coordinate` 的往返 / 组合 /
   `inverted` / `to_matrix4`、`MatrixCalc` 的 `translation` / `scaling` / `is_affine` /
   点与法线变换等仍是 constexpr，只靠头文件即可求值。
4. **`normalize()` 对零向量产生 NaN**（与“不做零检查”的取舍一致）；需要判定请用
   `try_normalize()`，它在长度不足阈值时返回 `false` 且不修改对象。
5. **没有运行期 CPU 派发**：SIMD 能力在编译期决定，一份二进制只对应一套指令集。
6. **没有版本查询函数**：版本只有编译期宏。
7. **`Calculation/MatrixCalc` 只有 `float` 版本**：所有入口固定为 `Mat4` / `Vec3` /
   `Geometry3D::Position`（与 `Mat4`/`Vec3` 的 `float` 别名一致），没有 `double` 重载或模板。
   需要 double 时用 `Matrix<double, 4, 4>` 自行组合（`Quatd::to_matrix4()`、`Matrix` 的乘/求逆都是
   模板）；`kHomogeneousWTolerance` 也是 `float` 常量，double 路径需自行选阈值。
8. **图元运算覆盖查询与第一批相交**：查询侧已提供退化判定、包围盒、包含、最近点、距离、面积
   （`Triangle` / `Polygon`）、三角形法线（3D）与重心坐标；相交侧已提供 2D 线性×线性 / 线性×圆 /
   圆×圆与 `AABB`×`AABB` / `OBB`×`OBB` / `Triangle`×`Triangle` 区域重叠，3D 线性×`Plane` /
   `Triangle` / `AABB` / `OBB` / `Sphere` 与 `AABB`×`AABB` / `OBB`×`OBB` / `Sphere`×`Sphere` /
   `AABB` / `OBB` / `Plane`、`Plane`×`Triangle` / `AABB` 区域重叠。仍未提供：3D 线性×线性、
   平面×平面交线、图元间距离 / 最近点对、`Frustum` 任何相交与 `Frustum` 的 `contains` /
   `closest_point` / `distance` / `bounds_of`（六平面法向朝向未约定）、`Circle` / `Polygon`
   与其它图元的区域相交、共线 / 共面重叠的额外见证。`Polygon` 不持有顶点存储，顶点数组必须
   由调用方保持有效。

## 8. 版本与接口版本

- 插件版本 `0.7.0`：`ID_MATH_VERSION_MAJOR` = 0、`MINOR` = 7、`PATCH` = 0。
- 接口版本 `7`：`ID_MATH_API_VERSION` = 7。新增能力：
  - 新增 `Calculation/Geometry/IntersectCalc.hpp` 与 `Detail/IntersectCalcImpl.hpp`：2D 线性图元两两求唯一交点、
    线性图元×圆参数区间、圆×圆交点、AABB/OBB/Triangle SAT 区域重叠；3D 线性图元×平面/三角形/AABB/OBB/球、
    AABB×AABB、OBB×OBB、Sphere×Sphere/AABB/OBB/Plane、Plane×Triangle/AABB 区域重叠；6 个结果类型；
  - 修正 `closest_point(OBB, point)` 在盒内直接返回 `point` 本身（逐位相等）并同步文档措辞；
  - 纯增量：既有类型、签名、语义与版本 6 的公开面全部保留。
- 接口版本 `6`：`ID_MATH_API_VERSION` = 6。新增能力：
  - 新增 `Calculation/Geometry/GeometryTolerance.hpp`：几何容差口径（零容差与其平方、
    相对容差与尺度化容差 `geometry_tolerance(scale)`），是本插件全部图元运算的唯一容差来源；
  - 2D / 3D 全部图元的第一批运算：`is_degenerate`、`bounds_of`、`contains`、`closest_point`、
    `distance_squared` / `distance`，以及 `Triangle` 的 `area` / `barycentric`（3D 另有
    `triangle_normal`）与 `Polygon` 的 `area`；`Frustum` 只提供 `is_degenerate`；
  - 纯增量：既有类型、签名、`convert_structure` 语义与枚举值全部保留。
- 接口版本 `5`：`ID_MATH_API_VERSION` = 5。从 4 递增的原因：
  - 新增 2D / 3D 图元数据层：`Geometry/2D` 的 `Line` / `Triangle` / `AABB` / `OBB` /
    `Circle` / `Polygon` 与 `Geometry/3D` 的 `Line` / `Plane` / `Triangle` / `AABB` /
    `OBB` / `Sphere` / `Frustum`，均为纯数据表示（平凡可拷贝、standard layout），
    不带成员函数与校验；
  - 新增 `Calculation/Geometry` 的 `LineCalc` / `TriangleCalc` / `AABBCalc` / `OBBCalc` /
    `CircleCalc` / `PolygonCalc` / `PlaneCalc` / `SphereCalc` / `FrustumCalc` 与对应的
    `Detail/XxxCalcImpl.hpp`：2D 与 3D 同概念共享一份 Calc / Impl（`SegmentCalc` / `RayCalc`
    当时已存在）；多表示图元给出
    `From != To` 的全部有向 `convert_structure` 特化，单表示图元当时以占位文件保留
    （图元运算自接口版本 6 起提供）；
  - 破坏性变更：`Geometry2D::Ray::direction` 由 `Vec3` 改为 `Vec2`（二维射线的方向是
    二维向量），`Geometry2D::Ray` 的布局随之从 24 字节变为 16 字节。

从接口版本 6 迁移：

- 无破坏性变更，直接升级：接口版本 6 的公开面全部保留，新增的相交层与结果类型是增量接口，
  调用方无需改代码。插件版本从 0.6.0 递增到 0.7.0；构建身份与交付形态（`STATIC`）不变。

从接口版本 5 迁移：

- 无破坏性变更，直接升级：接口版本 5 的公开面（`Container` 系列、`Coordinate`、`MatrixCalc`、
  `ScalarCalc`、`VectorCalc` 与 2D / 3D 图元数据层）全部保留，新增的容差头与图元运算是增量接口，
  调用方无需改代码。插件版本从 0.5.0 递增到 0.6.0；构建身份与交付形态（`STATIC`）不变。

从接口版本 4 迁移：

- 2D 射线的方向改传 `Vec2`：`Geometry2D::Ray{ origin, Vec2{ dx, dy } }`；原先用 `Vec3`
  构造 2D 射线（带 z 分量）的调用方改成传 `Vec2`。
- 新增图元直接使用新类型与 `convert_structure`；`Circle` / `Polygon` / `Sphere` /
  `Frustum` 当时只有数据类型（Calc / Impl 为占位文件，无运算逻辑；图元运算自接口版本 6 起提供）。
- 其余接口（`Container` 系列、`Coordinate`、`MatrixCalc`、`ScalarCalc`、`VectorCalc`
  与既有 `Segment` / 3D `Ray`）不变。
- 插件版本从 0.4.0 递增到 0.5.0；构建身份与交付形态（`STATIC`）不变。

历史接口版本：

- 接口版本 `4`：`ID_MATH_API_VERSION` = 4。补齐坐标系与齐次 / 仿射变换——v3 的边界判定
  是错的（把数学原生的变换当成渲染层变换移除），v4 把它们补回来，并把渲染层的边界
  收缩到相机与投影：
  - 新增 `Geometry3D::Coordinate` 刚体标架（点 / 方向往返、`inverted`、`relative_to`、
    组合、插值、`forward`/`up` 构造、`to_matrix4`）；
  - 新增 `Calculation/MatrixCalc.hpp`：`translation` / `scaling` / `rotation_x|y|z_radians` /
    `is_affine` / `transform_point` / `transform_direction` / `transform_normal` /
    阈值常量 `kHomogeneousWTolerance`；
  - `Matrix::invert` 恢复 4x4 仿射快路径（末行为 `(0,0,0,1)` 时只对左上 3x3 求逆，
    平移列换成 `−A⁻¹·t`；只有纯平移 `A = I` 时才等于简单取反），
    签名与“失败不修改 out”语义不变；
  - 删除零接口的 `Geometry/CoordinateDesc.hpp`（两个未使用的枚举）
    与 `Geometry/2D/Coordinate.hpp`；
  - 仍归渲染层、不在本插件提供的只有：`look_at_*` / `perspective_*` / `orthographic_*`、
    clip / NDC / viewport 变换、深度约定、视锥提取、相机本体。
- 接口版本 `3`：移除了全部几何变换能力（视图 / 投影矩阵、`translation` / `scaling` /
  `rotation_x/y/z`、TRS（`Transform`）、齐次点 / 方向变换、`Matrix::is_affine()` 及其
  仿射求逆快路径）。该判定把数学原生变换误归渲染层，已在 v4 修正。
- 接口版本 `2`：公开类型的对齐要求变化
  （`Vec4`/`Mat4`/`Mat2`/`Quat` 变为 `alignas(16)`）、`Vector`/`Matrix` 的默认构造与
  零初始化语义调整，属于 ABI/契约级不兼容。
- 破坏性变更必须递增 `ID_MATH_API_VERSION`，并在本文件写明迁移方式；只修实现不改契约时
  只递增插件版本。

从接口版本 3 迁移（v4 引入）：

- 新增能力直接用新名字：平移 / 旋转 / 缩放换到 `translation` / `scaling` /
  `rotation_x|y|z_radians`（自由函数，均为弧度），点 / 方向 / 法线换到
  `transform_point` / `transform_direction` / `transform_normal`，仿射判定用 `is_affine`；
  需要带失败通道时用返回 `bool` 且带出参的重载（失败不修改出参）。
- 已删除：`IDMath/Geometry/CoordinateDesc.hpp`（两个未使用的枚举）、
  `IDMath/Geometry/2D/Coordinate.hpp`（未定义任何可用接口的空壳）。引用过它们的调用方
  直接删除引用；坐标系描述改用 `Geometry3D::Coordinate`。
- `invert` 的返回值与失败语义不变。仿射输入（末行 `(0,0,0,1)`）改走左上 3×3 的逆，
  因此**奇异判定的尺度**也不同：旧的四行尺度积含平移列，新的用左上 3×3 的尺度积
  （`|det₃| > eps × 三行最大元素之积`），平移列不参与。于是“平移量很大但线性部分良态”
  的仿射矩阵不再被旧的四行尺度积误判为奇异（这类输入以前会返回 `false`）。
  数学上两条路径求的是同一个逆矩阵；浮点实现不保证逐位相同，差别还体现在奇异判定的尺度上
  （旧 4×4 路径含平移列，仿射快路径只看左上 3×3）。通用 4×4 路径（末行不是 `(0,0,0,1)`）
  的判定与行为完全不变。
- 插件版本从 0.3.0 递增到 0.4.0；构建身份与交付形态（`STATIC`）不变。

从接口版本 1 迁移：

- `Vector` / `Matrix` 新增了 `UninitializedTag` 构造、`Vector::normalized()` / `try_normalize()`、
  `Matrix::invert(Matrix&)` / `is_affine()`，原有接口保持可用；
- `Matrix::inverted()` 的失败行为不变（返回零矩阵），但奇异判定从绝对阈值改为尺度相关阈值，
  以前被判为奇异的“小尺度可逆矩阵”现在会正常返回逆矩阵；
- `Vector::is_zero()` 的阈值从共用的 `1e-12` 拆成 float / double 各自的值；
- `Vector` / `Matrix` 的运算不再先清零结果对象，`Matrix{}` / `Vector{}` 的零初始化语义不变。

## 9. 验证状态

**能力**：`IDMath` 的公开契约在 `src/IDMath.cpp` 里以 `static_assert` 钉住（布局 `sizeof` / `alignof`、
平凡可拷贝、standard layout、常量表达式求值，含标架往返、仿射求逆、图元 `convert_structure` 往返，
图元运算的退化判定 / 包围盒 / 包含 / 最近点 / 距离 / 面积 / 法线 / 重心坐标、容差口径，以及图元相交
结果类型的布局与全部相交族的常量表达式自检）；构建库时这些断言一旦被破坏就会先失败。接口版本 7 的公开面
经过三类验证：GCC 全量构建（`cmake --preset GCCBuild` 与 `cmake --build out/build/GCCBuild --parallel`，
退出码 0）、`src/IDMath.cpp` 的 `-Wall -Wextra -Wpedantic -std=c++20` 单编（0 警告），以及 `include/` 下
66 个头（含 `Detail/` 实现头）逐个独立 `#include` 的最小 TU 探测（66/66 退出码 0）；证据归档在
工程侧验证归档（当前见 `out/verify/T174/`）。

数值正确性不在本插件内测（本插件不设测试入口）；接口冻结后的数学用例交 `Benchmark` 接入，
因此 `src/IDMath.cpp` 的常量表达式断言只是契约自检，不是测试域的替代。

**性能**：下表是 `i7-13700` / `g++ 16.2` / `-O2` / `ID_MATH_STATIC` 下的微基准
（`-ffast-math` 未启用，每项取多次运行的最小值，单位 ns/op）。读数取自接口版本 3 的公开面：

| 运算 | 版本 0.1.0 | 当前 | 说明 |
| --- | --- | --- | --- |
| `Mat4 * Mat4` | ~14.0 | **~2.8** | 4x4 走 SSE2 + 手写展开，无循环、无零初始化 |
| `Mat4::inverted()` | ~99 | 待重测 | 4x4 仿射快路径已恢复，但尚未重新测量 |
| `Vec3::dot` | ~0.83 | ~0.74 | 折叠表达式展开 |
| `Vec3::normalized()` | — | ~0.58 | 单次除法 + 乘法 |
| `Mat4 * Mat4`（`-O0`，近似 Debug） | ~158 | **~30** | 展开后 Debug 也变成了直线代码 |

`Geometry3D::Coordinate` 的往返 / 组合 / `inverted`，以及 `MatrixCalc` 的点 / 方向 /
法线变换与 4x4 仿射快路径：**未测量**；接口版本 6 的图元运算（退化判定、包围盒、包含、
最近点、距离、面积、法线、重心坐标）：**未测量**；接口版本 7 的图元相交层（线性图元相交 /
区间、圆×圆、区域重叠 SAT）：**未测量**。

以上数字只说明本机、本编译器、本组用例的相对关系，不是对所有平台的承诺。正式读数以
`Benchmark` 的报告为准；**数学用例尚未接入 `Benchmark`**，当前数据来自临时探针程序。
