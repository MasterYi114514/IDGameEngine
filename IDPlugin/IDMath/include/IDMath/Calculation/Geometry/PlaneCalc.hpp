#pragma once

/**
 *  三维 `Plane` 的结构转换（`convert_structure`）声明。
 *
 *  实现放在哪里：本头只留声明，特化定义在 `IDMath/Detail/PlaneCalcImpl.hpp`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Plane.hpp"

namespace ID::Math::Geometry3D
{
    template <PlaneDataStructure From, PlaneDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr Plane<To> convert_structure(const Plane<From>& plane) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/PlaneCalcImpl.hpp"
