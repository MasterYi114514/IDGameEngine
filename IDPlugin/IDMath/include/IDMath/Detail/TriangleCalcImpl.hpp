#pragma once

/**
 *  `Triangle` 的 `convert_structure` 特化（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  同一份实现服务两个维度：2D 与 3D 各自在自己的命名空间里特化。
 *  边向量一律从 `vertex_a` 出发：`edge_ab = vertex_b − vertex_a`、`edge_ac = vertex_c − vertex_a`。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/TriangleCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Triangle.hpp"
#include "IDMath/Geometry/3D/Triangle.hpp"
#include "IDMath/Calculation/Geometry/TriangleCalc.hpp"
#include "IDMath/Detail/GeoCalcChecker.hpp"

namespace ID::Math::Geometry2D
{
    using Triangle3P = Triangle<TriangleDataStructure::ThreePoints>;
    using TrianglePE = Triangle<TriangleDataStructure::PointAndEdges>;

    template <>
    ID_FORCEINLINE constexpr TrianglePE convert_structure<TriangleDataStructure::ThreePoints, TriangleDataStructure::PointAndEdges>(const Triangle3P& triangle) noexcept
    {
        return TrianglePE{ triangle.vertex_a,
                           triangle.vertex_b - triangle.vertex_a,
                           triangle.vertex_c - triangle.vertex_a };
    }

    template <>
    ID_FORCEINLINE constexpr Triangle3P convert_structure<TriangleDataStructure::PointAndEdges, TriangleDataStructure::ThreePoints>(const TrianglePE& triangle) noexcept
    {
        return Triangle3P{ triangle.vertex_a,
                           triangle.vertex_a + triangle.edge_ab,
                           triangle.vertex_a + triangle.edge_ac };
    }
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    using Triangle3P = Triangle<TriangleDataStructure::ThreePoints>;
    using TrianglePE = Triangle<TriangleDataStructure::PointAndEdges>;

    template <>
    ID_FORCEINLINE constexpr TrianglePE convert_structure<TriangleDataStructure::ThreePoints, TriangleDataStructure::PointAndEdges>(const Triangle3P& triangle) noexcept
    {
        return TrianglePE{ triangle.vertex_a,
                           triangle.vertex_b - triangle.vertex_a,
                           triangle.vertex_c - triangle.vertex_a };
    }

    template <>
    ID_FORCEINLINE constexpr Triangle3P convert_structure<TriangleDataStructure::PointAndEdges, TriangleDataStructure::ThreePoints>(const TrianglePE& triangle) noexcept
    {
        return Triangle3P{ triangle.vertex_a,
                           triangle.vertex_a + triangle.edge_ab,
                           triangle.vertex_a + triangle.edge_ac };
    }
} // namespace ID::Math::Geometry3D

namespace ID::Math::Detail
{
    static_assert(
        GeoCalcChecker<Geometry2D::TriangleDataStructure, Geometry2D::Triangle,
                       Geometry2D::TriangleDataStructure::ThreePoints,
                       Geometry2D::TriangleDataStructure::PointAndEdges>(),
        "Geometry2D::Triangle 的 convert_structure 未实现全部有向组合");

    static_assert(
        GeoCalcChecker<Geometry3D::TriangleDataStructure, Geometry3D::Triangle,
                       Geometry3D::TriangleDataStructure::ThreePoints,
                       Geometry3D::TriangleDataStructure::PointAndEdges>(),
        "Geometry3D::Triangle 的 convert_structure 未实现全部有向组合");
} // namespace ID::Math::Detail
