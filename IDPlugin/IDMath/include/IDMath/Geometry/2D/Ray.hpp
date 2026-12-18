#pragma once

#include <cstdint>

#include "Position.hpp"

/**
 *  二维射线的几何表示（纯数据）。
 *
 *  表示约定：
 *  - `origin` 是射线起点，`direction` 是二维方向向量（`Vec2`）；
 *  - 射线是半无界的：从 `origin` 沿 `direction` 单向延伸到无穷远，不是直线也不是线段；
 *  - `direction` 不要求单位长度。
 *
 *  规范参数：`o = origin`、`d = direction`，参数域为 `[0, +∞)`（`point_at` / `parameter_of` 不夹取）；
 *  `direction` 不要求单位长度。
 *
 *  前置条件与退化：`direction` 为零向量，或 `origin` / `direction` 任一分量含 NaN / ±Inf 都属退化输入；
 *  本类型不校验，图元运算在退化或非有限输入下走统一失败通道（`contains` 为 `false`，数值查询为 NaN）。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供相交 / 距离等图元运算。
 */
namespace ID::Math::Geometry2D
{
    struct Ray
    {
        Position origin;
        Vec2     direction;
    };
} // namespace ID::Math::Geometry2D
