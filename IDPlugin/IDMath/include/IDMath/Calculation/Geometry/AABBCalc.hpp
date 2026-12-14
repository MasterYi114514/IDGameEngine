#pragma once

/**
 *  二维 / 三维 `AABB` 的结构转换（`convert_structure`）声明。
 *
 *  同一份头服务两个维度：2D 与 3D 各自在自己的命名空间里声明与特化。
 *  实现放在哪里：本头只留声明，特化定义在 `IDMath/Detail/AABBCalcImpl.hpp`。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/2D/AABB.hpp"
#include "IDMath/Geometry/3D/AABB.hpp"

namespace ID::Math::Geometry2D
{
    template <AABBDataStructure From, AABBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr AABB<To> convert_structure(const AABB<From>& box) noexcept;
} // namespace ID::Math::Geometry2D

namespace ID::Math::Geometry3D
{
    template <AABBDataStructure From, AABBDataStructure To>
    requires (From != To)
    ID_FORCEINLINE constexpr AABB<To> convert_structure(const AABB<From>& box) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/AABBCalcImpl.hpp"
