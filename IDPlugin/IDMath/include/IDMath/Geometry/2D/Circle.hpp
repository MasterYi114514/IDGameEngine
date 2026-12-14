#pragma once

#include "Position.hpp"

/**
 *  二维圆的几何表示（纯数据）。
 *
 *  表示约定：
 *  - 单一表示：中心 + 半径，不设表示枚举；
 *  - 半径非负是合法前提；
 *  - 与三维的 `Geometry3D::Sphere` 对应。
 *
 *  前置条件：负半径不校验。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供包含 / 相交等图元运算。
 */
namespace ID::Math::Geometry2D
{
    struct Circle
    {
        Position center;
        float    radius;
    };
} // namespace ID::Math::Geometry2D
