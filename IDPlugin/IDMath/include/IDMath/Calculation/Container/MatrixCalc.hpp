#pragma once

/**
 *  3D 齐次坐标下的矩阵构造与点 / 方向 / 法线变换。
 *
 *  这里只有**纯代数与几何**：平移、各轴缩放、绕单轴的旋转矩阵，以及齐次坐标 `w` 的语义
 *  （`w = 1` 是点、`w = 0` 是方向）。出现 near / far / fov / aspect / 深度约定 / clip / NDC /
 *  viewport / 屏幕像素 / 相机朝向约定的能力**不在这里**，它们归渲染层。
 *
 *  约定：
 *  - 矩阵行优先存储、`matrix * vector` 是列向量约定的 `M·v`，因此平移在**第 4 列**；
 *  - 角度一律弧度，旋转是右手正方向（绕 +X / +Y / +Z 按右手螺旋，与
 *    `Quat::from_axis_angle` 一致）；
 *  - 手性与镜像不另设 API：`scaling` 的负分量就是镜像，这是唯一的镜像通道；
 *  - 齐次除法的退化判定用公开常量 `kHomogeneousWTolerance`，`|w|` 不大于它的点
 *    视为退化（无穷远点或数值退化），需要判定请用返回 `bool` 的重载。
 *
 *  实现放在哪里：本头只留声明；`constexpr` 入口的定义在
 *  `IDMath/Detail/MatrixCalcImpl.hpp`，公开头在末尾包含它。三个
 *  `rotation_*_radians` 依赖 `sin`/`cos`，不是 `constexpr`，定义为 `inline` 放在同一个
 *  实现头里（与 `Quaternion.hpp` 对 `from_axis_angle` 的口径一致：进不了常量表达式）。
 */

#include "IDMathCore.hpp"
#include "IDMath/Container/Matrix.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Geometry/3D/Position.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

#include <limits>

namespace ID::Math
{
    /**
     *  齐次坐标 `w` 的退化阈值：`|w|` 不大于它的点变换视为退化。
     *
     *  取 `4 * epsilon(float)`：单精度下 `1 + a` 与 `1` 不可区分的量级，也正是
     *  齐次坐标在投影之后“权重被舍入吃掉”的边界。它是**绝对**阈值，不是相对阈值：
     *  `w` 本身无量纲尺度含义，只能按 1 附近比较。
     */
    inline constexpr float kHomogeneousWTolerance = 4 * std::numeric_limits<float>::epsilon();

    /**
     *  @brief 平移矩阵：`M·(x, y, z, 1)` 等于把点平移 `offset`
     *  @param offset 平移量（上层空间的位移）
     */
    ID_FORCEINLINE constexpr Mat4 translation(const Vec3& offset) noexcept;

    /**
     *  @brief 各轴缩放矩阵
     *  @param scale 三个轴的缩放系数；负分量即该轴的镜像
     *  @note 镜像 / 手性翻转只由这里表达，不另设 `reflect` 类 API。
     */
    ID_FORCEINLINE constexpr Mat4 scaling(const Vec3& scale) noexcept;

    /**
     *  @brief 绕 +X 轴的右手旋转矩阵
     *  @param radians 旋转角，弧度
     *  @note 依赖 `sin`/`cos`，不是 `constexpr`。
     */
    Mat4 rotation_x_radians(float radians) noexcept;

    /**
     *  @brief 绕 +Y 轴的右手旋转矩阵
     *  @param radians 旋转角，弧度
     *  @note 依赖 `sin`/`cos`，不是 `constexpr`。
     */
    Mat4 rotation_y_radians(float radians) noexcept;

    /**
     *  @brief 绕 +Z 轴的右手旋转矩阵
     *  @param radians 旋转角，弧度
     *  @note 依赖 `sin`/`cos`，不是 `constexpr`。
     */
    Mat4 rotation_z_radians(float radians) noexcept;

    /**
     *  @brief 判定 4x4 矩阵是否是可用的仿射变换矩阵
     *  @param matrix 待判定矩阵
     *  @return 末行逐位等于 `(0, 0, 0, 1)` 且全部 16 个元素有限时返回 `true`
     *  @note 判据在**末行**：平移在第 4 列（行优先存储 + 列向量 `M·v`），末行负责把 `w`
     *        留在 1、不产生透视除法。逐位相等、不做容差：平移 / 旋转 / 缩放相乘得到的矩阵
     *        末行是精确的 `(0, 0, 0, 1)`（0 与 1 参与的乘加不引入误差），带透视的矩阵不满足它。
     */
    ID_FORCEINLINE constexpr bool is_affine(const Mat4& matrix) noexcept;

    /**
     *  @brief 齐次变换一个点，带齐次除法与显式的失败通道
     *  @param matrix 变换矩阵；不要求是仿射矩阵
     *  @param point  待变换的点（按 `w = 1` 参与齐次乘法）
     *  @param out    成功时写入；**失败时不修改**。用出参是为了让调用方复用已有对象，
     *                避免返回“可能没有值”的包装类型
     *  @return `|w| <= kHomogeneousWTolerance`（含 `w` 为 NaN）时返回 `false`；成功写入并返回 `true`
     */
    ID_FORCEINLINE constexpr bool transform_point(const Mat4& matrix, const Geometry3D::Position& point, Geometry3D::Position& out) noexcept;

    /**
     *  @brief 齐次变换一个点的便捷通道
     *  @param matrix 变换矩阵
     *  @param point  待变换的点
     *  @return 变换后的点；`|w| <= kHomogeneousWTolerance` 时返回三分量都是 NaN 的点
     *          （与 `Vector::normalized()` 对退化输入的 NaN 口径一致）
     *  @note 需要判定成功与失败请用返回 `bool` 的重载。
     */
    ID_FORCEINLINE constexpr Geometry3D::Position transform_point(const Mat4& matrix, const Geometry3D::Position& point) noexcept;

    /**
     *  @brief 按方向（`w = 0`）变换一个向量：只走线性部分，忽略平移
     *  @param matrix    变换矩阵
     *  @param direction 待变换的方向（位移或方向向量，不必单位化）
     *  @return 线性部分乘以 `direction` 的结果；齐次除法不参与
     */
    ID_FORCEINLINE constexpr Vec3 transform_direction(const Mat4& matrix, const Vec3& direction) noexcept;

    /**
     *  @brief 用线性部分的**逆转置**变换一个法线，带失败通道
     *  @param matrix 变换矩阵
     *  @param normal 待变换的法线（不必单位化）
     *  @param out    成功时写入；**失败时不修改**。用出参是为了让调用方复用已有对象，
     *                避免返回“可能没有值”的包装类型
     *  @return 线性部分（左上 3x3）不可逆时返回 `false`；成功写入并返回 `true`
     *  @note 同一矩阵的逆转置应当按矩阵复用：在逐法线循环里反复调用本函数会重复求逆，
     *        正确做法是先自己算一次 `Mat3::invert` 再批量乘。刚体变换（只有旋转）的
     *        逆转置等于旋转本身，那种情况下直接用 `transform_direction` 已经正确。
     *  @note “不可逆”的判定复用 `Mat3::invert` 的尺度相关阈值，不另设容差。
     */
    ID_FORCEINLINE constexpr bool transform_normal(const Mat4& matrix, const Vec3& normal, Vec3& out) noexcept;
} // namespace ID::Math

// `constexpr` 入口与三个 `rotation_*_radians` 的定义放在 Detail/MatrixCalcImpl.hpp 中，
// 在此包含以保证 MatrixCalc.hpp 自包含。该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/MatrixCalcImpl.hpp"
