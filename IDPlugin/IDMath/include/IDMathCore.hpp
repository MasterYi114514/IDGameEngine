#pragma once

/**
 *  IDMath 的版本宏与导出宏。
 *
 *  本文件只放"跨模块可见的编译期配置"：不包含任何头文件，也不承载类型或函数声明；IDMath 的公开头都先包含它。
 *  公开面自接口版本 8 起冻结，此后任何公开面变更递增接口版本；本文件当前也不提供插件版本查询函数一类的运行期接口。
 *
 *  交付形态与导出宏：
 *  - 当前以 STATIC 交付（清单 `requirements` 为 `STATIC_ONLY`），构建清单对目标设置 `ID_MATH_STATIC`，
 *    宏展开为空（静态库不需要导入/导出声明）；
 *  - 若将来改为 SHARED，只需在构建清单里为库自身定义 `ID_MATH_EXPORTS`：下面的
 *    `dllexport`/`dllimport`（Windows）与 `visibility("default")`（GCC/Clang）分支已经就位，消费者侧无需改代码；
 *  - 静态形态宏 `ID_MATH_STATIC` 由本插件的构建目标向消费者传递；`ID_MATH_EXPORTS` 只由构建清单为库自身定义。
 *    消费者不要自行定义任一形态宏。
 */

// 插件版本：MAJOR.MINOR.PATCH = 0.8.0
#define ID_MATH_VERSION_MAJOR 0
#define ID_MATH_VERSION_MINOR 8
#define ID_MATH_VERSION_PATCH 0

// 接口版本：契约兼容性，破坏性变更必须递增
// 8：公开面冻结为接口版本 8。公开面变化覆盖全部新增能力：
//    标量常量族 / 角度换算 / 近似比较与分类 / `wrap_angle`；Vector 具名访问与零安全入口、
//    `VectorCalc` 的 2D 辅助、`OrthonormalBasis` 载体与逐分量近似 / 有限性；Matrix 的余子式 /
//    伴随 / 正交化 / 正交判定；Quaternion 旋转表示互换与构造族（`AxisAngle` / `EulerAngles` /
//    `TwistSwing`、`from_matrix3` / `from_matrix4` / `from_to` / `exp` / `log` / `twist_swing` /
//    `try_from_axis_angle` / `try_normalize` / `try_normalized` / `try_inverted`，`slerp` 端点精确）；
//    `Position` / `Coordinate` 模板化并保留 `float` 别名（`BasicPosition` / `BasicCoordinate`、
//    `Position` / `Positiond`、`Coordinate` / `Coordinated`），`Coordinate` 补 `try_from_axes` /
//    `mirrored` / `try_from_axis_angle`；`MatrixCalc` 全系列模板化并新增 TRS（`Trs` / `compose_trs` /
//    `try_decompose_trs`）、2D 仿射与点 / 方向变换、`transform_homogeneous`、`try_normal_matrix`
//    与 3x3 `transform_normal`、`homogeneous_w_tolerance<T>()`；图元层 `Plane` 代数与 2D 侧判定、
//    线性参数化、图元构造 / 变换 / 度量 / 拓扑；新增 `ProximityCalc.hpp`（2D 36 对、3D 45 对含
//    `Frustum` 9 对）与 `ProximityResult`；相交层新增 `IntersectionState` 三态富结果
//    （`LinearPairIntersection` / `PlanePairIntersection`）、3D 线性两两、`Plane`×`Plane`、
//    `Frustum` 相交、缺失区域配对与健壮性收敛（NaN / ±Inf 一律失败、相切相对容差统一）。
//    可观察行为变化与迁移见 `README.md`。
// 7：新增 `Calculation/Geometry/IntersectCalc.hpp`：2D/3D 线性图元 × 平面/三角形/盒/球/圆与区域重叠
//    SAT 测试，以及 6 个结果类型（2D LinearIntersection / LinearInterval / CircleIntersection；
//    3D LinearIntersection / LinearTriangleIntersection / LinearInterval）。纯增量，无破坏性变更。
// 6：新增 `Calculation/Geometry/GeometryTolerance.hpp` 的几何容差口径（退化零容差、相对容差与
//    `geometry_tolerance(scale)`），并补齐 2D / 3D 全部图元的第一批运算——退化判定
//    `is_degenerate`、包围盒 `bounds_of`、包含 `contains`、最近点 `closest_point`、
//    `distance_squared` / `distance`，以及三角形的 `area` / 3D `triangle_normal` /
//    `barycentric` 与多边形的 `area`。纯增量，无破坏性变更。
// 5：补齐 2D / 3D 图元数据层——`Geometry/2D` 与 `Geometry/3D` 新增直线、三角形、AABB、
//    OBB、平面（3D）、圆（2D）、多边形（2D）、球（3D）、视锥体（3D）的纯数据结构；
//    2D 与 3D 同概念共享一份 `Calculation/Geometry/XxxCalc.hpp` 与 `Detail/XxxCalcImpl.hpp`，
//    多表示图元提供 `convert_structure`，单表示图元保留占位文件。
//    破坏性变更：`Geometry2D::Ray::direction` 由 `Vec3` 改为 `Vec2`（二维射线的方向是
//    二维向量），消费方按 `Vec2` 传 2D 方向。
// 4：补齐坐标系与齐次 / 仿射变换——`Geometry3D::Coordinate`（刚体标架、
//    往返变换、组合与插值）、`Calculation/MatrixCalc`（translation / scaling /
//    rotation_x|y|z_radians、is_affine、齐次点 / 方向 / 法线变换），并把 4x4 仿射求逆
//    快路径恢复回 Matrix::invert（失败仍不修改 out）。v3 把这些当成渲染层变换移除是错的：
//    平移 / 旋转 / 缩放、TRS、齐次点 / 方向变换与仿射判定是数学原生概念，
//    只有相机 / 投影 / clip-NDC-viewport / 深度约定 / 视锥提取仍归渲染层。
// 3：移除全部几何变换能力：视图 / 投影矩阵、translation/scaling/rotation_x/y/z、
//    Transform（TRS）、齐次点 / 方向变换、is_affine 及其仿射求逆快路径；
//    它们属于渲染层，改由 Renderer 提供。四元数是数学类型，保留。
// 2：公开类型的对齐（Vec4/Mat4/Mat2/Quat 现在 alignas(16)）与 Vector/Matrix 的
//    构造语义变化，属于 ABI/契约级变更，因此从 1 递增。
#define ID_MATH_API_VERSION 8

// 导出宏：静态库形态下为空
#if defined(ID_MATH_STATIC)
    #define ID_MATH_API
#elif defined(_WIN32)
    #if defined(ID_MATH_EXPORTS)
        #define ID_MATH_API __declspec(dllexport)
    #else
        #define ID_MATH_API __declspec(dllimport)
    #endif
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(ID_MATH_EXPORTS)
        #define ID_MATH_API __attribute__((visibility("default")))
    #else
        #define ID_MATH_API
    #endif
#else
    #define ID_MATH_API
#endif


#include "Core/Core.hpp"