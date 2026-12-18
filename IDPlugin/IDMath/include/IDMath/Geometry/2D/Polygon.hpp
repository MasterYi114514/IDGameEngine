#pragma once

#include <span>

#include "Position.hpp"

/**
 *  二维多边形的几何表示（纯数据）。
 *
 *  表示约定与所有权：
 *  - 单一表示：非拥有视图，只借用调用方的顶点数组（不分配、不复制）；
 *  - 顶点存储的生命周期必须覆盖 `Polygon` 及其全部使用，悬垂时行为未定义；
 *  - 顶点按环绕顺序排列，闭合边由尾点连回头点隐含，不重复存首点。
 *
 *  前置条件与退化：
 *  - 退化 = 顶点数 `< 3` 或任一顶点含非有限分量（NaN / ±Inf）；
 *  - 共线多边形非退化，`area == 0`；重复顶点与自交不判退化（`is_self_intersecting` 另行检测）；
 *  - 环绕方向不限定（`signed_area` / `is_ccw` 区分逆时针为正），顶点生命周期由调用方保证。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供面积 / 包含 / 三角化等图元运算。
 */
namespace ID::Math::Geometry2D
{
    struct Polygon
    {
        std::span<const Position> vertices;
    };
} // namespace ID::Math::Geometry2D
