#pragma once

/**
 *  齐次坐标下的矩阵构造与点 / 方向 / 法线变换（2D 与 3D）。
 *
 *  这里只有**纯代数与几何**：平移、各轴缩放、绕单轴 / 任意轴 / 四元数的旋转矩阵、
 *  TRS 复合与分解、2D 仿射构造与点 / 方向变换、法线矩阵预计算与复用，以及齐次坐标
 *  `w` 的语义（`w = 1` 是点、`w = 0` 是方向）。出现 near / far / fov / aspect / 深度约定 /
 *  clip / NDC / viewport / 屏幕像素 / 相机朝向约定的能力**不在这里**，它们归渲染层。
 *
 *  约定：
 *  - 矩阵行优先存储、`matrix * vector` 是列向量约定的 `M·v`，因此平移在**最后一列**
 *    （3D 第 4 列、2D 第 3 列）；
 *  - 角度一律弧度，2D 逆时针为正、3D 旋转是右手正方向（绕 +X / +Y / +Z 按右手螺旋，与
 *    `Quaternion<T>::from_axis_angle` 一致）；
 *  - 矩阵层不另设镜像 API：`scaling` / `scaling_2d` 的负分量就是矩阵层的镜像通道；
 *    标架层的 z 镜像手性翻转不属矩阵层，见 `Geometry3D::BasicCoordinate::mirrored()`；
 *  - 齐次除法的退化判定：`float` 沿用公开常量 `kHomogeneousWTolerance`，模板版本用
 *    `homogeneous_w_tolerance<T>()`；`|w|` 不大于它的点视为退化（无穷远点或数值退化），
 *    需要判定请用返回 `bool` 的重载；
 *  - 矩阵运算按标量 `T` 模板化（`IsDecimal`，`float` / `double`）；既有 `float` 别名
 *    `Mat4` / `Vec3` / `Position` 等调用按模板实参推导保持源兼容；
 *  - 标量实参能否接受字面量隐式转换，取决于 `T` 是否由该标量实参推导：由标量实参推导 `T` 的入口
 *    （`rotation_*_radians`、`rotation_2d_radians`、`rotation_axis_angle(axis, radians)` 等）
 *    保留 `T` 推导（未置入非推导上下文），实参必须本身就是 `float` / `double`，整数字面量 `2`
 *    推不出 `T`、不参与隐式转换；`Geometry2D` / `Geometry3D` 的 `BasicPosition<T>` 标量形参已置于
 *    `std::type_identity_t<T>` 非推导上下文，`p * 2`、`lerp(p, q, 0.5)` 按 `T` 隐式转换；
 *    `Geometry3D::lerp(a, b, t)` 的 `t` 仍参与 `T` 推导，须与标架同型实参；
 *    `BasicCoordinate::from_axis_angle(origin, axis, radians)` 是类模板的静态成员，`T` 由类模板固定，
 *    可接受字面量隐式转换。
 *
 *  实现放在哪里：本头只留声明；`constexpr` 入口的定义在
 *  `IDMath/Detail/MatrixCalcImpl.hpp`，公开头在末尾包含它。依赖 `sin`/`cos` 的旋转构造
 *  （`rotation_*_radians`、`rotation_2d_radians`、`rotation_axis_angle`）不是 `constexpr`，
 *  定义为 `inline` 放在同一个实现头里（与 `Quaternion.hpp` 对 `from_axis_angle` 的口径一致：
 *  进不了常量表达式）。
 */

#include "IDMathCore.hpp"
#include "IDMath/Container/Matrix.hpp"
#include "IDMath/Container/Quaternion.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Geometry/2D/Position.hpp"
#include "IDMath/Geometry/3D/Position.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

#include <limits>
#include <type_traits>

namespace ID::Math
{
    /**
     *  齐次坐标 `w` 的退化阈值（`float` 版）：`|w|` 不大于它的点变换视为退化。
     *
     *  取 `4 * epsilon(float)`：单精度下 `1 + a` 与 `1` 不可区分的量级，也正是
     *  齐次坐标在投影之后“权重被舍入吃掉”的边界。它是**绝对**阈值，不是相对阈值：
     *  `w` 本身无量纲尺度含义，只能按 1 附近比较。
     */
    inline constexpr float kHomogeneousWTolerance = 4 * std::numeric_limits<float>::epsilon();

