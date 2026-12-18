#pragma once

#include <cstdint>

#include "Position.hpp"

/**
 *  二维线段的几何表示（纯数据）。
 *
 *  表示约定：
 *  - `TwoPoints`：起点 + 终点；`PointAndVector`：起点 + 位移向量；
 *  - 规范参数：`o = start`、`d = end - start`（或 `direction`），参数域为 `[0, 1]`
 *    （`point_at` / `parameter_of` 不夹取）；方向向量不要求单位长度；
 *  - 两种表示之间的换算由 `Calculation/Geometry/SegmentCalc.hpp` 的 `convert_structure` 提供。
 *
 *  前置条件与退化：方向向量为零向量、`TwoPoints` 两端点重合、或任一分量含 NaN / ±Inf 都属退化输入；
 *  本类型不校验，图元运算在退化或非有限输入下走统一失败通道（`contains` 为 `false`，数值查询为 NaN）。
 *
 *  本类型只承载数据：不带成员函数、不做校验，也不提供长度 / 包含 / 距离等图元运算。
 */
namespace ID::Math::Geometry2D
{
    enum class SegmentDataStructure : std::uint8_t
    {
        TwoPoints,              // 由两点表示的线段
        PointAndVector,         // 由起点 + 方向向量表示的线段
    };

    template <SegmentDataStructure DataStructure>
    struct Segment;

    template <>
    struct Segment<SegmentDataStructure::TwoPoints>
    {
        Position start;
        Position end;
    };

    template <>
    struct Segment<SegmentDataStructure::PointAndVector>
    {
        Position start;
        Vec2 direction;
    };
} // namespace ID::Math::Geometry2D