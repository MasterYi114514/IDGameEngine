#pragma once

#include <cstdint>

#include "Position.hpp"

#include "IDMath/Container/Quaternion.hpp"

/**
 *  三维有向包围盒（OBB）的几何表示（纯数据）。
 *
 *  表示约定：
 *  - `axis_x` / `axis_y` / `axis_z` 是两两正交的单位向量，构成右手基（局部 +X / +Y / +Z 轴）；
 *  - `half_extent` 是沿局部轴方向的半尺寸，合法前提是非负；
 *  - `orientation` 与 `Quat::rotate` / `to_matrix3` 一致：`axis_i = orientation.rotate(e_i)`
 *    （`e_x = (1,0,0)`、`e_y = (0,1,0)`、`e_z = (0,0,1)`），即 `to_matrix3()` 的三列依次为
 *    `axis_x` / `axis_y` / `axis_z`；
 *  - 两种表示之间的换算由 `Calculation/Geometry/OBBCalc.hpp` 的 `convert_structure` 提供。
 *
 *  前置条件：轴正交、单位长度、`half_extent` 非负与分量有限都不校验（调用方前提）；
 *  `CenterAndAxes → CenterHalfExtentOrientation` 要求三轴是正交右手单位基，非正交输入的结果未定义。
 *  退化判据只覆盖半尺寸非负、轴 / 朝向四元数长度与分量有限性。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供包含 / 相交等图元运算。
 */
namespace ID::Math::Geometry3D
{
    enum class OBBDataStructure : std::uint8_t
    {
        CenterAndAxes,                  // 中心 + 三个局部轴 + 半尺寸
        CenterHalfExtentOrientation,    // 中心 + 朝向四元数 + 半尺寸
    };

    template <OBBDataStructure DataStructure>
    struct OBB;

    template <>
    struct OBB<OBBDataStructure::CenterAndAxes>
    {
        Position center;
        Vec3     axis_x;
        Vec3     axis_y;
        Vec3     axis_z;
        Vec3     half_extent;
    };

    template <>
    struct OBB<OBBDataStructure::CenterHalfExtentOrientation>
    {
        Position center;
        Quat     orientation;
        Vec3     half_extent;
    };
} // namespace ID::Math::Geometry3D