    /**
     *  @brief 按标量类型给出齐次坐标 `w` 的退化阈值
     *  @tparam T 标量类型（`float` / `double`）
     *  @return `4 * std::numeric_limits<T>::epsilon()`；`float` 版与 `kHomogeneousWTolerance` 相等
     *  @note 判据是绝对阈值，不随矩阵尺度变化：`w` 无量纲尺度含义，按 1 附近比较。
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T homogeneous_w_tolerance() noexcept;

    /**
     *  @brief TRS 复合数据载体：平移、旋转（单位四元数）、各轴缩放
     *
     *  纯数据 POD（无成员函数、可平凡复制）；默认值是单位变换（平移 0、旋转 identity、缩放 1）。
     *  字段语义与复合顺序见 `compose_trs`：矩阵为 `T * R * S`，先缩放再旋转再平移。
     */
    template <typename T> requires IsDecimal<T>
    struct Trs
    {
        Vector<T, 3>    translation{};                              // 平移量（上层空间的位移）
        Quaternion<T>   rotation{};                                 // 单位四元数朝向；默认 identity
        Vector<T, 3>    scale{ T{ 1 }, T{ 1 }, T{ 1 } };            // 各轴缩放系数；负分量表示反射
    };

    static_assert(std::is_trivially_copyable_v<Trs<float>> && std::is_trivially_copyable_v<Trs<double>>,
                  "Trs 必须可平凡复制，否则不能整块搬运");
    static_assert(std::is_standard_layout_v<Trs<float>> && std::is_standard_layout_v<Trs<double>>,
                  "Trs 必须标准布局");

    // ---------------------------------------------------------------- 3D 构造
    /**
     *  @brief 平移矩阵：`M·(x, y, z, 1)` 等于把点平移 `offset`
     *  @param offset 平移量（上层空间的位移）
     *  @return 4x4 齐次平移矩阵，平移量在第 4 列
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 4, 4> translation(const Vector<T, 3>& offset) noexcept;

    /**
     *  @brief 各轴缩放矩阵
     *  @param scale 三个轴的缩放系数；负分量即该轴的镜像
     *  @return 4x4 齐次缩放矩阵
     *  @note 矩阵层的镜像 / 反射只由负缩放分量表达，不另设 `reflect` 类 API；
     *        标架层的 z 镜像手性翻转见 `Geometry3D::BasicCoordinate::mirrored()`。
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 4, 4> scaling(const Vector<T, 3>& scale) noexcept;

    /**
     *  @brief 绕 +X 轴的右手旋转矩阵
     *  @param radians 旋转角，弧度
     *  @return 4x4 齐次旋转矩阵
     *  @note 依赖 `sin`/`cos`，不是 `constexpr`。
     */
    template <typename T> requires IsDecimal<T>
    Matrix<T, 4, 4> rotation_x_radians(T radians) noexcept;

    /**
     *  @brief 绕 +Y 轴的右手旋转矩阵
     *  @param radians 旋转角，弧度
     *  @return 4x4 齐次旋转矩阵
     *  @note 依赖 `sin`/`cos`，不是 `constexpr`。
     */
    template <typename T> requires IsDecimal<T>
    Matrix<T, 4, 4> rotation_y_radians(T radians) noexcept;

    /**
     *  @brief 绕 +Z 轴的右手旋转矩阵
     *  @param radians 旋转角，弧度
     *  @return 4x4 齐次旋转矩阵
     *  @note 依赖 `sin`/`cos`，不是 `constexpr`。
     */
    template <typename T> requires IsDecimal<T>
    Matrix<T, 4, 4> rotation_z_radians(T radians) noexcept;

    /**
     *  @brief 绕任意轴的右手旋转矩阵
     *  @param axis    旋转轴（前置条件：非零向量；内部单位化，零轴会产生 NaN 分量）
     *  @param radians 旋转角，弧度
     *  @return 4x4 齐次旋转矩阵，与 `Quaternion<T>::from_axis_angle(axis, radians).to_matrix4()`
     *          对合法输入一致
     *  @note 依赖 `sin`/`cos`，不是 `constexpr`。零轴会得到 NaN 分量，需要失败通道请先用
     *        `Quaternion<T>::try_from_axis_angle`。
     */
    template <typename T> requires IsDecimal<T>
    Matrix<T, 4, 4> rotation_axis_angle(const Vector<T, 3>& axis, T radians) noexcept;

