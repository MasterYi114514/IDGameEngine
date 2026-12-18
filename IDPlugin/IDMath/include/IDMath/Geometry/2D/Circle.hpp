#pragma once

#include "Position.hpp"

/**
 *  二维圆的几何表示（纯数据）。
 *
 *  表示约定：
 *  - 单一表示：中心 + 半径，不设表示枚举；
 *  - 合法前提是半径严格为正（`radius > 0`），零半径、负半径与 NaN / ±Inf 半径都判退化，
 *    正半径不套用零容差（`1e-7` 仍合法）；
 *  - 与三维的 `Geometry3D::Sphere` 对应。
 *
 *  前置条件：半径合法性不校验，中心分量有限是调用方前提；本类型只承载数据，
 *  不带成员函数、不做校验，也不提供包含 / 相交等图元运算。
 */
namespace ID::Math::Geometry2D
{
    struct Circle
    {
        Position center;
        float    radius;
    };
} // namespace ID::Math::Geometry2D
