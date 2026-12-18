# IDMath

数学库插件。命名空间 `ID::Math`（2D / 3D 图元与运算分别位于 `ID::Math::Geometry2D` / `ID::Math::Geometry3D`），交付形态 `STATIC`，无第三方依赖。

- 插件版本 `0.8.0`（`ID_MATH_VERSION_MAJOR` = 0、`MINOR` = 8、`PATCH` = 0）；接口版本 `8`（`ID_MATH_API_VERSION` = 8）
- 依赖：无第三方依赖与上游插件（`plugin_config.json` 的 `dependencies` / `vendor_dirs` / `shared_vendors` 均为空）；`common_headers` 为 `Core/Core.hpp`（`ID_FORCEINLINE` 等公共宏来自 Common）
- 构建入口：本目录的 CMake 普通库目标 `IDMath`，`cxx_std_20`，`requirements` 为 `STATIC_ONLY`
- 交付内容：`include/`（公开头：类型、模板、`constexpr` 实现）、`src/`（非 `constexpr` 实现与显式实例化）、构建清单与本文件

## 1. 能力概述

| 能力 | 说明 |
| --- | --- |
| 标量 | `kPi` / `kTwoPi` / `kHalfPi` / `kQuarterPi` / `kInvPi` / 角度换算系数（各自按 `float` / `double` 取最精确可表示值）；角度换算、`wrap_angle`、`is_close`（三参数相对 / 四参数绝对 + 相对）、`is_close_zero`、`is_nan` / `is_finite` / `sign`、`inverse_lerp` / `smoothstep`、`sqrt`（编译期可求值）、`abs/min/max/clamp/saturate/lerp` |
| 向量 | `Vector<T, N>`：`IsArithmetic` 支持基础算术、`IsDecimal` 支持长度 / 单位化；别名 `Vec2/Vec3/Vec4` 与 `Vec2d/Vec3d/Vec4d`；具名分量 `x()/y()/z()/w()`（按维数约束）；点积、叉积（3D）、长度、单位化（零安全入口 `try_normalize` / `try_normalized` / `normalized_or_zero`）、逐分量与标量运算；`VectorCalc` 提供 `angle_between`、`signed_angle_2d`、`perpendicular_2d`、`project_onto`、`reject_from`、`orthonormal_basis` 与 POD 载体 `OrthonormalBasis<T>` |
| 矩阵 | `Matrix<T, R, C>`（`IsDecimal`）：任意行列、行优先；乘法（矩阵 / 向量）、转置、行列式、迹、余子式、伴随矩阵、求逆（`invert` 失败通道 / `inverted` 便捷形式）、列 Gram–Schmidt 正交化（`try_orthonormalize`）、`is_orthogonal`、`approx_equal` |
| 四元数 | `Quaternion<T>`：默认单位四元数；`AxisAngle<T>` / `EulerAngles<T>` / `TwistSwing<T>` 载体；`from_matrix3/4`、`from_axis_angle` / `try_from_axis_angle`、`from_euler_xyz`、`from_to`、`angle_between`、`to_axis_angle`、`to_euler_xyz`、`exp` / `log`、`twist_swing`、Hamilton 积、旋转向量、导出 3x3 / 4x4 旋转矩阵、`nlerp` / `slerp`、`try_normalize` / `try_normalized` / `try_inverted` |
| 几何位置 | `Geometry2D::BasicPosition<T>` / `Geometry3D::BasicPosition<T>`（别名 `Position` = `float`、`Positiond` = `double`）：与位移在类型上区分的点，带点 ± 位移、点 − 点、标量缩放、`distance_squared` / `distance` / `lerp`；3D 另提供 `xy()` / `xz()` / `yz()` 与「2D 位置 + z」构造 |
| 坐标系与标架 | `Geometry3D::BasicCoordinate<T>`（别名 `Coordinate` / `Coordinated`）刚体标架：点 / 方向往返、`compose` / `lerp`、`relative_to`、`inverted`（无失败通道）、`from_axis_angle` / `from_euler_xyz` / `from_origin` / `from_orientation`、`try_from_axis_angle`、`try_from_axes`（右手基）、`try_from_forward_up`、`mirrored()`（z 镜像）、`to_matrix4` |
| 矩阵变换 | `MatrixCalc` 全系列按标量 `T` 模板化：3D `translation` / `scaling` / `rotation_x|y|z_radians` / `rotation_axis_angle` / `rotation_quaternion`、TRS（`Trs<T>` / `compose_trs` / `try_decompose_trs`）、2D 仿射（`translation_2d` / `rotation_2d_radians` / `scaling_2d` / 2D `transform_point` / `transform_direction`）、3D `is_affine` / `transform_point` / `transform_direction` / `transform_homogeneous`、法线矩阵 `try_normal_matrix` 与 3x3 / 4x4 `transform_normal`、齐次阈值 `kHomogeneousWTolerance` / `homogeneous_w_tolerance<T>()` |
| 几何图元 | 数据表示 + `convert_structure` 结构转换：2D 有 `Segment`、`Ray`、`Line`、`Triangle`、`AABB`、`OBB`、`Circle`、`Polygon`（`std::span` 非拥有视图）；3D 有 `Segment`、`Ray`、`Line`、`Plane`、`Triangle`、`AABB`、`OBB`、`Sphere`、`Frustum`（六平面，法向指向内部）；2D 与 3D 同概念共享一份 `XxxCalc` / `XxxCalcImpl` |
| 图元代数与查询 | 容差口径 `GeometryTolerance.hpp`；逐图元 `is_degenerate`、`bounds_of`、`contains`（点 / 图元包含）、`closest_point`（`Circle` / `Sphere` 另有 `closest_point_on_boundary`）、`distance_squared` / `distance`、线性参数映射（`origin_of` / `direction_of` / `point_at` / `parameter_of`）、构造与变换（`from_points` / `merged` / `expanded` / `from_aabb` / `transformed`）、度量（`area` / `volume` / `surface_area` / `perimeter` / `length` / `midpoint` / `circumference` / `diameter` / `quality`）与拓扑（`edges` / `edge` / `edge_count` / `centroid` / `incenter` / `circumcenter` / `signed_area` / `is_ccw` / `is_convex` / `is_self_intersecting` / `contains_boundary` / `closest_point_on_boundary` / `triangle_normal` / `barycentric` / `plane_of`）；`Plane` 完整代数（`normalized` / `flipped` / `signed_distance` / `side_of` / `from_points` / `project_vector` / `reflect_vector`）；2D 线性图元另提供 `signed_distance` / `left_normal` / `side_of` |
| 图元对最近点 / 距离 | `ProximityCalc.hpp`：2D 八类图元 36 个无序对、3D 九类图元 45 个无序对（含 `Frustum` 相关 9 对）的 `closest_points` / `distance_squared` / `distance`；结果类型 `Geometry2D::ProximityResult`（28 字节）与 `Geometry3D::ProximityResult`（36 字节） |
| 图元相交 | `IntersectCalc.hpp`：2D 线性两两 6 对（`intersects` / `intersect(..., LinearIntersection&)` / `intersect_pair`）、线性×`Circle` 3 对与 `Circle`×`Circle`（区间 / 交点）、线性×{`Triangle`,`AABB`,`OBB`,`Polygon`} 4×3 对（区间）、`Circle`×{`AABB`,`OBB`,`Triangle`,`Polygon`}、{`Triangle`,`AABB`,`OBB`}×{`AABB`,`OBB`,`Polygon`} 等区域重叠、`Polygon`×`Polygon`；3D 线性两两 6 对（含三态富结果）、线性×{`Plane`,`Triangle`,`AABB`,`OBB`,`Sphere`}、`Plane`×`Plane`（`intersect_pair` 交线 / 平行 / 重合）、线性×`Frustum` 3 对（区间）、`Frustum`×{`Plane`,`Triangle`,`AABB`,`OBB`,`Sphere`,`Frustum`} 区域重叠、`Sphere`×`Triangle` 与 `Plane`×{`Triangle`,`AABB`,`OBB`}、`Triangle`×{`Triangle`,`AABB`,`OBB`}、`AABB`×{`AABB`,`OBB`}、`OBB`×`OBB`、`Sphere`×{`Sphere`,`AABB`,`OBB`,`Plane`} 等；结果类型含 `IntersectionState`、`LinearIntersection`、`LinearTriangleIntersection`、`LinearInterval`、`CircleIntersection`、`LinearPairIntersection`、`PlanePairIntersection` |
| 视锥体 | `Frustum` 冻结朝向（法向指向内部）；`FrustumCalc` 的 `is_degenerate` / `contains` / `closest_point` / `distance_squared` / `distance` / `bounds_of`；`IntersectCalc` 的 3 对线性裁剪与 6 对区域相交；`ProximityCalc` 的 9 对最近点 / 距离 |
| CPU 加速 | x86/x64 SSE2 基线（x64 上恒可用）、编译期检测 `__FMA__` / MSVC `/arch:AVX2` 时启用 FMA；标量路径独立可用，`ID_MATH_NO_SIMD` 可关闭内部 SIMD |

**不提供的能力**：`look_at_*`、`perspective_*`、`orthographic_*`、clip / NDC / viewport 变换、深度约定、从 VP 矩阵提取视锥体、相机本体、颜色 / 材质 / 光照、物理碰撞响应、动画数据与播放。这些依赖消费方的场景与渲染 / 物理管线约定，归各自模块。以下为**延期项**（当前不提供）：重叠深度（penetration depth）、图元数据结构与相交 / 最近点结果的 `double` 模板化、新图元候选（capsule / cone / cylinder / quad）、`squad` 与对偶四元数等高级插值、公开 SIMD / 寄存器 wrapper 与批量 / SoA 入口、swizzle 表达式模板、矩阵指数 / 多项式求根 / 高精度标量、比较掩码 / 布尔向量、布局元数据运行期查询、线性代数分解（QR / SVD / LU / 特征分解 / 通用线性求解器）。此外不提供运行期 CPU 派发、序列化 / 格式化与版本查询函数。

归属判据：出现 near / far / fov / aspect / depth / clip / NDC / viewport / 屏幕像素 / 相机约定 → 渲染层；只有代数与几何（平移、旋转、缩放、TRS 组合、齐次点与方向、仿射判定、图元相交与距离） → IDMath。

## 2. 接口清单