    /**
     *  @brief 由四元数得到 4x4 旋转矩阵
     *  @param orientation 旋转四元数；按已单位化的口径处理（与 `Quaternion::to_matrix4` 一致）
     *  @return 左上 3x3 为旋转、末行 `(0, 0, 0, 1)` 的 4x4 齐次矩阵
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 4, 4> rotation_quaternion(const Quaternion<T>& orientation) noexcept;

    /**
     *  @brief 复合 TRS 为 4x4 变换矩阵
     *  @param trs 平移、旋转、缩放数据
     *  @return 语义为 `T * R * S` 的矩阵，即对点先施加缩放 `S`、再旋转 `R`、最后平移 `T`
     *  @note 顺序固定为 `T * R * S`（与列向量 `M·p` 一致）；平移列直接取 `translation`，
     *        左上 3x3 的每一列是 `R` 的对应列乘以 `scale` 的对应分量（因此负缩放即该轴反射）。
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 4, 4> compose_trs(const Trs<T>& trs) noexcept;

    /**
     *  @brief 把仿射矩阵分解为 TRS（仅接受无剪切的 `R·S` 线性部分）
     *  @param matrix 待分解的 4x4 齐次矩阵
     *  @param out    成功时写入；**失败时不修改**（调用方复用已有对象，避免可选类型构造）
     *  @return 成功返回 `true`；下列任一情况返回 `false`：
     *          - `matrix` 不是仿射矩阵（末行不逐位等于 `(0, 0, 0, 1)` 或含非有限元素）；
     *          - 线性部分任一列长度为零（零缩放退化，矩阵奇异，不能表示为非零 `S` 的 `R·S`）；
     *          - 三列各自归一化后不是两两正交（存在剪切 / 非均匀斜切），判据为列单位向量的
     *            点积绝对值不超过 `Matrix<T, 3, 3>::kRelativeEpsilon`
     *  @note 负缩放 / 反射约定：`scale.y` 与 `scale.z` 恒为非负（列长度），反射统一归入
     *        `scale.x` 的符号（`det(线性部分) < 0` 时 `scale.x = -|col0|`），旋转吸收符号调整，
     *        因此输出的 `rotation` 恒为右手旋转（`det(R) = +1`）；对同一矩阵
     *        `compose_trs(trs)` 在舍入容差内复原 `matrix`。
     *  @note 平移列直接取自矩阵第 4 列；无缩放退化（零列）按失败处理，不输出退化结果。
     */
    template <typename T> requires IsDecimal<T>
    constexpr bool try_decompose_trs(const Matrix<T, 4, 4>& matrix, Trs<T>& out) noexcept;

    // ---------------------------------------------------------------- 2D 仿射
    /**
     *  @brief 2D 平移矩阵（行优先、列向量、平移在第 3 列）
     *  @param offset 2D 平移量
     *  @return 3x3 齐次矩阵，末行 `(0, 0, 1)`
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 3, 3> translation_2d(const Vector<T, 2>& offset) noexcept;

    /**
     *  @brief 2D 旋转矩阵：逆时针为正角
     *  @param radians 旋转角，弧度
     *  @return 3x3 齐次矩阵，左上 2x2 为 `[[cos, -sin], [sin, cos]]`，末行 `(0, 0, 1)`
     *  @note 依赖 `sin`/`cos`，不是 `constexpr`。
     */
    template <typename T> requires IsDecimal<T>
    Matrix<T, 3, 3> rotation_2d_radians(T radians) noexcept;

