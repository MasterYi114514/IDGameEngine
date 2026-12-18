#pragma once

#include <cstdint>

#include "Position.hpp"

/**
 *  二维直线的几何表示（纯数据）。
 *
 *  表示约定：
 *  - 直线是无界的，不是线段：`TwoPoints` 的两个点是直线上的两个不同点，不是端点；
 *  - 方向与法向向量都不要求单位长度；
 *  - 法向与方向的垂直关系固定为逆时针 90°：`normal = direction 逆时针 90°`
 *    （`(x, y) → (−y, x)`），反向为 `direction = normal 顺时针 90°`（`(x, y) → (y, −x)`）；
 *  - 三种表示之间的换算由 `Calculation/Geometry/LineCalc.hpp` 的 `convert_structure` 提供。
 *
 *  规范参数：`point_at` / `parameter_of` 统一取 `o = point`（`TwoPoints` 为 `first`）、
 *  `d = direction`（`TwoPoints` 为 `second - first`、`PointAndNormal` 为 `normal` 顺时针 90°（`(y, −x)`）），
 *  参数域为 `(-∞, +∞)`；方向与法向都不要求单位长度。
 *
 *  前置条件与退化：方向 / 法向为零向量、`TwoPoints` 两点重合、或任一分量含 NaN / ±Inf 都属退化输入；
 *  本类型不校验，图元运算在退化或非有限输入下走统一失败通道（`contains` 为 `false`，数值查询为 NaN）。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供点到直线距离、相交等图元运算。
 */
namespace ID::Math::Geometry2D
{
    enum class LineDataStructure : std::uint8_t
    {
        TwoPoints,              // 由直线上两点确定
        PointAndDirection,      // 由直线上一点 + 方向向量确定
        PointAndNormal,         // 由直线上一点 + 法向量确定
    };

    template <LineDataStructure DataStructure>
    struct Line;

    template <>
    struct Line<LineDataStructure::TwoPoints>
    {
        Position first;
        Position second;
    };

    template <>
    struct Line<LineDataStructure::PointAndDirection>
    {
        Position point;
        Vec2     direction;
    };

    template <>
    struct Line<LineDataStructure::PointAndNormal>
    {
        Position point;
        Vec2     normal;
    };
} // namespace ID::Math::Geometry2D
