#pragma once

/**
 *  二维 / 三维 `OBB` 的结构转换（`convert_structure`）声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  实现放在哪里：本头只留声明，特化定义与内部辅助函数在 `IDMath/Detail/OBBCalcImpl.hpp`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/OBB.hpp"
#include "IDMath/Geometry/3D/OBB.hpp"

namespace ID::Math::Geometry2D
{
    template <OBBDataStructure From, OBBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr OBB<To> convert_structure(const OBB<From>& obb) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <OBBDataStructure From, OBBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr OBB<To> convert_structure(const OBB<From>& obb) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/OBBCalcImpl.hpp"