    /**
     *  @brief 2D 各轴缩放矩阵
     *  @param scale 两个轴的缩放系数；负分量表示该轴镜像
     *  @return 3x3 齐次矩阵，左上 2x2 为 `diag(scale.x, scale.y)`，末行 `(0, 0, 1)`
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Matrix<T, 3, 3> scaling_2d(const Vector<T, 2>& scale) noexcept;

    /**
     *  @brief 2D 齐次变换一个点（`w = 1`），带齐次除法与显式的失败通道
     *  @param matrix 3x3 变换矩阵；不要求是仿射矩阵
     *  @param point  待变换的 2D 点（按 `w = 1` 参与齐次乘法）
     *  @param out    成功时写入；**失败时不修改**（调用方复用已有对象）
     *  @return `|w| <= homogeneous_w_tolerance<T>()`（含 `w` 为 NaN）时返回 `false`；
     *          成功写入并返回 `true`
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool transform_point(const Matrix<T, 3, 3>& matrix,
                                                  const Geometry2D::BasicPosition<T>& point,
                                                  Geometry2D::BasicPosition<T>& out) noexcept;

    /**
     *  @brief 2D 齐次变换一个点的便捷通道
     *  @param matrix 3x3 变换矩阵
     *  @param point  待变换的 2D 点
     *  @return 变换后的点；`|w| <= homogeneous_w_tolerance<T>()` 时返回两分量都是 NaN 的点
     *  @note 需要判定成功与失败请用返回 `bool` 的重载。
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Geometry2D::BasicPosition<T> transform_point(const Matrix<T, 3, 3>& matrix,
                                                                          const Geometry2D::BasicPosition<T>& point) noexcept;

    /**
     *  @brief 2D 方向变换（`w = 0`）：只走线性 2x2 部分，忽略平移
     *  @param matrix    3x3 变换矩阵
     *  @param direction 待变换的 2D 方向（不必单位化）
     *  @return 线性部分乘以 `direction` 的结果；齐次除法不参与
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 2> transform_direction(const Matrix<T, 3, 3>& matrix, const Vector<T, 2>& direction) noexcept;

    // ---------------------------------------------------------------- 3D 判定与变换
    /**
     *  @brief 判定 4x4 矩阵是否是可用的仿射变换矩阵
     *  @param matrix 待判定矩阵
     *  @return 末行逐位等于 `(0, 0, 0, 1)` 且全部 12 个非末行元素有限时返回 `true`
     *  @note 判据在**末行**：平移在第 4 列（行优先存储 + 列向量 `M·v`），末行负责把 `w`
     *        留在 1、不产生透视除法。逐位相等、不做容差：平移 / 旋转 / 缩放相乘得到的矩阵
     *        末行是精确的 `(0, 0, 0, 1)`（0 与 1 参与的乘加不引入误差），带透视的矩阵不满足它。
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool is_affine(const Matrix<T, 4, 4>& matrix) noexcept;

    /**
     *  @brief 齐次变换一个点（`w = 1`），带齐次除法与显式的失败通道
     *  @param matrix 4x4 变换矩阵；不要求是仿射矩阵
     *  @param point  待变换的 3D 点（按 `w = 1` 参与齐次乘法）
     *  @param out    成功时写入；**失败时不修改**。用出参是为了让调用方复用已有对象，
     *                避免返回“可能没有值”的包装类型
     *  @return `|w| <= homogeneous_w_tolerance<T>()`（含 `w` 为 NaN）时返回 `false`；
     *          成功写入并返回 `true`
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr bool transform_point(const Matrix<T, 4, 4>& matrix,
                                                  const Geometry3D::BasicPosition<T>& point,
                                                  Geometry3D::BasicPosition<T>& out) noexcept;

    /**
     *  @brief 齐次变换一个点的便捷通道
     *  @param matrix 4x4 变换矩阵
     *  @param point  待变换的 3D 点
     *  @return 变换后的点；`|w| <= homogeneous_w_tolerance<T>()` 时返回三分量都是 NaN 的点
     *          （与 `Vector::normalized()` 对退化输入的 NaN 口径一致）
     *  @note 需要判定成功与失败请用返回 `bool` 的重载。
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Geometry3D::BasicPosition<T> transform_point(const Matrix<T, 4, 4>& matrix,
                                                                          const Geometry3D::BasicPosition<T>& point) noexcept;

    /**
     *  @brief 按方向（`w = 0`）变换一个 3D 向量：只走线性部分，忽略平移
     *  @param matrix    4x4 变换矩阵
     *  @param direction 待变换的方向（位移或方向向量，不必单位化）
     *  @return 线性部分乘以 `direction` 的结果；齐次除法不参与
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 3> transform_direction(const Matrix<T, 4, 4>& matrix, const Vector<T, 3>& direction) noexcept;

    /**
     *  @brief 齐次变换一个 4 分量向量：返回原始 `M·v`（不做齐次除法）
     *  @param matrix 4x4 变换矩阵
     *  @param vector 4 分量齐次向量（点用 `w = 1`、方向用 `w = 0`）
     *  @return `matrix * vector` 的四个原始分量，不对 `w` 做除法
     *  @note 需要判断 `w` 是否退化由调用方按 `homogeneous_w_tolerance<T>()` 自行判定；
     *        需要带除法与失败通道的点变换请用 `transform_point`。
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 4> transform_homogeneous(const Matrix<T, 4, 4>& matrix, const Vector<T, 4>& vector) noexcept;

    /**
     *  @brief 计算 4x4 矩阵线性部分的逆转置（法线矩阵）
     *  @param matrix 4x4 变换矩阵（只看左上 3x3 线性部分，平移与末行不参与）
     *  @param out    成功时写入逆转置 3x3 矩阵；**失败时不修改**（调用方复用已有对象）
     *  @return 线性部分可逆时返回 `true`；不可逆（奇异 / 近奇异 / 含非有限元素）返回 `false`
     *  @note “不可逆”的判定复用 `Matrix<T, 3, 3>::invert` 的尺度相关阈值，不另设容差。
     *  @note 用法：在逐法线循环前按矩阵调用一次本函数得到 `normal_matrix`，循环里用
     *        `transform_normal(normal_matrix, normal)` 直接乘，避免每条法线重复求逆。
     */
    template <typename T> requires IsDecimal<T>
    constexpr bool try_normal_matrix(const Matrix<T, 4, 4>& matrix, Matrix<T, 3, 3>& out) noexcept;

