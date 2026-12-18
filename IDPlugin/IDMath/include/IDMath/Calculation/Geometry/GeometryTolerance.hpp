#pragma once

/**
 *  几何容差：本插件全部图元运算的唯一容差口径。
 *
 *  消费者不要为图元运算另定 eps：退化判据、`contains` 与 `distance_squared` 的边界判定全部按本文件的
 *  常量与 `geometry_tolerance(scale)` 取值。改动这里的取值会同时改变全部图元的边界行为，属于契约变更。
 *
 *  三条口径：
 *  - 退化判据（长度 / 法向模 / 朝向四元数的模）用零容差与其平方：
 *    `|v| <= kGeometryZeroTolerance` 等价于 `|v|² <= kGeometryZeroToleranceSquared`；
 *  - `Circle` / `Sphere` 的退化以 `!(radius > 0)` 判定，不套用上一组长度判据（正半径 1e-7 仍合法）；
 *  - 近似判定（边界包含、相切、平行、共面）用相对容差经 `geometry_tolerance(scale)` 尺度化：
 *    `tol = kGeometryRelativeEpsilon * max(1, |scale|)`；`scale` 由各函数按自己参与计算的全部
 *    输入数值取绝对值最大者，具体构成写在各函数的文档块里。
 *
 *  本文件没有对应的 `Detail/XxxImpl.hpp`：内容只有三个常量、一个一行式内联函数与共享的侧分类枚举，
 *  定义直接留在本头。
 *
 *  侧分类枚举 `PlaneSide` 放在本头是几何层的共享词汇：3D `Plane` 与 2D 线性图元的 `side_of` 共用
 *  同一套“负侧 / 在边界上 / 正侧”取值，避免 2D / 3D 的公开头互相依赖。
 */

#include <cstdint>

#include "IDMathCore.hpp"
#include "IDMath/Calculation/ScalarCalc.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

namespace ID::Math
{
    /**
     *  @brief 平面 / 2D 线性图元相对给定点的侧分类
     *  @note 3D `Plane` 的 `side_of` 与 2D `Line` / `Ray` / `Segment` 的 `side_of` 共用本枚举；
     *        2D 下 `OnPlane` 表示点落在该线性图元所在直线上（`|signed_distance| <= tolerance`）。
     *        `signed_distance` 为正侧即法向（2D 为方向左侧）指向的一侧。
     */
    enum class PlaneSide : std::uint8_t
    {
        Negative = 0,   // 负侧
        OnPlane  = 1,   // 边界容差内（2D：落在所在直线上）
        Positive = 2,   // 正侧（法向 / 2D 方向左侧）
    };

    static_assert(sizeof(PlaneSide) == sizeof(std::uint8_t), "PlaneSide 的底层类型必须是 std::uint8_t");

    // 几何退化判据（长度 / 法向模 / 朝向四元数的模）：|v| <= kGeometryZeroTolerance，等价平方阈值；
    // Circle / Sphere 的半径不套用本判据，另按 !(radius > 0) 判定
    inline constexpr float kGeometryZeroTolerance = 1e-6f;
    inline constexpr float kGeometryZeroToleranceSquared = 1e-12f; // 与 Vector::kZeroToleranceSquared 同值

    // 几何近似判定（边界包含 / 相切 / 平行 / 共面）的相对容差
    inline constexpr float kGeometryRelativeEpsilon = 1e-5f;

    /**
     *  @brief 尺度化容差：`kGeometryRelativeEpsilon * max(1, |scale|)`
     *  @param scale 该次调用参与计算的全部输入数值的绝对值最大值（构成由调用它的函数规定）
     *  @return 该次调用的绝对容差
     *  @note `|scale| <= 1` 时容差恒为 `kGeometryRelativeEpsilon`，小尺度输入不会被放大容差；
     *        `scale` 为 NaN 时按公式 `magnitude > 1` 的比较不成立、取 `1` 的尺度，因此调用方必须先判退化把
     *        NaN 输入排除
     */
    ID_FORCEINLINE constexpr float geometry_tolerance(float scale) noexcept
    {
        const float magnitude = abs(scale);
        return kGeometryRelativeEpsilon * (magnitude > 1.0f ? magnitude : 1.0f);
    }
} // namespace ID::Math