| 头 | 内容 |
| --- | --- |
| `IDMathCore.hpp` | 插件版本宏 `0/8/0`、接口版本宏 `8`、导出宏 `ID_MATH_API`（三段式：`ID_MATH_STATIC` / `ID_MATH_EXPORTS`）、接口版本历史 |
| `IDMath.hpp` | 聚合入口：按依赖顺序包含下列全部公开头（`ProximityCalc.hpp` 在 `FrustumCalc.hpp` 之后、`IntersectCalc.hpp` 之前） |
| `IDMath/Container/Vector.hpp` | `Vector<T, N>`、`Vec2/Vec3/Vec4`、`Vec2d/Vec3d/Vec4d`、`UninitializedTag` / `kUninitialized`、`IsDecimal` / `IsArithmetic`、`kVectorAlignment<T, N>`、具名分量 `x()/y()/z()/w()` |
| `IDMath/Container/Matrix.hpp` | `Matrix<T, R, C>`、`Mat2/Mat3/Mat4`、`Mat2d/Mat3d/Mat4d`、`cofactor` / `adjugate` / `try_orthonormalize` / `is_orthogonal` / `approx_equal` |
| `IDMath/Container/Quaternion.hpp` | `Quaternion<T>`、`Quat` / `Quatd`、`AxisAngle<T>`、`EulerAngles<T>`、`TwistSwing<T>`；`identity` / `from_matrix3` / `from_matrix4` / `from_axis_angle` / `try_from_axis_angle` / `from_euler_xyz` / `from_to` / `angle_between` / `to_axis_angle` / `to_euler_xyz` / `exp` / `log` / `twist_swing` / `conjugate` / `inverted` / `try_inverted` / `normalized` / `normalize` / `try_normalize` / `try_normalized` / `rotate` / `to_matrix3` / `to_matrix4` / `nlerp` / `slerp` |
| `IDMath/Container/ContainerWrapper.hpp` | `ContainerWrapper<T>`（定长容器的具名访问基类，不是 SIMD wrapper）与概念 `IsContainerWrappable` |
| `IDMath/Geometry/2D/Position.hpp` | `Geometry2D::BasicPosition<T>`、`Position` / `Positiond`、`x()` / `y()`、位置运算符、`distance_squared` / `distance` / `lerp` |
| `IDMath/Geometry/2D/Segment.hpp` | `Geometry2D::Segment<TwoPoints|PointAndVector>` 与 `SegmentDataStructure` |
| `IDMath/Geometry/2D/Ray.hpp` | `Geometry2D::Ray{ origin, direction: Vec2 }` |
| `IDMath/Geometry/2D/Line.hpp` | `Geometry2D::Line<TwoPoints|PointAndDirection|PointAndNormal>` 与 `LineDataStructure` |
| `IDMath/Geometry/2D/Triangle.hpp` | `Geometry2D::Triangle<ThreePoints|PointAndEdges>` 与 `TriangleDataStructure` |
| `IDMath/Geometry/2D/AABB.hpp` | `Geometry2D::AABB<MinMax|CenterAndHalfExtent>` 与 `AABBDataStructure` |
| `IDMath/Geometry/2D/OBB.hpp` | `Geometry2D::OBB<CenterAndAxes|CenterAndXAxis>` 与 `OBBDataStructure` |
| `IDMath/Geometry/2D/Circle.hpp` | `Geometry2D::Circle{ center, radius }` |
| `IDMath/Geometry/2D/Polygon.hpp` | `Geometry2D::Polygon{ std::span<const Position> vertices }`（非拥有视图） |
| `IDMath/Geometry/3D/Position.hpp` | `Geometry3D::BasicPosition<T>`、`Position` / `Positiond`、`x()` / `y()` / `z()`、`xy()` / `xz()` / `yz()`、由 2D 位置 + z 构造、位置运算符、`distance_squared` / `distance` / `lerp` |
| `IDMath/Geometry/3D/Coordinate.hpp` | `Geometry3D::BasicCoordinate<T>`、`Coordinate` / `Coordinated`、`identity` / `from_origin` / `from_orientation` / `from_axis_angle` / `from_euler_xyz` / `try_from_axis_angle` / `try_from_axes` / `try_from_forward_up` / `mirrored` / `origin` / `orientation` / `set_origin` / `set_orientation` / `to_parent` / `to_local` / `inverted` / `relative_to` / `to_matrix4`、`compose` / `lerp` |
| `IDMath/Geometry/3D/Segment.hpp` | `Geometry3D::Segment<TwoPoints|PointAndVector>` 与 `SegmentDataStructure` |
| `IDMath/Geometry/3D/Ray.hpp` | `Geometry3D::Ray{ origin, direction: Vec3 }` |
| `IDMath/Geometry/3D/Line.hpp` | `Geometry3D::Line<TwoPoints|PointAndDirection>` 与 `LineDataStructure` |
| `IDMath/Geometry/3D/Plane.hpp` | `Geometry3D::Plane<PointAndNormal|NormalAndOffset>` 与 `PlaneDataStructure` |
| `IDMath/Geometry/3D/Triangle.hpp` | `Geometry3D::Triangle<ThreePoints|PointAndEdges>` 与 `TriangleDataStructure` |
| `IDMath/Geometry/3D/AABB.hpp` | `Geometry3D::AABB<MinMax|CenterAndHalfExtent>` 与 `AABBDataStructure` |
| `IDMath/Geometry/3D/OBB.hpp` | `Geometry3D::OBB<CenterAndAxes|CenterHalfExtentOrientation>` 与 `OBBDataStructure` |
| `IDMath/Geometry/3D/Sphere.hpp` | `Geometry3D::Sphere{ center, radius }` |
| `IDMath/Geometry/3D/Frustum.hpp` | `Geometry3D::Frustum{ left, right, bottom, top, near_plane, far_plane }`，每个面为 `Plane<PointAndNormal>`；法向指向视锥内部 |
| `IDMath/Calculation/ScalarCalc.hpp` | 常量 `kPi` / `kTwoPi` / `kHalfPi` / `kQuarterPi` / `kInvPi` / `kDegreesToRadians` / `kRadiansToDegrees`；`degrees_to_radians` / `radians_to_degrees` / `wrap_angle` / `is_close`（3 参数与 4 参数）/ `is_close_zero` / `is_nan` / `is_finite` / `sign` / `inverse_lerp` / `smoothstep` / `sqrt` / `abs` / `min` / `max` / `clamp` / `saturate` / `lerp` |
| `IDMath/Calculation/Geometry/GeometryTolerance.hpp` | `kGeometryZeroTolerance` / `kGeometryZeroToleranceSquared` / `kGeometryRelativeEpsilon`、`geometry_tolerance(scale)`、共享侧分类枚举 `PlaneSide` |
| `IDMath/Calculation/Container/VectorCalc.hpp` | `OrthonormalBasis<T>`、`dot` / `cross` / `length` / `length_squared` / `normalize` / `normalized_or_zero` / `try_normalized` / `distance` / `distance_squared` / `lerp` / `min` / `max` / `clamp` / `saturate` / `abs` / `reflect` / `refract` / `angle_between` / `signed_angle_2d` / `perpendicular_2d` / `project_onto` / `reject_from` / `orthonormal_basis` / `approx_equal` / `is_finite` |
| `IDMath/Calculation/Container/MatrixCalc.hpp` | `kHomogeneousWTolerance`、`homogeneous_w_tolerance<T>()`、`Trs<T>`、`translation` / `scaling` / `rotation_x_radians` / `rotation_y_radians` / `rotation_z_radians` / `rotation_axis_angle` / `rotation_quaternion` / `compose_trs` / `try_decompose_trs`、`translation_2d` / `rotation_2d_radians` / `scaling_2d` / 2D `transform_point` / `transform_direction`、`is_affine`、3D `transform_point` / `transform_direction` / `transform_homogeneous`、`try_normal_matrix` / `transform_normal`（3x3 与 4x4 入口） |
| `IDMath/Calculation/Geometry/SegmentCalc.hpp` | 2D / 3D `Segment` 的 `convert_structure` / `is_degenerate` / `origin_of` / `direction_of` / `point_at` / `parameter_of` / `length` / `midpoint` / `bounds_of` / `contains` / `closest_point` / `distance_squared` / `distance`；2D 另有 `signed_distance` / `left_normal` / `side_of` |
| `IDMath/Calculation/Geometry/RayCalc.hpp` | 2D / 3D `Ray` 的 `is_degenerate` / `origin_of` / `direction_of` / `point_at` / `parameter_of` / `contains` / `closest_point` / `distance_squared` / `distance`；2D 另有 `signed_distance` / `left_normal` / `side_of` |
| `IDMath/Calculation/Geometry/LineCalc.hpp` | 2D / 3D `Line` 的 `convert_structure` / `is_degenerate` / `origin_of` / `direction_of` / `point_at` / `parameter_of` / `contains` / `closest_point` / `distance_squared` / `distance`；2D 另有 `signed_distance` / `left_normal` / `side_of` |
| `IDMath/Calculation/Geometry/TriangleCalc.hpp` | `TriangleEdges`、`convert_structure` / `is_degenerate` / `bounds_of` / `perimeter` / `edges` / `edge` / `incenter` / `circumcenter` / `quality` / `contains` / `closest_point` / `distance_squared` / `distance` / `area` / `barycentric`；2D 有 `signed_area`，3D 有 `plane_of` 与 `triangle_normal` |
| `IDMath/Calculation/Geometry/AABBCalc.hpp` | 2D / 3D `AABB` 的 `convert_structure` / `is_degenerate` / `bounds_of` / `from_points` / `merged` / `expanded` / `center` / `half_extent` / `corner` / `contains`（点与盒）/ `closest_point` / `distance_squared` / `distance` / `transformed`；2D 有 `area`，3D 有 `volume` / `surface_area` |
| `IDMath/Calculation/Geometry/OBBCalc.hpp` | 2D / 3D `OBB` 的 `convert_structure` / `is_degenerate` / `bounds_of` / `from_aabb` / `contains`（点）/ `closest_point` / `distance_squared` / `distance` / `transformed`；2D 有 `area`，3D 有 `volume` / `surface_area` |
| `IDMath/Calculation/Geometry/CircleCalc.hpp` | 2D `Circle` 的 `is_degenerate` / `bounds_of` / `area` / `circumference` / `diameter` / `contains` / `closest_point_on_boundary` / `closest_point` / `distance_squared` / `distance` / `transformed` |
| `IDMath/Calculation/Geometry/PolygonCalc.hpp` | 2D `Polygon` 的 `is_degenerate` / `bounds_of` / `perimeter` / `signed_area` / `is_ccw` / `is_convex` / `centroid` / `edge_count` / `edge` / `closest_point_on_boundary` / `contains_boundary` / `is_self_intersecting` / `contains` / `closest_point` / `distance_squared` / `distance` / `area` / `transformed` |
| `IDMath/Calculation/Geometry/PlaneCalc.hpp` | 3D `Plane` 的 `convert_structure` / `is_degenerate` / `normal` / `offset` / `normalized` / `flipped` / `signed_distance` / `side_of` / `from_points` / `project_vector` / `reflect_vector` / `transformed` / `contains` / `closest_point` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/SphereCalc.hpp` | 3D `Sphere` 的 `is_degenerate` / `bounds_of` / `volume` / `surface_area` / `diameter` / `contains` / `closest_point_on_boundary` / `closest_point` / `distance_squared` / `distance` / `transformed` |
| `IDMath/Calculation/Geometry/FrustumCalc.hpp` | 3D `Frustum` 的 `is_degenerate` / `contains` / `closest_point` / `distance_squared` / `distance` / `bounds_of` |
| `IDMath/Calculation/Geometry/ProximityCalc.hpp` | `Geometry2D::ProximityResult`（`point_a` / `point_b` / `distance_squared` / `parameter_a` / `parameter_b`，28 字节）与 `Geometry3D::ProximityResult`（同字段，36 字节）；2D 8 类图元 36 个无序对与 3D 9 类图元 45 个无序对（含 `Frustum` 相关 9 对），每对 `closest_points` / `distance_squared` / `distance` |
| `IDMath/Calculation/Geometry/IntersectCalc.hpp` | `IntersectionState`；2D 结果 `LinearIntersection` / `LinearInterval` / `CircleIntersection` / `LinearPairIntersection`，3D 结果 `LinearIntersection` / `LinearTriangleIntersection` / `LinearInterval` / `LinearPairIntersection` / `PlanePairIntersection`；全部配对的 `intersects` / `intersect(..., out)` / `intersect_pair` 入口 |
| `IDMath/Detail/` | 实现细节，**不属于公开契约**，消费者不要包含：`XxxImpl.hpp`（对应公开头的模板 / `constexpr` 实现，由公开头末尾自行包含）、`Simd.hpp`（内部 SIMD 层）、`ScalarMath.hpp`（标量数学与 NaN 安全比较）、`GeoCalcCommon.hpp`（图元实现共享的内部辅助：`scale` 折叠、有限性判定、参数夹取 / 区间求交、SAT 单轴判定、线性 × 圆 / 球解算核）、`GeoCalcChecker.hpp`（`convert_structure` 完整性的编译期检查） |

公开头只是接口：声明 + 一行式访问器（`operator[]` / `data()` / 迭代器 / 具名分量）以及静态常量。带逻辑的实现全部在同名的 `IDMath/Detail/XxxImpl.hpp` 中（三处例外：`ContainerWrapper.hpp` 的成员全是单表达式转发；`GeometryTolerance.hpp` 只有常量、枚举与一行 `geometry_tolerance`；`IDMathCore.hpp` 只有宏），由公开头在**末尾**包含，因此包含公开头就已自包含；`IDMath.hpp` 只列公开头，不列任何 `Detail/` 文件。

`ID_MATH_API` 是三段式导出宏：定义 `ID_MATH_STATIC` 时展开为空；`ID_MATH_EXPORTS` 时为导出方；其余为消费方。静态形态宏由本插件的构建目标向消费者传递，消费者不要自行定义任一形态宏。

### 2.1 `include/` 与 `src/` 的分工

“什么必须留在头里”只有两条理由：**是模板**，或者**必须能在常量表达式里求值**。其余实现一律放在 `src/`，公开头只留声明。

| 位置 | 内容 | 为什么在这里 |
| --- | --- | --- |
| `include/`（公开头） | 类型 / 函数签名、类型别名、常量、POD 载体、一行式访问器 | 接口；“看清楚能调什么”不需要读实现 |
| `include/IDMath/Detail/XxxImpl.hpp` | 容器、标量 / 向量 / 矩阵变换、点 / 标架、图元结构与图元运算、最近点 / 距离与相交的模板 / `constexpr` 实现；`GeoCalcCommon.hpp` 是图元与相交层共享的内部辅助（`scale` 折叠、有限性、参数夹取、SAT 单轴、线性 × 圆 / 球解算核），只被实现头包含 | 模板；或 `constexpr` 函数——`constexpr` 定义不可见时无法在编译期求值，只能留在头里（但不必留在公开头） |
| `src/Container/Quaternion.cpp` | `from_axis_angle` / `try_from_axis_angle` / `from_euler_xyz` / `slerp` / `angle_between` / `to_axis_angle` / `to_euler_xyz` / `exp` / `log` | 依赖 `sin`/`cos`/`acos`/`asin`/`atan2`/`exp`，C++20 下不是常量表达式 |
| `src/IDMath.cpp` | 契约自检：布局（`sizeof` / `alignof`）、平凡可拷贝、standard layout，以及各类常量表达式断言（标量 / 向量 / 四元数零安全入口、POD 载体、点 / 标架 / TRS / 矩阵变换、图元结构往返与图元运算、图元对最近点 / 距离、相交结果类型 / 三态富结果、`Frustum` 查询 / 相交 / 距离） | 把本文件第 3、4、7 节的承诺变成 `static_assert`，改坏时在构建库阶段就失败 |

结论：**包含 `Quaternion.hpp` 并调用依赖三角 / 指数函数的成员必须链接 `IDMath`**；其余纯 `constexpr` 用法可以只靠头文件完成。显式实例化只有 `float` / `double` 两份（`IsDecimal` 已把模板参数限定为这两者）。

## 3. 约定（容易踩的点）

### 3.1 标量、比较与角度

- **角度一律弧度**：名字带 `radians` 的入口以弧度为输入或输出；`degrees_to_radians` / `radians_to_degrees` 与 `kDegreesToRadians` / `kRadiansToDegrees` 是唯一以度参与的入口。常量族 `kPi<T>` 等对 `float` 与 `double` 各自取最精确可表示值，不存在 `double` 常量降到 `float` 的二次舍入。
- **`is_close` 双口径**：三参数 `is_close(a, b, eps = 4*epsilon(T))` 是相对口径 `|a-b| <= eps * max(1, |a|, |b|)`；四参数 `is_close(a, b, abs_eps, rel_eps)` 是绝对 + 相对口径 `|a-b| <= abs_eps + rel_eps * max(|a|, |b|)`（相对项不含 `max(1, …)` 下限）。两者在 `a == b` 时恒真；NaN 输入与只有一侧非有限的输入返回 `false`；两侧同为同号 ±inf 时由 `a == b` 命中。
- **`wrap_angle` 值域**：返回值保证落在 `[-π, π)`（`π` 折回为 `-π`）或 `quiet_NaN()`。NaN、±inf 输入返回 NaN；极大有限输入（折回残差非有限，或单次 ±2π 修正后仍越界）也返回 NaN——输入量级已无小数位时折回不可靠，不返回越界值。
- **`sqrt`**：运行期等价 `std::sqrt`；编译期走 Newton 迭代，可在常量表达式求值；负数返回 NaN、`+0` 返回 `+0`、`+inf` 返回 `+inf`。

### 3.2 向量

- **`operator/` 与单位化的舍入**：浮点 `Vector::operator/`、`normalized()` / `normalize()` / `try_normalize()` / `try_normalized()` 统一按“乘倒数”实现（一次除法 + N 次乘法）。常规量级下与逐分量除法相差 ≤1 ulp；极小 / 次正规除数（长度）下倒数可能溢出为 `inf`，结果可能与逐分量除法不同。
- **零与溢出安全**：`normalized()` / `normalize()` 对零向量产生 NaN 分量；`try_normalized(out)` / 自由 `try_normalized(v, out)` 在长度平方不大于 `Vector::kZeroToleranceSquared`（float `1e-12`、double `1e-24`）、下溢到零、长度平方非有限（极大分量溢出为 `inf`）或含 NaN 时返回 `false` 且**不修改 `out`**；`normalized_or_zero()` 在这些情形返回零向量。`try_normalize()`（就地）同判据，失败时不修改 `*this`。
- **量级前提**：`try_normalized`、`orthonormal_basis`、`Quaternion::from_to` 等基于长度平方的入口要求输入最大分量不超过 `sqrt(max(T))` 量级（否则 `length_squared()` 溢出为 `inf`，按失败返回 NaN / `false`）。`normalized()` 与 `angle_between()` 不做该判据，极端量级下会给出错误值（零向量或 `π/2`），调用方需保证量级。
- **2D 辅助**：`signed_angle_2d(from, to)` = `atan2(cross(from, to), dot(from, to))`，值域 `(-π, π]`，**逆时针为正**；`perpendicular_2d(v)` = `(-y, x)`（逆时针 90°，与 2D 图元 `normal = ccw(direction)` 一致）；`project_onto` / `reject_from` 对 `onto` 不做单位化要求。`angle_between`、`signed_angle_2d`、`perpendicular_2d`、`project_onto`、`reject_from` 对零向量 / 非有限输入按各自文档返回 NaN；`orthonormal_basis` 对零法向、非有限或溢出返回全 NaN 切向量。
- **`reflect` / `refract`**：不做参数校验，前提是法向 `n` 为单位向量（`refract` 另要求入射向量为单位向量且指向入射侧）；全反射时 `refract` 返回零向量。

### 3.3 矩阵、齐次与变换

- **存储与乘序**：矩阵行优先存储，`m * v` 是列向量约定的 `M·v`，平移在最后一列（3D 第 4 列、2D 第 3 列）；复合顺序是“右边的先作用”：`compose(lhs, rhs)` 与 `q1 * q2` 一样**先 `rhs` 后 `lhs`**。
- **齐次 `w`**：`w = 1` 为点、`w = 0` 为方向；`transform_point` 做齐次除法，`|w| <= w_tol` 判退化，其中 `float` 用 `kHomogeneousWTolerance`、模板版本用 `homogeneous_w_tolerance<T>()`（两者均为 `4 * epsilon(T)` 的**绝对**阈值，不是相对阈值）；退化时返回 `bool` 的重载返回 `false` 且不修改 `out`，值返回重载给出 NaN 分量。`transform_homogeneous` 返回原始 `M·v`，不做除法也不判退化。`is_affine` 判据是末行**逐位**等于 `(0,0,0,1)` 且全部元素有限（不做容差）。
- **`homogeneous_w_tolerance<T>()`**：函数模板而非 `k` 前缀常量（`kHomogeneousWTolerance` 仅有 `float` 版本）；`float` 实例与 `kHomogeneousWTolerance` 相等。
- **欧拉角与万向锁**：顺序固定为 `R = Rz(z) * Ry(y) * Rx(x)`（`x` 为 roll、`y` 为 pitch、`z` 为 yaw），与 `Quaternion::from_euler_xyz` 一致。`to_euler_xyz` 在万向锁 `|sin(y)| >= 1 - 16 * epsilon(T)` 时约定 `z = 0`、`y = ±π/2`，`x` 由剩余分量合成（`sin(y) = +1` 时 `x = atan2(R01, R02)`，`sin(y) = -1` 时 `x = atan2(-R01, -R02)`）；常规分支 `y = asin(clamp(2(wy - xz), -1, 1))`、`x = atan2(R21, R22)`、`z = atan2(R10, R00)`。`to_euler_xyz` 假定四元数已单位化；零四元数与非有限输入返回 NaN 三角。
- **手性与旋转正方向**：默认手性为右手坐标系；3D 绕 +X / +Y / +Z 按右手螺旋（与 `Quaternion<T>::from_axis_angle` 一致）；2D 逆时针为正角（`ccw(v) = (-y, x)`、`direction = cw(normal)`），`rotation_2d_radians` 左上 2x2 为 `[[cos, -sin], [sin, cos]]`。
- **法线与方向**：刚体标架下线性部分只有旋转，逆转置等于旋转本身，局部法线直接走 `BasicCoordinate::to_parent` / `to_local` 的 `Vector` 重载；非均匀缩放要另走仿射入口。批量用法：在逐法线循环前按矩阵调用一次 `try_normal_matrix(matrix, normal_matrix)`，循环里用 `transform_normal(normal_matrix, normal)` 直接乘；4x4 `transform_normal(matrix, normal, out)` 每次调用都会重复求逆，不适合逐法线循环。奇异判定复用 `Matrix<T, 3, 3>::invert` 的尺度相关阈值。
- **标架语义**：`Geometry3D::BasicCoordinate<T>` 只承载刚体变换（原点 + 单位四元数朝向），构造与 `set_orientation` 时就地归一；不承载手性、单位与父标架。`try_from_forward_up` 约定局部 +Z 对准 `forward`、局部 +X = `up × forward`（右手基），`forward` 保持精确、`up` 被 Gram–Schmidt 正交化。`try_from_axes` 接受三轴参考方向：x 归一化、y 对 x 正交化、z 取 `x × y` 所以输出恒为右手基；输入的 `z_axis` 只参与手性判定（要求 `z_axis · (x × y) > 0`），不要求单位长度，模长只影响零向量 / 溢出判据。`mirrored()` 是关于 parent 空间 `z = 0` 平面的镜像：位置 `z` 取反、朝向四元数 `(x, y, z, w)` 变为 `(-x, -y, z, w)`（等价 `M · R · M`，`M = diag(1, 1, -1)`），结果仍是单位四元数的“右手系镜像表示”，不另立手性字段。矩阵层的镜像 / 反射只由 `scaling` / `scaling_2d` 的负分量表达，不另设镜像 API。
- **TRS 与分解**：`Trs<T>` 默认是单位变换（平移 0、旋转 identity、缩放 1）；`compose_trs(trs)` 语义为 `T * R * S`（先缩放、再旋转、最后平移），左上 3x3 每列是 `R` 的对应列乘以 `scale` 对应分量。`try_decompose_trs` 只接受无剪切的 `R·S` 线性部分：末行不逐位等于 `(0,0,0,1)`、含非有限元素、任一列长度为零、或三列归一化后不正交（点积绝对值超过 `Matrix<T, 3, 3>::kRelativeEpsilon`）都返回 `false` 且不修改 `out`。负缩放 / 反射约定：`scale.y` / `scale.z` 恒为非负，反射统一归入 `scale.x` 的符号（`det < 0` 时 `scale.x = -|col0|`），输出的 `rotation` 恒为右手旋转。
- **标量实参推导**：`MatrixCalc` 中标量形参保留 `T` 推导，`rotation_x_radians(0.5f)` 这类实参必须本身就是 `float` / `double`，整数字面量 `2` 推不出 `T`；`BasicPosition<T>` 的 `operator*` / `operator/` / `lerp` 标量形参位于 `std::type_identity_t<T>` 非推导上下文，因此 `p * 2`、`2 * p`、`p / 2`、`lerp(p, q, 0.5)` 可用；`Geometry3D::lerp(a, b, t)` 的 `t` 仍参与 `T` 推导（free function 的三个形参均为 `BasicCoordinate<ScalarType>` / `ScalarType`），必须与标架同型实参（`float` 标架配 `0.5f`），不带 `f` 的 `0.5` 推不出 `T`；`BasicCoordinate::from_axis_angle(origin, axis, radians)` 是类模板的静态成员，`T` 由类模板固定，`radians` 接受字面量隐式转换。
- **求逆**：`invert(Matrix&)` 返回是否成功，失败时不修改输出；`inverted()` 是便捷形式，失败时返回零矩阵。奇异判定用**尺度相关**阈值（`|det| > eps × 各行最大元素之积`，`kRelativeEpsilon`：float `1e-6`、double `1e-12`）。4x4 且末行为 `(0,0,0,1)` 时走仿射快路径（只对左上 3x3 求逆，平移列换成 `−A⁻¹·t`，判定尺度只看左上 3x3）；只有纯平移（`A = I`）时平移列才等于简单取反。

### 3.4 四元数

- 默认构造是单位四元数；内部按 `(x, y, z, w)` 存放；`q1 * q2` 表示先 `q2` 后 `q1`；`rotate(v)` 等价 `to_matrix3() * v`。`rotate` / `to_matrix3` / `to_matrix4` / `to_axis_angle` / `to_euler_xyz` 假定已单位化。
- **失败语义**：`normalized()` / `normalize()`、`inverted()` 对零四元数产生 NaN 分量；`from_axis_angle` 对零轴产生 NaN；`from_matrix3/4` / `from_to` 对非有限输入（及 `from_to` 的零方向）返回 NaN 四元数；`to_axis_angle` / `to_euler_xyz` / `log` / `angle_between` 对零四元数或非有限输入返回 NaN；需要判定用 `try_normalize` / `try_normalized` / `try_inverted` / `try_from_axis_angle`（返回 `bool`，失败时不修改输出）。
- **`try_normalized` / `try_normalize` 量级前提**：长度平方非有限（最大分量使 `length_squared()` 溢出为 `inf`）时按失败返回 `false`，不再写出零四元数；`try_inverted` 未加有限性判定——长度平方溢出为 `inf` 时仍返回 `true` 并把逆写为零四元数（已知限制，见第 7 节）。
- **`twist_swing(axis)`**：返回 `q = swing * twist`（先施加 `twist` 再 `swing`），`twist` 绕给定轴。零轴、非有限轴、非有限四元数或零四元数时 `twist` / `swing` 分量全为 NaN。投影退化判据为投影 `(虚部·axis) * axis + w` 的长度平方 `w² + (虚部·axis)² <= kZeroToleranceSquared`：`w == 0`（数学奇异点：180° 旋转且绕该轴无扭转分量，含虚部近垂直于 `axis` 而投影落容差带内的情形）回退 `twist = identity()`、`swing = q`；`w != 0` 但投影落容差带内时返回 NaN 分量。
- **角度 / 轴角 / `from_to` / `exp` / `log`**：`to_axis_angle` 角度总在 `[0, π]`（实部为负时取 `-q`），零旋转轴取 `(0, 0, 1)`；`from_to` 对同向返回单位四元数、反向取与 `from` 最不对齐的坐标轴叉积确定轴，零方向或非有限输入返回 NaN（量级前提见 3.2）；`exp` / `log` 为主分支约定（零旋转 `log` 为零四元数、180° 且虚部为零轴取 `(1, 0, 0)`）。
- **`slerp` / `nlerp`**：`slerp` 沿最短路径（`q` 与 `-q` 等价），`t == 0` 精确返回 `from`、`t == 1` 精确返回经最短路径修正后的 `to`；两端重合时退化为 `nlerp`。`nlerp` 是无三角函数的归一化插值。

### 3.5 图元与图元运算

- **图元是纯数据**：2D / 3D 图元都是平凡可拷贝、standard layout 的数据载体，不带成员函数、不做运行期校验；结构换算统一走 `XxxCalc.hpp` 的 `convert_structure<From, To>`（多表示图元给出全部有向特化）。`Polygon` 是非拥有视图（`std::span`，不分配、不复制），只借用调用方顶点数组，顶点生命周期必须覆盖 `Polygon` 及其全部使用；顶点按环绕顺序，闭合边由尾点连回头点隐含、不重复存首点。
- **容差口径**：唯一来源是 `GeometryTolerance.hpp`，消费者不要另定 eps。退化判据（零方向 / 零法向 / 共线三角形 / 非法 AABB / 零朝向四元数等）用零容差 `kGeometryZeroTolerance = 1e-6` 及其平方 `kGeometryZeroToleranceSquared = 1e-12`；`Circle` / `Sphere` 退化以 `!(radius > 0)` 判定（零半径、负半径、NaN 都是退化，正小半径不套零容差）；边界近似判定（包含、相切、平行、共面）用 `tol = geometry_tolerance(scale) = kGeometryRelativeEpsilon * max(1, |scale|)`，`kGeometryRelativeEpsilon = 1e-5`。每个函数的 `scale` 取该次调用参与计算的全部输入数值（入参点、图元位置 / 半径 / 半尺寸 / 轴 / 平面 `offset` 等）的绝对值最大值，具体构成写在各函数文档块；`OBB` 的点包含（`contains(obb, point)`）的 `scale` 含入参 `point`。
- **退化判据**：`Triangle` 共线用尺度无关的相对判据 `|cross(ab, ac)| <= kGeometryRelativeEpsilon * |ab| * |ac|`（2D / 3D 同口径，非有限输入退化）；`Polygon` 退化 = 顶点数 `< 3` 或任一顶点含非有限分量（共线多边形 `area = 0` 但非退化）；`Ray` / `Line` / `Segment` 方向（或线段端点差）长度平方不大于 `kGeometryZeroToleranceSquared` 退化；`Plane` 法向退化；`AABB` 逐轴 `min > max` 退化；`OBB` 负半尺寸或零朝向四元数退化（轴正交 / 单位性仍是调用方前提）；`Frustum` 任意平面退化（含 NaN / ±Inf）即退化。
- **前置条件**（不做运行期校验）：`OBB` 轴两两正交且单位、`AABB` 逐轴 `min <= max`、`Plane` 非零法向、`Circle` / `Sphere` 正半径、`Polygon` 顶点生命周期与环绕、`Frustum` 六平面能否围成有效视锥。
- **`contains` 的等价定义**：每个图元的 `contains(prim, point)` 严格等价于 `distance_squared(prim, point) <= tol * tol`（同一 `scale` 定义），不是逐轴独立放宽的容差。
- **最近点与距离**：实体与 1D 图元的内部点 / 投影约定见各头文档；`distance_squared` 对绝大多数图元内部不开方；**`Circle` / `Sphere` 的 `distance_squared` 对外部点内部含一次开方**（`(|p - c| - r)²`，与 `closest_point` 同源）；`distance` 恒为 `sqrt(distance_squared)`。2D `Polygon` 不要求凸，内部判定用奇偶（even-odd）规则，`closest_point` 在内部返回 `point` 本身、外部返回闭合边界最近点；`closest_point_on_boundary` 与内部单趟查询共用同一单边辅助（逐位等价）。
- **图元查询失败语义**：退化（含非有限分量）输入不抛异常、不设错误码——`contains` 返回 `false`，`closest_point` / `distance_squared` / `distance` / `area` / `triangle_normal` / `barycentric` / `signed_area` / `perimeter` / `centroid` / `incenter` / `circumcenter` / `quality` 等数值查询返回 `quiet_NaN()`（`Position` / `Vec` 为各分量 NaN）；`bounds_of` 一般按字段 / 顶点直接计算不做退化失败，只有空 `Polygon` 返回全 NaN AABB；`Frustum` 的 `bounds_of` 额外要求非退化、有界且有效顶点数 `>= 4`，否则全 NaN。`transformed` 的失败与退化按各自文档块（`Polygon::transformed` 写入调用方缓冲并返回是否成功；`Circle` / `Sphere::transformed` 仅当线性部分是 `s * R`（`s > 0` 均匀缩放 + 右手旋转）时成功，非均匀缩放、剪切、镜像（`det <= 0`）、矩阵非仿射、图元退化或非有限输入时返回各分量全 NaN 的结果）。

### 3.6 图元对最近点 / 距离（`ProximityCalc.hpp`）

- **入口与实参顺序**：2D 8 类图元、3D 9 类图元各取无序对（含同类对）：2D 36 对、3D 45 对（含 `Frustum` 相关 9 对），每对 3 个入口共 243 个函数，全部 `ID_FORCEINLINE constexpr noexcept`、按值返回、无分配。**每个无序对只提供一种实参顺序**（固定总序）：2D 为 `Line` < `Ray` < `Segment` < `Triangle` < `AABB` < `OBB` < `Circle` < `Polygon`；3D 为 `Line` < `Ray` < `Segment` < `Plane` < `Triangle` < `AABB` < `OBB` < `Sphere`；`Frustum` 相关的 9 对恒为 `Frustum` 在前（另一侧按 `Line` / `Ray` / `Segment` / `Plane` / `Triangle` / `AABB` / `OBB` / `Sphere` / `Frustum` 的上述顺序）。
- **集合语义**：距离是两图元**集合间**最小欧氏距离（`Line` 整条直线、`Ray` 半直线、`Segment` 线段、`Plane` 整张平面、`Circle` 为填充圆盘、`Triangle` / `AABB` / `OBB` / `Polygon` 为填充区域、`Sphere` 为填充球、`Frustum` 为六半空间交集）。`point_a` / `point_b` 分别是 A / B 上达到该距离的见证点，`distance_squared` 恒等于 `|point_a - point_b|²`（由最终见证点算出）。
- **`ProximityResult` 字段语义**：`parameter_a` / `parameter_b` 在对应图元为 `Line` / `Ray` / `Segment` 时是规范参数（直线 `(-∞, +∞)`、射线 `[0, +∞)`、线段 `[0, 1]`，与各图元 `point_at` / `parameter_of` 同口径），取值为 `parameter_of(图元, 侧见证点)`；因此 `point_at(图元, 参数)` 与见证点在 1 ulp 量级一致（参数由见证点重算，不承诺逐位相等）。其余无参数图元（`Plane` / `Triangle` / `AABB` / `OBB` / `Circle` / `Sphere` / `Polygon` / `Frustum`）的参数恒为 NaN；`Frustum` 侧的 `parameter_a` 恒为 NaN。
- **线性参数域**：`ProximityCalc` 内线性核的参数定义域（线段 `[0, 1]`、射线 `[0, +∞)`）按**精确比较**处理，不套 `geometry_tolerance`（与相交层的参数域夹取是两套口径）。
- **重叠 / 包含的确定性见证**：`distance_squared == 0` 时两侧见证为同一个公共点（`point_a == point_b`），公共点的选法按图元类型固定（线性 × 线性取交点或固定顺序候选；`Circle` / 形状等取最近点 / 包含判定；`AABB` × `AABB` 取逐轴重叠下界；凸区域两两先顶点包含、再边对扫描、再做穿透 / 面相交判定：盒 × 盒 15 轴 SAT、三角 × 盒 13 轴 SAT、三角 × 三角 11 轴 SAT 加共面 6 个面内边法向补充轴等；详见 `ProximityCalc.hpp` 头部）。因容差内判为近重叠时，公共见证点可能只落在两侧各自的容差邻域内。
- **容差与失败语义**：不新增容差取值；包含 / 重叠沿用对应图元的 `contains`（含 `geometry_tolerance(scale)`），线性平行判据沿用 `|cross(d_a, d_b)| <= kGeometryRelativeEpsilon * |d_a| * |d_b|`（3D 线性 × 平面用 `|dot(d, n)|`、平面 × 平面用 `|cross(n_a, n_b)|`，均为相对 eps 的非精确比较），圆的形状距离用精确判据 `|q - center| <= radius`（`Sphere` 同口径），`AABB` × `AABB` 逐轴与线性 × `AABB` / `OBB` 的 slab 相交判定为精确比较。退化或非有限输入返回五个字段全为 NaN 的结果。因此落在对方 `contains` 容差内的近接触按重叠处理（`distance_squared == 0`）。
- **复杂度**：线性 / 圆 / 凸多边形两两为 O(1) 解析式或固定常数个顶点 / 边对（`AABB` × `OBB`、`OBB` × `OBB` 各 16 对边）；`Polygon` 相关对中线性 × `Polygon` 与 `Circle` × `Polygon` 为 O(n)，凸多边形 × `Polygon` 与 `Polygon` × `Polygon` 为 O(n·m)（无空间加速）；`Frustum` 相关对为 O(1) 但常数较大（顶点上限 20、棱上限 15，`Frustum` × 凸区域最多 180 个棱对、`Frustum` × `Frustum` 最多 225 个棱对）；全部无分配、`Polygon` 只借用调用方顶点。
- **`Frustum` 相关的失败语义**：视锥退化、另一侧退化 / 非有限，或**视锥区域无界**时，9 对全部返回五字段全 NaN 的结果。无界视锥上 `contains` 对区域内点仍可为真，但 `closest_point` / `distance_squared` / `distance` / `bounds_of` 与 9 对距离一律走失败通道返回 NaN（有界检查先于 `contains`，不论参考点在区域内还是区域外）；判据见第 7 节第 9 条。

### 3.7 图元相交（`IntersectCalc.hpp`）

- **入口形态**：每个非区域重叠的 pair 提供 `intersects(...)` 与 `intersect(..., Out& out)`；多结果入口统一命名 `intersect_pair(...)`，按值返回小 POD；区域重叠类 pair 只提供 `intersects`。每对只提供一种实参顺序：`Circle` / 线性图元 / `Plane` 在前，随后依次为 `Triangle`、`AABB`、`OBB`、`Polygon`（`AABB` 在 `OBB` 前，`Triangle` 在 `AABB` / `OBB` 前）；`Frustum` × 线性 / 区域恒为 `Frustum` 在前。所有函数 `ID_FORCEINLINE constexpr noexcept`。
- **线性图元的规范参数**：`Line` 的 `o = point`（`TwoPoints` 为 `first`、`d = second - first`；2D `PointAndNormal` 的 `d` 与 `convert_structure` 到 `PointAndDirection` 一致）、`Ray` 的 `o = origin`、`d = direction`、`Segment` 的 `o = start`、`d = end - start`（或 `direction`）；参数域分别为 `Line` `(-∞, +∞)`、`Ray` `[0, +∞)`、`Segment` `[0, 1]`。
- **参数容差与见证重建**：参数在 `kGeometryZeroTolerance`（`1e-6`）内越出定义域时夹到定义域边界，超出容差返回 `false`；2D 线性 × 线性同时收敛 `t` 与 `s`，`point` 用第一个图元夹取后的 `t` 重建；3D 线性 × 平面 / 三角形 / 盒 / 球用夹取后的 `t`；3D 线性 × 三角形的 `u` / `v` 重心容差同为 `kGeometryZeroTolerance`（`u + v` 上界为 `1 + 2 * kGeometryZeroTolerance`），不夹取，容差内可轻微越界。
- **失败语义（R1 收敛）**：退化输入（按 `GeometryTolerance.hpp` 与各图元 `is_degenerate`）、**非有限输入（NaN / ±Inf）一律失败**：布尔入口返回 `false`，`intersect(..., out)` 不修改 `out`，富结果返回 `state == None` 且其余字段全部为 NaN；3D slab 不再出现“NaN 输入失败开放”。相交但没有唯一见证（共线、共面内重叠、线在平面内、平行等）也返回 `false` 且不修改 `out`。`intersects` 与 `intersect(out)` 共用同一判据，`intersects` 不重建见证。
- **相切判定（R7 收敛）**：线性 × `Circle` / `Sphere` 的相切判定与 `Circle`×`Circle` / `Sphere`×`Sphere` 统一为相对容差口径：圆心 / 球心到线性图元（含参数定义域）点集的距离不超过 `radius + tol`（`tol = geometry_tolerance(scale)`，`scale` 含线性图元原点 / 方向与圆 / 球参数）；`disc > 0` 但两实根整体落在有界定义域之外时同样按定义域内最近点与 `radius + tol` 判定；`Circle`×`Circle` 判定为 `|r_a - r_b| - tol <= distance <= r_a + r_b + tol`。参数域越界按 `kGeometryZeroTolerance` 夹取后仍按该口径判相切。
- **容差带内单点近似见证**：线性 × 圆 / 球相切与 `Circle`×`Circle` / `Sphere`×`Sphere` 容差内相切给出单点（`LinearInterval` 的 `t_near == t_far` 或 `CircleIntersection` 的 `point0 == point1`）是容差内的**近似见证**，不保证精确落在圆面 / 球面上（线性侧取切点参数或定义域内最近点参数，两圆 / 两球由标准求交式给出）。
- **`LinearInterval` 语义**：已与线性图元的参数定义域求交，`t_near <= t_far`；两端通常为有限值，唯一例外是 `Frustum` 无界时线性裁剪端点可为 `±infinity`（极端量级导致的溢出按非有限输入失败）。线性 × 多边形时 `[t_near, t_far]` 是沿所在直线与闭合边界相交参数的**包络**（两端外扩 `tol / |d|`），是填充内参数集合的超集：凹多边形有多个内部段时不区分间隙；需要精确判定时用 `intersects`（奇偶填充精确判定）。线性 × 三角形 / `AABB` / `OBB` 给真实的进入 / 离开参数区间；三角形走逐边半空间外扩，与多边形的包络口径在临界输入上可能不完全等价。
- **三态 / 富结果**：`IntersectionState`（`enum class : std::uint8_t`，1 字节）：`None`（公共点集为空：相离、平行不重合、异面、退化 / 非有限输入）、`Point`（唯一一点）、`Line`（一条直线，只由 `Plane`×`Plane` 成线产生）、`Overlap`（共线 / 共面重叠且至少一方有界，给出双方参数区间）、`Coincident`（两图元点集完全相同）；`Count` 是哨兵，不是几何状态。富结果 `LinearPairIntersection`（2D 40 字节、3D 48 字节，`state` 后有 3 字节对齐填充）与 `PlanePairIntersection`（28 字节，`state` 后有 3 字节对齐填充）的字段语义写在各类型文档块；它们不改变 `intersects` / `intersect(..., out)` 仍只表达“唯一交点 / 唯一见证”的语义。`Plane`×`Plane` 交线的 `direction` 是 `normalize(cross(n_a, n_b))`（朝向由输入平面顺序决定），`point` 是交线上离世界原点最近的点（原点在交线上的正交投影）。
- **区域重叠容差**：`tol = geometry_tolerance(scale)`，`scale` 取两图元全部坐标分量、半径、半尺寸（以及 `OBB` 局部轴 / 朝向四元数分量）的绝对值最大者；逐轴 / 投影分离判定按单位轴投影距离带 `tol` 比较，容差内相切算 `true`；`AABB`×`AABB` 逐轴、2D 线性 × `Triangle` / `AABB` / `OBB` / `Polygon` 与 3D 线性 × 盒 / 球 / 视锥的 slab / 裁剪、SAT 区域重叠各自判据见函数文档块。`AABB`/`OBB`/`Triangle` × `Polygon` 为 O(n)，`Polygon`×`Polygon` 为 O(n·m)，均无分配。
- **`Frustum` 相交**：`Frustum` × `Line` / `Ray` / `Segment` 给线性裁剪区间（无界视锥也可用，端点可为 `±infinity`）；`Frustum` × `Plane` / `Triangle` / `AABB` / `OBB` / `Sphere` / `Frustum` 的区域重叠以冻结朝向（法向指向内部）为前提，判据为 `distance_squared(frustum, shape) <= tol²`，无界或退化时距离平方为 NaN、运行期比较不成立即返回 `false`。无界判据：六法向秩为 3 时，对每对法向的极端方向 `±cross(n_a, n_b)` 枚举，先跳过叉积落在相对容差内的近共面（近平行）法向对，再跳过贡献该方向的两个自约束，其余四个约束均按相对容差 `dot(n_k, d) >= -kGeometryRelativeEpsilon * |n_k| * |d|` 判定，全部成立即存在平移方向、判为无界；详见第 7 节第 9 条。

### 3.8 特性、ISA 与回落

- **可用 ISA**：x86/x64 SSE2 基线（x64 上恒可用）；编译期检测到 `__FMA__`（GCC）或 `/arch:AVX2`（MSVC）时启用 FMA 路径；其余平台 / 架构自动回落到纯标量路径。
- **回落方式**：标量路径独立可用且是语义定义面；`Detail/Simd.hpp` 只在 `Detail/` 内部，任何公开能力都有一条只依赖标准 C++ 的标量实现。消费者可在自己的构建里定义 `ID_MATH_NO_SIMD` 关闭内部 SIMD，库随即回落到纯标量实现，公开接口与可观察语义不变；常量求值始终走标量路径。
- **无运行期派发**：一份二进制只对应一套编译期指令集，不探测 CPU、不做运行期择优。
- **无公开 SIMD / 批量入口**：公开面不暴露 SIMD / 寄存器 wrapper、批量或 SoA 入口；`ContainerWrapper<T>` 是定长容器的具名访问基类（只转发下标、不改变内存布局），不是 SIMD wrapper。

## 4. 布局与对齐

全部列出类型的 `sizeof` / `alignof` / padding 由 `src/IDMath.cpp` 的 `static_assert` 固定；表中类型均为平凡可拷贝、standard layout（点、标架、`Trs`、`AxisAngle` / `EulerAngles` / `TwistSwing` / `OrthonormalBasis`、全部图元、`ProximityResult` 与相交结果类型另有 `std::is_trivially_copyable_v` / `std::is_standard_layout_v` 断言；容器族的 `Vec2` / `Vec3` / `Mat2` / `Mat3` / `Mat4d` 等只断言 `sizeof` / `alignof`，`Vec4` / `Mat4` / `Quat` 另断言平凡可拷贝）。`Polygon` 为 `std::span` 视图，`sizeof` / `alignof` 随 `std::span`。对齐策略：对象大小是 16 的整数倍且元素数 ≥ 4 时才 `alignas(16)`（`Vec4` / `Vec4d` / `Mat2` / `Mat4` / `Mat2d` / `Mat4d` / `Quat` / `Quatd`），`Vec3` 保持 12 字节自然对齐；含 `Quat` / `alignas(16)` 成员的结构体按成员对齐向上取整。未列出的步长 / padding 不在契约内。

| 类型（`float` 版，除注明） | `sizeof` | `alignof` | padding / 说明 |
| --- | --- | --- | --- |
| `Vec2` / `Vec3` / `Vec4` | 8 / 12 / 16 | 4 / 4 / 16 | 无 padding |
| `Vec2d` / `Vec3d` / `Vec4d` | 16 / 24 / 32 | 8 / 8 / 16 | 无 padding |
| `Mat2` / `Mat3` / `Mat4` | 16 / 36 / 64 | 16 / 4 / 16 | 行优先紧凑存储，无 padding |
| `Mat2d` / `Mat3d` / `Mat4d` | 32 / 72 / 128 | 16 / 8 / 16 | 同上 |
| `Quaternion<T>`（`Quat` / `Quatd`） | 16 / 32 | 16 / 16 | 4 个标量，无 padding |
| `AxisAngle<T>` | 16 / 32 | 4 / 8 | 轴（`Vector<T,3>`）+ 角，无 padding |
| `EulerAngles<T>` | 12 / 24 | 4 / 8 | 3 个标量，无 padding |
| `TwistSwing<T>` | 32 / 64 | 16 / 16 | 两个四元数，无 padding |
| `OrthonormalBasis<T>` | 24 / 48 | 4 / 8 | 两个 `Vector<T,3>`，无 padding |
| `Trs<T>` | 48 / 96 | 16 / 16 | `translation`（12/24）+ 4/8 字节对齐填充 + `rotation` + `scale` + 尾部填充到 16 倍数 |
| `Geometry2D::BasicPosition<T>`（`Position` / `Positiond`） | 8 / 16 | 4 / 8 | 与 `Vector<T,2>` 布局一致，无 padding |
| `Geometry3D::BasicPosition<T>`（`Position` / `Positiond`） | 12 / 24 | 4 / 8 | 与 `Vector<T,3>` 布局一致，无 padding |
| `Geometry3D::BasicCoordinate<T>`（`Coordinate` / `Coordinated`） | 32 / 64 | 16 / 16 | `orientation`（16/32，align 16）在前、`origin`（12/24）在后，尾部 4 / 8 字节填充 |
| `Geometry2D::Ray` / `Line<TwoPoints>` / `Line<PointAndDirection>` / `Line<PointAndNormal>` | 16 | 4 | 无 padding |
| `Geometry2D::Triangle<ThreePoints>` / `Triangle<PointAndEdges>` | 24 | 4 | 无 padding |
| `Geometry2D::AABB<MinMax>` / `AABB<CenterAndHalfExtent>` | 16 | 4 | 无 padding |
| `Geometry2D::OBB<CenterAndAxes>` / `OBB<CenterAndXAxis>` | 32 / 24 | 4 | 无 padding |
| `Geometry2D::Circle` | 12 | 4 | 无 padding |
| `Geometry2D::Polygon` | `sizeof(std::span<const Position>)` | `alignof(std::span<const Position>)` | 非拥有视图 |
| `Geometry3D::Ray` / `Line<TwoPoints>` / `Line<PointAndDirection>` / `Plane<PointAndNormal>` | 24 | 4 | 无 padding |
| `Geometry3D::Plane<NormalAndOffset>` | 16 | 4 | 无 padding |
| `Geometry3D::Triangle<ThreePoints>` / `Triangle<PointAndEdges>` | 36 | 4 | 无 padding |
| `Geometry3D::AABB<MinMax>` / `AABB<CenterAndHalfExtent>` | 24 | 4 | 无 padding |
| `Geometry3D::OBB<CenterAndAxes>` | 60 | 4 | 无 padding |
| `Geometry3D::OBB<CenterHalfExtentOrientation>` | 48 | 16 | `center`（12）+ 4 字节对齐填充 + `orientation`（16）+ `half_extent`（12）+ 4 字节尾部填充 |
| `Geometry3D::Sphere` / `Frustum` | 16 / 144 | 4 | 无 padding |
| `Geometry2D::LinearIntersection` / `CircleIntersection` | 16 | 4 | 无 padding |
| `Geometry2D::LinearInterval` / `Geometry3D::LinearInterval` | 8 | 4 | 两端 `t_near` / `t_far` |
| `Geometry3D::LinearIntersection` | 16 | 4 | `t` + `point`（12） |
| `Geometry3D::LinearTriangleIntersection` | 24 | 4 | `t` / `u` / `v` + `point`（12） |
| `Geometry2D::LinearPairIntersection` | 40 | 4 | `state` 后 3 字节对齐填充，其余紧凑 |
| `Geometry3D::LinearPairIntersection` | 48 | 4 | `state` 后 3 字节对齐填充，其余紧凑 |
| `Geometry3D::PlanePairIntersection` | 28 | 4 | `state` 后 3 字节对齐填充，其余紧凑 |
| `Geometry2D::ProximityResult` | 28 | 4 | 两个 8 字节 `Position` + 三个 4 字节标量，无填充 |
| `Geometry3D::ProximityResult` | 36 | 4 | 两个 12 字节 `Position` + 三个 4 字节标量，无填充 |
| `PlaneSide` / `IntersectionState` | 1 | 1 | `enum class : std::uint8_t` |

## 5. 示例

```cpp
#include "IDMath.hpp"
using namespace ID::Math;

