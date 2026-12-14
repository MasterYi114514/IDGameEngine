#pragma once

#include <cstdint>

#include "Position.hpp"

/**
 *  二维三角形的几何表示（纯数据）。
 *
 *  表示约定：
 *  - 顶点顺序即环绕顺序（a → b → c）；
 *  - `edge_ab = vertex_b − vertex_a`、`edge_ac = vertex_c − vertex_a`，
 *    两条边都从 `vertex_a` 出发，第三边 `b → c` 由 `edge_ac − edge_ab` 隐含；
 *  - 两种表示之间的换算由 `Calculation/Geometry/TriangleCalc.hpp` 的 `convert_structure` 提供。
 *
 *  前置条件：共线、重合顶点等退化三角形不校验。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供法线 / 面积 / 重心坐标等图元运算。
 */
namespace ID::Math::Geometry2D
{
    enum class TriangleDataStructure : std::uint8_t
    {
        ThreePoints,            // 由三个顶点确定
        PointAndEdges,          // 由一个顶点 + 两条边向量确定
    };

    template <TriangleDataStructure DataStructure>
    struct Triangle;

    template <>
    struct Triangle<TriangleDataStructure::ThreePoints>
    {
        Position vertex_a;
        Position vertex_b;
        Position vertex_c;
    };

    template <>
    struct Triangle<TriangleDataStructure::PointAndEdges>
    {
        Position vertex_a;
        Vec2     edge_ab;
        Vec2     edge_ac;
    };
} // namespace ID::Math::Geometry2D
