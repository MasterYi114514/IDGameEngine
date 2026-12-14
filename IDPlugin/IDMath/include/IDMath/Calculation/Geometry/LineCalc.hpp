#pragma once

/**
 *  二维 / 三维 `Line` 的结构转换（`convert_structure`）声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  实现放在哪里：本头只留声明，特化定义在 `IDMath/Detail/LineCalcImpl.hpp`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/Line.hpp"
#include "IDMath/Geometry/3D/Line.hpp"

namespace ID::Math::Geometry2D
{
    template <LineDataStructure From, LineDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Line<To> convert_structure(const Line<From>& line) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <LineDataStructure From, LineDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Line<To> convert_structure(const Line<From>& line) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/LineCalcImpl.hpp"