    /**
     *  @brief 用预计算的法线矩阵（线性部分的逆转置）变换一个法线
     *  @param normal_matrix 线性部分的逆转置，通常来自 `try_normal_matrix`
     *  @param normal        待变换的法线（不必单位化）
     *  @return `normal_matrix * normal`；不做归一化
     *  @note 调用方保证 `normal_matrix` 已是逆转置；矩阵奇异时请先在 `try_normal_matrix` 处
     *        走失败通道。逐法线循环请先算一次法线矩阵再批量乘。
     */
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 3> transform_normal(const Matrix<T, 3, 3>& normal_matrix, const Vector<T, 3>& normal) noexcept;

    /**
     *  @brief 用线性部分的**逆转置**变换一个法线，带失败通道
     *  @param matrix 4x4 变换矩阵
     *  @param normal 待变换的法线（不必单位化）
     *  @param out    成功时写入；**失败时不修改**。用出参是为了让调用方复用已有对象，
     *                避免返回“可能没有值”的包装类型
     *  @return 线性部分（左上 3x3）不可逆时返回 `false`；成功写入并返回 `true`
     *  @note 内部走 `try_normal_matrix` + 3x3 法线矩阵乘法；逐法线循环里反复调用本函数仍会
     *        每条法线重复求逆，正确做法是先按矩阵调用一次 `try_normal_matrix` 得到
     *        `normal_matrix`，再在循环里用 `transform_normal(normal_matrix, normal)` 批量乘。
     *        刚体变换（只有旋转）的逆转置等于旋转本身，那种情况下直接用 `transform_direction`
     *        已经正确。
     *  @note “不可逆”的判定复用 `Matrix<T, 3, 3>::invert` 的尺度相关阈值，不另设容差。
     */
    template <typename T> requires IsDecimal<T>
    constexpr bool transform_normal(const Matrix<T, 4, 4>& matrix, const Vector<T, 3>& normal, Vector<T, 3>& out) noexcept;
} // namespace ID::Math

// `constexpr` 入口与依赖三角函数的旋转构造的定义放在 Detail/MatrixCalcImpl.hpp 中，
// 在此包含以保证 MatrixCalc.hpp 自包含。该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/MatrixCalcImpl.hpp"
