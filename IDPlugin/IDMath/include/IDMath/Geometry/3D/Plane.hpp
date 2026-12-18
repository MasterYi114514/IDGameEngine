#pragma once

#include <cstdint>

#include "Position.hpp"

/**
 *  三维平面的几何表示（纯数据）。
 *
 *  表示约定：
 *  - `PointAndNormal`：平面上一点 + 法向量；
 *  - `NormalAndOffset`：法向量 + 偏移量，平面方程固定为 `dot(normal, x) + offset == 0`
 *    （`x` 是空间点的坐标）；
 *  - `normal` 不要求单位长度，合法前提是非零向量；`normal` 的朝向（哪一侧为正）
 *    不另行约定，由使用方按自己的场景约定解释；
 *  - 两种表示之间的换算由 `Calculation/Geometry/PlaneCalc.hpp` 的 `convert_structure` 提供。
 *
 *  前置条件与退化：`normal` 为零向量或任一分量含 NaN / ±Inf 属退化输入，不校验；
 *  `PointAndNormal` 还要求 `point` 分量有限、`NormalAndOffset` 要求 `offset` 有限；
 *  `NormalAndOffset → PointAndNormal` 在零法向下按浮点语义产生 NaN 分量
 *  （数据层没有失败通道，调用方保证 `normal` 非零）。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供点到平面距离 / 相交等图元运算。
 */
namespace ID::Math::Geometry3D
{
    enum class PlaneDataStructure : std::uint8_t
    {
        PointAndNormal,   // 平面上一点 + 法向量
        NormalAndOffset,  // 法向量 + 偏移量（方程 dot(normal, x) + offset == 0）
    };

    template <PlaneDataStructure DataStructure>
    struct Plane;

    template <>
    struct Plane<PlaneDataStructure::PointAndNormal>
    {
        Position point;
        Vec3     normal;
    };

    template <>
    struct Plane<PlaneDataStructure::NormalAndOffset>
    {
        Vec3  normal;
        float offset;
    };
} // namespace ID::Math::Geometry3D
