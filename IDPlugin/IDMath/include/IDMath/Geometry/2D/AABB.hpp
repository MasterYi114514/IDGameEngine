#pragma once

#include <cstdint>

#include "Position.hpp"

/**
 *  二维轴对齐包围盒（AABB）的几何表示（纯数据）。
 *
 *  表示约定：
 *  - 盒体各边与坐标轴对齐；
 *  - `MinMax`：`min` 与 `max` 是逐轴的最小点 / 最大点，合法前提是逐轴 `min <= max`；
 *  - `CenterAndHalfExtent`：`half_extent` 是逐轴半尺寸，合法前提是非负；
 *  - 两种表示之间的换算由 `Calculation/Geometry/AABBCalc.hpp` 的 `convert_structure` 提供。
 *
 *  前置条件：上述合法前提都不校验；`min <= max`、半尺寸非负与分量有限是调用方前提。
 *  退化判据：任一轴 `!(min_i <= max_i)`（`CenterAndHalfExtent` 等价于半尺寸 `!(half_extent_i >= 0)`）
 *  或任一分量含 NaN / ±Inf 时为退化。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供包含 / 相交 / 合并等图元运算。
 */
namespace ID::Math::Geometry2D
{
    enum class AABBDataStructure : std::uint8_t
    {
        MinMax,                 // 逐轴最小点 + 最大点
        CenterAndHalfExtent,    // 中心 + 逐轴半尺寸
    };

    template <AABBDataStructure DataStructure>
    struct AABB;

    template <>
    struct AABB<AABBDataStructure::MinMax>
    {
        Position min;
        Position max;
    };

    template <>
    struct AABB<AABBDataStructure::CenterAndHalfExtent>
    {
        Position center;
        Vec2     half_extent;
    };
} // namespace ID::Math::Geometry2D
