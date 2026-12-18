#pragma once

#include <cstdint>

#include "Position.hpp"

/**
 *  二维有向包围盒（OBB）的几何表示（纯数据）。
 *
 *  表示约定：
 *  - `axis_x` / `axis_y` 是两两正交的单位向量（局部 +X / +Y 轴）；
 *  - `half_extent` 是沿局部轴方向的半尺寸，合法前提是非负；
 *  - `CenterAndXAxis` 只存局部 X 轴，局部 Y 轴由 `axis_y = ccw(axis_x)` 得到
 *    （逆时针 90°：`(x, y) → (−y, x)`）；
 *  - 两种表示之间的换算由 `Calculation/Geometry/OBBCalc.hpp` 的 `convert_structure` 提供。
 *
 *  前置条件：轴正交、单位长度、`half_extent` 非负与分量有限都是调用方前提，本类型不校验；
 *  退化判据只覆盖半尺寸非负与轴长度（及分量有限），非正交轴与未单位化轴属于非法输入，
 *  图元运算结果不保证。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供包含 / 相交等图元运算。
 */
namespace ID::Math::Geometry2D
{
    enum class OBBDataStructure : std::uint8_t
    {
        CenterAndAxes,          // 中心 + 两个局部轴 + 半尺寸
        CenterAndXAxis,         // 中心 + 局部 X 轴 + 半尺寸
    };

    template <OBBDataStructure DataStructure>
    struct OBB;

    template <>
    struct OBB<OBBDataStructure::CenterAndAxes>
    {
        Position center;
        Vec2     axis_x;
        Vec2     axis_y;
        Vec2     half_extent;
    };

    template <>
    struct OBB<OBBDataStructure::CenterAndXAxis>
    {
        Position center;
        Vec2     axis_x;
        Vec2     half_extent;
    };
} // namespace ID::Math::Geometry2D
