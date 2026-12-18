#pragma once

#include "Plane.hpp"

/**
 *  三维视锥体的几何表示（纯数据）。
 *
 *  表示约定：
 *  - 视锥体是六个闭半空间的交集，六个面各存一个 `PointAndNormal` 平面；
 *  - **朝向（冻结）**：六个平面的法向量**指向视锥内部**，`signed_distance(plane, point) >= 0` 为内侧
 *    （`signed_distance` 见 `Calculation/Geometry/PlaneCalc.hpp`）；`contains` 要求六个面全部满足内侧
 *    带容差；平面顺序不约束，`left` / `right` / `bottom` / `top` / `near_plane` / `far_plane` 只是六个
 *    面的字段名，不表示某个字段一定对应近面、远面或某个坐标轴方向；
 *  - 字段不携带 near / far 深度约定、投影参数、FOV / aspect 或裁剪规则，这些属消费方或渲染层的场景
 *    约定；从 VP 矩阵提取视锥体同样属渲染层，不属数学层；
 *  - 单一表示（六平面），因此不设表示枚举；
 *  - 平面方程见 `Plane.hpp`：`dot(normal, x) + offset == 0`（`PointAndNormal` 经
 *    `Calculation/Geometry/PlaneCalc.hpp` 的 `convert_structure` 得到）。
 *
 *  前置条件：六个平面能否围成有效视锥体（非空、有界）不校验，非法输入行为未定义；退化（任一平面法向
 *  退化或含 NaN / ±Inf）与「无法围成有界区域」的输入由 `Calculation/Geometry/FrustumCalc.hpp`、
 *  `IntersectCalc.hpp`、`ProximityCalc.hpp` 的各入口按各自文档块走失败通道。
 *
 *  本类型只承载数据：不带成员函数、不做校验；几何查询、相交与最近点 / 距离见上述运算头。
 */
namespace ID::Math::Geometry3D
{
    struct Frustum
    {
        Plane<PlaneDataStructure::PointAndNormal> left;
        Plane<PlaneDataStructure::PointAndNormal> right;
        Plane<PlaneDataStructure::PointAndNormal> bottom;
        Plane<PlaneDataStructure::PointAndNormal> top;
        Plane<PlaneDataStructure::PointAndNormal> near_plane;
        Plane<PlaneDataStructure::PointAndNormal> far_plane;
    };
} // namespace ID::Math::Geometry3D
