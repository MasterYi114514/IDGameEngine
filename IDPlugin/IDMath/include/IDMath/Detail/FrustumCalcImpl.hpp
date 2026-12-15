#pragma once

/**
 *  `Frustum` 的图元运算定义（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  退化判定复用 `Geometry3D::is_degenerate(const Plane<DataStructure>&)`，因此本文件包含
 *  `PlaneCalc.hpp`（公开头之间的单向依赖：Frustum → Plane，反之不成立）。
 *
 *  谁能包含它：只允许对应的公开头 `IDMath/Calculation/Geometry/FrustumCalc.hpp` 在**末尾**包含。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Frustum.hpp"
#include "IDMath/Calculation/Geometry/PlaneCalc.hpp"
#include "IDMath/Calculation/Geometry/FrustumCalc.hpp"

namespace ID::Math::Geometry3D
{
    ID_FORCEINLINE constexpr bool is_degenerate(const Frustum& frustum) noexcept
    {
        return is_degenerate(frustum.left)
            || is_degenerate(frustum.right)
            || is_degenerate(frustum.bottom)
            || is_degenerate(frustum.top)
            || is_degenerate(frustum.near_plane)
            || is_degenerate(frustum.far_plane);
    }
} // namespace ID::Math::Geometry3D
