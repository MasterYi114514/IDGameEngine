#pragma once

/**
 *  三维 `Frustum` 的图元运算声明。
 *
 *  实现放在哪里：本头只留声明，定义在 `IDMath/Detail/FrustumCalcImpl.hpp`。
 *  本批只提供退化判定：六平面的法向量朝向没有约定（见 `Geometry/3D/Frustum.hpp`），
 *  `contains` / `closest_point` / `distance` / `bounds_of` 需要先冻结朝向约定，尚未提供。
 */

#include "IDMathCore.hpp"

#include "IDMath/Geometry/3D/Frustum.hpp"

namespace ID::Math::Geometry3D
{
    /**
     *  @brief 视锥体是否退化
     *  @param frustum 待判定视锥体
     *  @return 六个平面（`left` / `right` / `bottom` / `top` / `near_plane` / `far_plane`）中
     *          任一 `is_degenerate` 为 `true` 时为 `true`（即任一平面法向量的长度平方不超过
     *          `kGeometryZeroToleranceSquared`）
     */
    ID_FORCEINLINE constexpr bool is_degenerate(const Frustum& frustum) noexcept;
} // namespace ID::Math::Geometry3D

#include "IDMath/Detail/FrustumCalcImpl.hpp"