void idmath_example()
{
    // 标量：角度折回与双口径比较
    [[maybe_unused]] const float wrapped = wrap_angle(3.5f);          // 落在 [-π, π) 或 NaN
    [[maybe_unused]] const bool near = is_close(1.0f, 1.0f + 1e-6f, 1e-5f);

    // 向量：零安全单位化（失败不修改 out）；量级前提见 3.2
    Vec3 direction;
    if (!Vec3{ 3.0f, 4.0f, 0.0f }.try_normalized(direction))
    {
        // 零向量 / 次正规 / 长度平方溢出 / NaN
    }
    [[maybe_unused]] const OrthonormalBasis<float> basis = orthonormal_basis(Vec3{ 0.0f, 0.0f, 1.0f });

    // 四元数：旋转表示互换、最短旋转与 twist-swing
    [[maybe_unused]] const Quat from_rotation = Quat::from_matrix3(Mat3::identity());
    [[maybe_unused]] const Quat shortest = Quat::from_to(Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f });
    [[maybe_unused]] const TwistSwing<float> split = Quat::from_to(Vec3{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f })
                                                            .twist_swing(Vec3{ 0.0f, 0.0f, 1.0f });

    // 点与标架：非推导上下文接受字面量；右手基构造与 z 镜像
    [[maybe_unused]] const Geometry2D::Position shifted = Geometry2D::Position{ 1.0f, 2.0f } * 2;
    [[maybe_unused]] const Geometry3D::Positiond precise{ 1.0, 2.0, 3.0 };
    Geometry3D::Coordinate frame{};
    if (!Geometry3D::Coordinate::try_from_axes(Geometry3D::Position{ 0.0f, 0.0f, 0.0f },
                                               Vec3{ 1.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f },
                                               Vec3{ 0.0f, 0.0f, 1.0f }, frame))
    {
        // 左手基 / 零轴 / 非有限输入
    }
    [[maybe_unused]] const Geometry3D::Coordinate mirrored = frame.mirrored();

    // TRS 复合与分解：失败不修改 out
    const Trs<float> trs{ Vec3{ 1.0f, 2.0f, 3.0f }, Quat::identity(), Vec3{ 2.0f, 3.0f, 4.0f } };
    const Mat4 trs_matrix = compose_trs(trs);
    Trs<float> decomposed;
    if (!try_decompose_trs(trs_matrix, decomposed))
    {
        // 含剪切 / 零列 / 非仿射
    }

    // 矩阵求逆与法线矩阵：明确的失败通道
    Mat4 inv;
    if (!trs_matrix.invert(inv))
    {
        // 数值奇异，调用方决定怎么处理
    }
    Mat3 normal_matrix;
    if (try_normal_matrix(scaling(Vec3{ 2.0f, 1.0f, 1.0f }), normal_matrix))
    {
        const Vec3 n = transform_normal(normal_matrix, Vec3{ 1.0f, 0.0f, 0.0f });
        (void)n;
    }

    // 齐次变换：点走齐次除法，方向忽略平移
    Geometry3D::Position parent;
    if (!transform_point(translation(Vec3{ 0.0f, 0.0f, 5.0f }), Geometry3D::Position{ 1.0f, 2.0f, 3.0f }, parent))
    {
        // |w| 退化：parent 未被修改
    }
    [[maybe_unused]] const Vec3 moved_direction = transform_direction(scaling(Vec3{ 2.0f, 3.0f, 4.0f }), Vec3{ 1.0f, 0.0f, 0.0f });

    // 图元对最近点 / 距离：2D 线段 × 线段
    const Geometry2D::Segment<Geometry2D::SegmentDataStructure::TwoPoints> segment_a{
        Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 4.0f, 0.0f } };
    const Geometry2D::Segment<Geometry2D::SegmentDataStructure::TwoPoints> segment_b{
        Geometry2D::Position{ 0.0f, 3.0f }, Geometry2D::Position{ 4.0f, 3.0f } };
    const Geometry2D::ProximityResult proximity = Geometry2D::closest_points(segment_a, segment_b);
    [[maybe_unused]] const float gap = proximity.distance_squared;    // 9：distance_squared 恒等于 |point_a - point_b|²

    // 图元相交：2D 线性三态富结果与 3D 平面 × 平面交线
    const Geometry2D::Line<Geometry2D::LineDataStructure::TwoPoints> line_x{
        Geometry2D::Position{ 0.0f, 0.0f }, Geometry2D::Position{ 4.0f, 0.0f } };
    const Geometry2D::Line<Geometry2D::LineDataStructure::TwoPoints> line_y{
        Geometry2D::Position{ 2.0f, -2.0f }, Geometry2D::Position{ 2.0f, 2.0f } };
    const Geometry2D::LinearPairIntersection pair = Geometry2D::intersect_pair(line_x, line_y);
    [[maybe_unused]] const bool crossing = pair.state == IntersectionState::Point && pair.distance_squared == 0.0f;

    const Geometry3D::Plane<Geometry3D::PlaneDataStructure::PointAndNormal> plane_xy{
        Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
    const Geometry3D::Plane<Geometry3D::PlaneDataStructure::PointAndNormal> plane_xz{
        Geometry3D::Position{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f } };
    [[maybe_unused]] const Geometry3D::PlanePairIntersection line_result = Geometry3D::intersect_pair(plane_xy, plane_xz);

    // 视锥：手工向内法向立方体 [-1, 1]^3
    using Face = Geometry3D::Plane<Geometry3D::PlaneDataStructure::PointAndNormal>;
    const Face face_x_neg{ Geometry3D::Position{ -1.0f, 0.0f, 0.0f }, Vec3{ 1.0f, 0.0f, 0.0f } };
    const Face face_x_pos{ Geometry3D::Position{ 1.0f, 0.0f, 0.0f }, Vec3{ -1.0f, 0.0f, 0.0f } };
    const Face face_y_neg{ Geometry3D::Position{ 0.0f, -1.0f, 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f } };
    const Face face_y_pos{ Geometry3D::Position{ 0.0f, 1.0f, 0.0f }, Vec3{ 0.0f, -1.0f, 0.0f } };
    const Face face_z_neg{ Geometry3D::Position{ 0.0f, 0.0f, -1.0f }, Vec3{ 0.0f, 0.0f, 1.0f } };
    const Face face_z_pos{ Geometry3D::Position{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, -1.0f } };
    const Geometry3D::Frustum cube{ face_x_neg, face_x_pos, face_y_neg, face_y_pos, face_z_neg, face_z_pos };
    [[maybe_unused]] const bool inside = Geometry3D::contains(cube, Geometry3D::Position{ 0.0f, 0.25f, 0.5f });
    [[maybe_unused]] const float to_frustum = Geometry3D::distance(cube, Geometry3D::Position{ 2.0f, 0.0f, 0.0f });

    // 编译期求值（C++20 里 std::sqrt 不是 constexpr，这里用库内的常量版本）
    static_assert(Vec3{ 3, 4, 0 }.length() == 5.0f);
}
```

## 6. 配置项、线程与生命周期

- **配置项**：清单 `options` 为空，没有由构建层定义的插件专属宏。消费者可在自己的构建里定义 `ID_MATH_NO_SIMD` 关闭 `Detail/Simd.hpp` 的 SIMD 路径（用于基线对比或排查）；该宏属于消费者侧选择，不是本插件的清单选项，也不改变公开接口与结果。
- **线程与生命周期**：完全无状态，没有初始化、更新或清理阶段，不参与初始化顺序。全部接口是纯函数或纯值类型操作；并发只受调用方对同一对象的写访问约束。失败不改输出的出参入口（`try_*`、`invert`、`try_decompose_trs`、`try_normal_matrix`、`transform_point(out)`、`transform_normal(out)`、`Polygon::transformed` 之外返回 bool 的入口）失败时保持调用方对象原值。`Polygon` 借用顶点数组，顶点生命周期必须覆盖其使用；不分配内存，不涉及所有权转移。

## 7. 已知限制

1. **图元与结果固定 `float`**：全部图元数据结构、图元运算、最近点 / 距离与相交结果（含 `ProximityResult`、`LinearPairIntersection`、`PlanePairIntersection` 等）均为 `float`；双精度模板化属延期项。容器族（`Vector` / `Matrix` / `Quaternion`）、点（`BasicPosition<T>`）、标架（`BasicCoordinate<T>`）与 `MatrixCalc` 已按 `T` 模板化；`Detail/GeoCalcCommon.hpp` 的有限性辅助只接受浮点标量（`static_assert` 拦截整数）。
2. **Windows x64 的按值传参**：12/16 字节聚合在该 ABI 下按引用传递；`Vec4` / `Mat4` / `Mat2` / `Quat` 为 `alignas(16)`，`Vec3` 为保持 12 字节可直接上传顶点缓冲仍是自然对齐。热路径请用 `const&`。
3. **`Vec3` 是 12 字节**：数组步长 12，跨元素自动向量化困难；批量 / SoA 入口未提供（延期项）。
4. **不可常量求值的函数**：`from_axis_angle` / `try_from_axis_angle` / `from_euler_xyz` / `slerp` / `angle_between` / `to_axis_angle` / `to_euler_xyz` / `exp` / `log`（`Quaternion`）、`Coordinate::from_axis_angle` / `from_euler_xyz` / `try_from_axis_angle`、`rotation_x|y|z_radians` / `rotation_axis_angle` / `rotation_2d_radians` 依赖三角函数 / 指数函数，只在运行期可用；`Quaternion` 的这组实现在 `src/Container/Quaternion.cpp`，调用方必须链接 `IDMath`。
5. **单位化与量级的实现事实**：`normalized()` / `normalize()` 对零向量产生 NaN 分量，极端量级下（长度平方溢出）会给出错误值；`try_*` 版本按失败返回；`Quaternion::try_inverted` 未加有限性判定，长度平方溢出为 `inf` 时仍返回 `true` 并写出零四元数。
6. **没有运行期 CPU 派发，也没有版本查询函数**：SIMD 能力在编译期决定，一份二进制只对应一套指令集；版本只有编译期宏。
7. **`MatrixCalc` 的命名偏差**：`homogeneous_w_tolerance<T>()` 是函数模板而非 `k` 前缀常量；`kHomogeneousWTolerance` 只有 `float` 版本。
8. **图元运算的近似口径**：边界包含、相切、平行、共面与 SAT 重叠均按 `geometry_tolerance(scale)` 相对容差，容差带内的判定是近似判定；线性 × 多边形区间是包络（凹多边形不区分间隙）而 `intersects` 是精确奇偶判定；`ProximityResult` 的参数由见证点重算，与 `point_at(参数)` 只保证 1 ulp 量级一致；容差内近重叠 / 相切的见证点可能落在容差邻域内而不在几何面上。
9. **`Frustum`**：六平面不校验能否围成有效视锥（非法输入行为未定义，不校验 near / far 或平面顺序）；无界检测是有限精度判据：先按两两法向叉积与三元积检查六法向是否张成 R³（`kGeometryRelativeEpsilon` 用法向长度尺度化），秩为 3 时再对每对法向枚举极端方向 `±cross(n_a, n_b)`（叉积落在相对容差内、即 `|cross|² <= kGeometryRelativeEpsilon² * |n_a|² * |n_b|²` 的近共面法向对直接跳过），跳过贡献该方向的两个自约束（`dot(n_a, d)` / `dot(n_b, d)` 由构造为 0，浮点残差符号不定），其余四个约束按相对容差 `dot(n_k, d) >= -kGeometryRelativeEpsilon * |n_k| * |d|` 判定，全部成立即判无界——一般倾斜的全秩无界视锥（缺一面的楔形 / 棱柱）按此口径判为无界，秩判定临界或法向近共面的极端输入仍可能翻转；无界时 `contains` 对区域内点仍可为真，但 `closest_point` / `distance_squared` / `distance` / `bounds_of` 与 9 对距离走失败通道返回 NaN（有界检查先于 `contains`，不论参考点在区域内还是区域外）；`Frustum` × 区域 `intersects` 以 `distance_squared <= tol²` 表达，MSVC 常量求值器对 NaN 的 `<=` 有已知缺陷（见下条）。
10. **MSVC 常量求值 NaN 缺陷**：MSVC 19.52 的 C++20 常量求值器把含 NaN 的 `<` / `<=` 误判为 `true`（运行期指令正确）。库内 NaN 安全比较已改用 `Detail::less` / `less_equal` / `is_nan_value`，`src/IDMath.cpp` 的常量断言也只用 `==` / `!=` 与这些辅助；消费者在常量表达式中直接对可能为 NaN 的公开返回值使用 `<` / `<=` 时需注意该编译器缺陷（运行期无此问题）。MSVC `/W4` 另对 `Geometry/3D/OBB.hpp` 的 `alignas(16)` 填充报既有 `C4324` 告警。
11. **延期项**：重叠深度、图元 / 结果双精度模板化、新图元候选（capsule / cone / cylinder / quad）、`squad` / 对偶四元数等高级插值、公开 SIMD / 寄存器 wrapper 与批量 / SoA 入口、swizzle 表达式模板、矩阵指数 / 多项式求根 / 高精度标量、比较掩码 / 布尔向量、布局元数据运行期查询、线性代数分解（QR / SVD / LU / 特征分解 / 通用线性求解器）；窗口 / 输入、序列化与格式化、物理碰撞响应、动画播放、渲染相关内容不属本插件。
12. **性能**：本插件不写性能结论；数值正确性与性能证据由 `Benchmark` 数学域（`math.simd` / `math.scalar`）出具，见第 9 节。

## 8. 版本与接口版本

- 插件版本 `0.8.0`：`ID_MATH_VERSION_MAJOR` = 0、`MINOR` = 8、`PATCH` = 0。
- 接口版本 `8`：`ID_MATH_API_VERSION` = 8。公开面变化（覆盖下述全部能力，均进入公开契约）：
  - 标量常量族、角度换算、`wrap_angle`、`is_close` 双口径、`is_nan` / `is_finite` / `sign`、`inverse_lerp` / `smoothstep`；
  - `Vector` 具名分量 `x()/y()/z()/w()`、`try_normalize` / `try_normalized` / `normalized_or_zero`；`VectorCalc` 的 `angle_between` / `signed_angle_2d` / `perpendicular_2d` / `project_onto` / `reject_from` / `orthonormal_basis` / `approx_equal` / `is_finite` 与 POD 载体 `OrthonormalBasis<T>`；
  - `Matrix` 的 `cofactor` / `adjugate` / `try_orthonormalize` / `is_orthogonal` / `approx_equal`；
  - `Quaternion` 的 `AxisAngle<T>` / `EulerAngles<T>` / `TwistSwing<T>`、`from_matrix3/4`、`from_to`、`angle_between`、`to_axis_angle`、`to_euler_xyz`、`exp` / `log`、`twist_swing`、`try_from_axis_angle` / `try_normalize` / `try_normalized` / `try_inverted`；
  - `BasicPosition<T>` / `BasicCoordinate<T>` 模板化与别名 `Position` / `Positiond`、`Coordinate` / `Coordinated`；`BasicCoordinate` 的 `try_from_axes` / `try_from_forward_up` / `try_from_axis_angle` / `mirrored` / `relative_to` / `to_matrix4`；`MatrixCalc` 全系列模板化与 `Trs<T>` / `compose_trs` / `try_decompose_trs` / 2D 仿射与点 / 方向变换 / `transform_homogeneous` / `try_normal_matrix` / 3x3 `transform_normal` / `homogeneous_w_tolerance<T>()`；
  - 图元代数与查询：`Plane` 完整代数与 `PlaneSide`、线性参数映射、图元构造 / 变换 / 度量 / 拓扑（`TriangleEdges` 等）；
  - `ProximityCalc.hpp`：2D 36 对与 3D 45 对（含 `Frustum` 9 对）的 `closest_points` / `distance_squared` / `distance` 与 2D / 3D `ProximityResult`；
  - `IntersectCalc.hpp`：`IntersectionState`、2D / 3D `LinearPairIntersection`、3D `PlanePairIntersection`、`intersect_pair` 富结果入口、3D 线性两两 6 对、`Plane`×`Plane`、2D / 3D 缺失区域配对（2D 14 对 + 3D 5 对）、`Frustum` × 线性 3 对与 × 区域 6 对、`Sphere`×`Triangle`（区域重叠 `intersects`）；
  - `FrustumCalc` 的 `contains` / `closest_point` / `distance_squared` / `distance` / `bounds_of`（法向指向内部的冻结朝向）；
  - 新增内部头 `Detail/GeoCalcCommon.hpp`（不属于公开契约）。

**从接口版本 7 迁移**（签名级源兼容为主，但含下列可观察行为变化，调用方按需复核）：

- **`Vector` 乘倒数舍入**：浮点 `operator/` / `operator/=` 与 `normalized()` / `normalize()` / `try_normalize()` / `try_normalized()` 改为乘倒数（一次除法 + N 次乘法）；常规量级与逐分量除法差 ≤1 ulp，极小 / 次正规除数或长度下倒数可能溢出为 `inf`。
- **`try_normalized` / `try_normalize` 溢出语义**：长度平方非有限（极大分量溢出为 `inf`）时由“返回 `true` 并写出零”改为返回 `false` 且不修改输出（`Vector` 与 `Quaternion` 同口径）；`orthonormal_basis`、`from_to` 等基于它的入口对相应量级输入由“零切基 / identity”改为返回 NaN。
- **四元数公式整理**：`from_euler_xyz`（直接半角展开 `Rz * Ry * Rx`）、`slerp`（最短路径与公式整理）、`rotate`（`v + 2w(u × v) + 2u × (u × v)`）改为等价直接公式，浮点舍入可能与旧实现差数 ulp，不保证逐位一致。`slerp` 在 `t == 0` / `t == 1` 精确返回 `from` / 最短路径 `to`。
- **`twist_swing` 奇异点**：投影退化判据为 `w² + (虚部·axis)² <= kZeroToleranceSquared`；`w == 0` 时由 NaN 改为可观察回退 `twist = identity()`、`swing = q`；`w != 0` 落容差带内仍返回 NaN 分量。
- **`wrap_angle`**：极大有限输入（折回残差非有限或修正后仍越界）由可能返回越界值改为返回 NaN；值域保证 `[-π, π)` 或 NaN，`π` 折回为 `-π`。
- **`VectorCalc` 非有限输入**：`perpendicular_2d`、`project_onto`、`reject_from`、`signed_angle_2d`、`angle_between` 对非有限分量返回 NaN 分量（不再按浮点公式给出部分有限值）。
- **`Triangle` 相对退化判据**：共线判定由绝对 `1e-12` 阈值改为尺度无关的 `|cross| <= kGeometryRelativeEpsilon * |ab| * |ac|`；微小尺度非退化三角形不再被误判为退化，大尺度近共线三角形的判定随之改变。
- **`Ray::closest_point` NaN 传播**：参数夹取下界改用 NaN 安全比较，非有限输入 / NaN 不再把参数归零而按文档返回 NaN。
- **`Polygon` 非有限退化**：包含任一非有限顶点的 `Polygon` 判为退化（`contains` false、数值查询 NaN）；共线多边形 `area = 0` 仍非退化。
- **`Circle` / `Sphere` 的 `distance_squared`**：外部点内部含一次开方（`(|p - c| - r)²`），与旧描述“内部不开方”不再一致。
- **相交层健壮性收敛（R1）**：全部入口对 NaN / ±Inf 输入一律失败（布尔 `false`、出参不修改、富结果 `state == None` 且其余字段全 NaN）；消除 3D slab 的 NaN 失败开放；有界图元的 `LinearInterval` 两端保证有限。
- **相交层相切判定（R7）**：线性 × `Circle` / `Sphere` 的相切由绝对 / 判别式口径改为与 `Circle`×`Circle` / `Sphere`×`Sphere` 统一的相对容差 `radius + tol`（`tol = geometry_tolerance(scale)`）；容差带内相切给单点近似见证（不保证精确落在圆 / 球面）。
- **线性 × 多边形区间**：`intersect(..., LinearInterval&)` 给沿直线的包络（凹多边形不区分中间间隙，两端外扩 `tol / |d|`），而 `intersects` 用奇偶填充的精确判定；线性 × 三角形 / `AABB` / `OBB` 给逐边半空间 / slab 的区间。
- **`Position` 标量实参恢复字面量**：`BasicPosition<T>` 的 `operator*` / `operator/` / `lerp` 标量形参置于非推导上下文（`std::type_identity_t<T>`），`p * 2`、`2 * p`、`p / 2`、`lerp(p, q, 0.5)` 恢复源兼容（接口 7 的模板化版本曾推不出 `T`）；`MatrixCalc` 保留 `T` 推导，其标量入口仍需显式 `float` / `double` 实参。
- **`Frustum` 朝向与失败语义**：六平面法向指向视锥内部（`signed_distance >= 0` 为内侧，与接口 7 “朝向未约定”相比是语义冻结）；`Frustum` 新增查询 / 相交 / 距离，退化或区域无界时按文档走失败通道（`contains` 对区域内点仍为真，其余查询与 9 对距离对无界视锥失败）。
- **结果形态**：既有的 `intersects` / `intersect(..., out)` 结果类型与语义保留；新增三态富结果统一为 `intersect_pair`，与旧入口并存。

**从更早接口版本迁移**（保留既有约定）：

- 接口版本 7：新增 `IntersectCalc.hpp` 第一批配对与 6 个结果类型（纯增量）；修正 `closest_point(OBB, point)` 在盒内直接返回 `point` 本身。
- 接口版本 6：新增 `GeometryTolerance.hpp` 容差口径与 2D / 3D 图元第一批运算（纯增量）。
- 接口版本 5：新增 2D / 3D 图元数据层；`Geometry2D::Ray::direction` 由 `Vec3` 改为 `Vec2`，`Ray` 布局由 24 字节变为 16 字节。
- 接口版本 4：补齐 `Geometry3D::Coordinate`、`MatrixCalc`、4x4 仿射求逆快路径；删除零接口的 `Geometry/CoordinateDesc.hpp` 与 `Geometry/2D/Coordinate.hpp`。
- 接口版本 3：曾移除全部几何变换能力，该判定在接口版本 4 修正。
- 接口版本 2：`Vec4`/`Mat4`/`Mat2`/`Quat` 变为 `alignas(16)`，`Vector`/`Matrix` 的默认构造与零初始化语义调整。
- 破坏性变更必须递增 `ID_MATH_API_VERSION`，并在本文件写明迁移方式；只修实现不改契约时只递增插件版本。

## 9. 验证状态

**能力**：`IDMath` 的公开契约在 `src/IDMath.cpp` 里以 `static_assert` 钉住（布局 `sizeof` / `alignof`、平凡可拷贝、standard layout、常量表达式求值，含标量 / 向量 / 四元数零安全入口、POD 载体、点 / 标架 / TRS / 矩阵变换、图元 `convert_structure` 往返与图元运算、图元对最近点 / 距离、相交结果类型与三态富结果、`Frustum` 查询 / 相交 / 距离）；构建库时这些断言一旦被破坏就会先失败。这是契约自检，不是测试用例。

**构建与探测记录（归档 `out/verify/T187/v2/`）**：

- `cmake --build --preset GCCBuild-release --target IDMath Benchmark --parallel 4`：退出码 0，零警告（日志 `gcc-release-build.log`）；产物 `bin/libIDMath.a`、`bin/Benchmark.exe`。
- `cmake --build --preset MSVCBuild-release --target IDMath --parallel 4`：退出码 0，零警告（日志 `msvc-release-build.log`）；产物 `bin/Release/IDMath.lib`。
- 公开头逐个独立 `#include` 语法探测（只做解析与语义检查、不生成产物）：共 43 个公开头，其中 `IDMathCore.hpp` 与 `IDMath.hpp` 位于 `include/` 根，`IDMath/**` 下另有 41 个除 `Detail/` 的公开头。GCC 严格选项（`-std=c++20 -O2 -Wall -Wextra -Wpedantic -DID_MATH_STATIC -fsyntax-only`）43/43 退出码 0、零警告（`probe_include_gcc.txt`）；MSVC（`/std:c++20 /W4 /utf-8 /DID_MATH_STATIC /Zs`）43/43 退出码 0，其中 5 份包含 3D `OBB` 的探测各 1 条既有 `Geometry/3D/OBB.hpp` C4324 填充告警（`probe_include_msvc.txt` 与 `probes/*.log`）。
- 内容断言：版本宏 0.8.0 / 接口版本 8、`IDMath.hpp` 含除自身外的 42 个公开头（`IDMathCore.hpp` + `IDMath/**` 下 41 个）、README 的关键条目（版本行、能力 / 接口清单、布局表、容差、手性 / 角度、失败语义、ISA、已知限制、迁移说明）命中（`content_assertions.txt`；该记录对应当次归档状态）。
- 示例代码（第 5 节）从本文件提取后做同样的双工具链语法探测：GCC `-fsyntax-only` 退出码 0 零警告（`readme-example-gcc.log`）、MSVC `/Zs` 退出码 0（`readme-example-msvc.log`，含既有 C4324）。

**测试与性能**：本插件不设测试入口，契约自检不等于测试；数值正确性与性能证据由 `Benchmark` 数学域出具，分 `math.simd`（默认编译期 SIMD 路径）与 `math.scalar`（`ID_MATH_NO_SIMD` 构建的标量路径）两个独立域，各自有独立参考实现、容差表与报告，互不代表。GCC 16.2.0 MinGW-w64 / Release / AMD64 的两个构建变体各有一份归档运行读数，报告副本归档在工程根 `out/verify/T189/v4/`（基线副本 `out/verify/T189/v2/`）与 `out/verify/T191/v3/`；正确性各区 `result:` 行、指标项数、退出码与逐项等级均以归档报告为准（退出码 `2` 只表示存在 `ungraded` 指标，不是用例失败）。MSVC 的两个 Release 变体可配置并构建 `IDMath` 与 `Benchmark`（退出码 0、零警告），但数学域运行尚未取证：既有 `IDWindow` 域的 `window.gl.*` 用例在 MSVC Release 下崩溃（`0xC0000005`），运行未到数学域，该组合的数学域读数未测量。本文件不写性能数字、倍数或评级。
