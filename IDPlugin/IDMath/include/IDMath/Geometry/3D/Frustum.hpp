#pragma once

#include "Plane.hpp"

/**
 *  三维视锥体的几何表示（纯数据）。
 *
 *  表示约定：
 *  - 视锥体作为截头锥体的几何表示，六个面各存一个 `PointAndNormal` 平面；
 *  - 字段名只表示六个面的几何位置，**不约定**法向量朝内还是朝外，也不携带 near / far
 *    深度约定、投影参数、FOV / aspect 或裁剪规则（这些属消费方或渲染层的场景约定）；
 *  - 单一表示（六平面），因此不设表示枚举；八顶点或参数化表示留给后续运算阶段；
 *  - 平面方程见 `Plane.hpp`：`dot(normal, x) + offset == 0`（`PointAndNormal` 经
 *    `Calculation/Geometry/PlaneCalc.hpp` 的 `convert_structure` 得到）。
 *
 *  前置条件：六个平面的相对位置（能否围成有效视锥体）不校验。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供裁剪 / 包含判定 / 从矩阵提取等图元运算。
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
