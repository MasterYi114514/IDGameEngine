#pragma once

/**
 *  `Geometry3D::BasicCoordinate<T>`：三维刚体标架（坐标系），把 local 空间的点 / 方向映射到
 *  它所在的上一层（parent）空间。
 *
 *  `T` 只能是 `float` 或 `double`（`IsDecimal`）；别名 `Coordinate` 是 `float` 版本
 *  （源兼容的默认精度），`Coordinated` 是 `double` 版本。
 *
 *  不变量与取舍：
 *  - `m_orientation` 恒为单位四元数：构造与 `set_orientation` 时就地归一，
 *    因此 `inverted()` 只需要取共轭并反解原点，精确且**没有失败通道**；
 *  - 不承载手性、单位、缓存或父标架指针：手性由使用方的轴朝向约定决定，
 *    要让局部轴变成“右手 / 左手”是构造时选的基向量，不是本类型的字段；需要镜像表示时用
 *    `mirrored()`，它按约定返回右手系四元数的镜像表示；
 *  - 布局：`Quaternion<T>`（`float` 版 16 字节、`alignas(16)`）在前、`BasicPosition<T>`
 *    （`float` 版 12 字节、自然对齐）在后，因此 `float` 版 `sizeof == 32`、
 *    `alignof == 16`、trivially copyable、standard layout，可整体 memcpy 或上传常量缓冲；
 *  - 点与位移仍然按类型区分：本类型只提供 `Position -> Position` 与 `Vector -> Vector`
 *    的变换入口，不把点当向量、也不为它们提供互相吞并的重载。
 *
 *  编译期能力：除 `from_axis_angle` / `from_euler_xyz` / `try_from_axis_angle` 外全部是
 *  `constexpr`（前两者依赖 `Quat::from_axis_angle` 的 `sin`/`cos`，与 `Quaternion.hpp` 的
 *  口径一致，只在运行期可用，并且调用方必须链接 `IDMath`；`try_from_axis_angle` 同理）。
 *
 *  实现放在哪里：本头只留契约与一行式访问器；`constexpr` 成员与两个自由函数的定义在
 *  `IDMath/Detail/Coordinate3DImpl.hpp`，公开头在末尾包含它。
 *
 *  角度单位一律**弧度**；旋转顺序与 `Quat::from_euler_xyz` 一致（`Rz * Ry * Rx`）。
 */

#include "IDMathCore.hpp"
#include "IDMath/Container/Matrix.hpp"
#include "IDMath/Container/Quaternion.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Geometry/3D/Position.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

namespace ID::Math::Geometry3D
{
    /**
     *  刚体标架：`parent_point = origin + R · local_point`，`R = orientation` 的旋转。
     *
     *  组合语义与 `Quat::operator*` / `Matrix::operator*` 同序：`compose(lhs, rhs)` 表示
     *  **先 `rhs` 后 `lhs`**，即把 `rhs` 的 local 空间经 `rhs` 抬到中间空间、再经 `lhs` 抬到上层。
     *
     *  法线：刚体变换的线性部分只有旋转，逆转置等于旋转本身，因此局部法线与局部方向
     *  用同一个入口变换（`to_parent` / `to_local` 的 `Vector<T, 3>` 重载）。非均匀缩放不是刚体变换，
     *  需要用 `Matrix<T, 4, 4>` 走 `Calculation/Container/MatrixCalc.hpp` 的 `transform_normal`。
     */
    template <typename T = float>
    requires IsDecimal<T>
    class BasicCoordinate
    {
    public:
        // 原点 (0,0,0)、朝向 identity
        static constexpr BasicCoordinate identity() noexcept { return BasicCoordinate{}; }

        // 同 identity：默认构造的标架是规范的
        constexpr BasicCoordinate() noexcept = default;

        /**
         *  @brief 由原点与朝向构造；朝向就地归一化
         *  @param origin      标架原点（在 parent 空间中的位置）
         *  @param orientation 朝向；不需要预先单位化，零四元数会得到 NaN 分量（与
         *                     `Quaternion<T>::normalized()` 的口径一致）
         */
        ID_FORCEINLINE constexpr BasicCoordinate(const BasicPosition<T>& origin, const Quaternion<T>& orientation) noexcept
            : m_orientation{ orientation.normalized() }, m_origin{ origin } { }

        // 只有原点：朝向 identity
        static constexpr BasicCoordinate from_origin(const BasicPosition<T>& origin) noexcept
        {
            return BasicCoordinate{ origin, Quaternion<T>::identity() };
        }

        // 只有朝向：原点在 (0,0,0)，朝向就归一
        static constexpr BasicCoordinate from_orientation(const Quaternion<T>& orientation) noexcept
        {
            return BasicCoordinate{ BasicPosition<T>{}, orientation };
        }

        /**
         *  @brief 绕任意轴构造朝向；轴不必单位化，角度是弧度
         *  @param origin  标架原点
         *  @param axis    旋转轴（前置条件：非零向量；零轴或非有限输入会得到 NaN 分量）
         *  @param radians 旋转角，弧度
         *  @note 依赖 `sin`/`cos`，不是 `constexpr`；调用方必须链接 `IDMath`。
         *        需要零安全的失败通道请用 `try_from_axis_angle`。
         */
        static BasicCoordinate from_axis_angle(const BasicPosition<T>& origin, const Vector<T, 3>& axis, T radians) noexcept;

        /**
         *  @brief 由欧拉角构造朝向，顺序与 `Quaternion<T>::from_euler_xyz` 一致（`Rz * Ry * Rx`）
         *  @param origin 标架原点
         *  @param rx     绕 X 轴转角（roll），弧度
         *  @param ry     绕 Y 轴转角（pitch），弧度
         *  @param rz     绕 Z 轴转角（yaw），弧度
         *  @note 依赖 `sin`/`cos`，不是 `constexpr`；调用方必须链接 `IDMath`。
         *        输入含非有限值时朝向分量传播为 NaN（与 `Quaternion<T>::from_euler_xyz` 一致）。
         */
        static BasicCoordinate from_euler_xyz(const BasicPosition<T>& origin, T rx, T ry, T rz) noexcept;

        /**
         *  @brief 零安全的轴角构造：零轴或非有限输入走失败通道
         *  @param origin  标架原点
         *  @param axis    旋转轴；不必单位化，内部单位化
         *  @param radians 旋转角，弧度
         *  @param out     成功时写入；**失败时不修改**（调用方复用已有对象，热路径避免可选类型构造）
         *  @return 轴与角度均有限且轴长度平方大于 `Vector<T, 3>::kZeroToleranceSquared` 时
         *          返回 `true`；零轴、次正规下溢或非有限输入返回 `false`
         *  @note 依赖 `sin`/`cos`，不是 `constexpr`；调用方必须链接 `IDMath`。
         *        与 `from_axis_angle` 的“零轴产生 NaN 分量”对应，只是把失败显式化。
         */
        static bool try_from_axis_angle(const BasicPosition<T>& origin, const Vector<T, 3>& axis, T radians, BasicCoordinate& out) noexcept;

        /**
         *  @brief 由三轴基构造标架：x 轴归一化，y 轴对 x 做 Gram–Schmidt 后归一化，z 轴取 `x × y`
         *  @param origin 标架原点
         *  @param x_axis 局部 +X 的期望方向；必须非零有限，内部归一化
         *  @param y_axis 局部 +Y 的期望方向；必须非零有限，且不能与 x 平行（Gram–Schmidt 后须非退化）
         *  @param z_axis 局部 +Z 的参考方向；必须非零有限，且与 `x × y` 的点积必须 `> 0`（右手基）；
         *                只参与手性判定，不要求与 x / y 垂直；不要求单位长度，模长只影响零向量 /
         *                溢出判据，不影响手性结论
         *  @param out    成功时写入单位四元数朝向；**失败时不修改**（调用方复用已有对象）
         *  @return 成功返回 `true`；下列任一情况返回 `false`：任一轴为零向量 / 含 NaN 或 ±inf、
         *          x 与 y 平行或反平行导致 Gram–Schmidt 退化、或 `z_axis · (x × y) <= 0`（左手基）
         *  @note z 轴由 `x × y` 确定而不是取输入的 `z_axis`，因此输出保证是右手正交基；
         *        朝向复用 `Quaternion<T>::from_matrix3` 构造并归一化，不重复 Shepperd 实现。
         *        内部只用常量表达式原语，可在编译期求值。
         */
        static constexpr bool try_from_axes(const BasicPosition<T>& origin,
                                            const Vector<T, 3>& x_axis,
                                            const Vector<T, 3>& y_axis,
                                            const Vector<T, 3>& z_axis,
                                            BasicCoordinate& out) noexcept;

        /**
         *  @brief 由 forward / up 两个方向构造标架：局部 +Z 对准 `forward`，局部 +Y 取 `up` 的正交化结果
         *  @param origin  标架原点
         *  @param forward 期望的局部 +Z 方向；内部单位化
         *  @param up      期望的局部 +Y 方向；只需方向合法（长度平方为正），内部对 `forward` 做 Gram–Schmidt
         *  @param out     成功时写入；**失败时不修改**。用出参是为了让调用方复用已有对象、
         *                 避免返回“可能没有值”的包装类型
         *  @return 下列任一情况返回 `false` 且不修改 `out`：`forward` 或 `up` 为零向量 / 含 NaN
         *          （长度平方不为正）、输入含 `±inf`（单位化后得到非有限值）、或两者夹角过小
         *          （叉积退化，含平行与反平行）；其余情况写入并返回 `true`
         *  @note 没有绝对模长阈值：判据是**单位化后**两方向的叉积长度平方，只取决于夹角，因此
         *        `1e-7` 与 `1e7` 这类模长差异不影响结论。但长度平方本身就是 `T` 标量：模长小到
         *        长度平方下溢为 0 的输入会被当作零向量而返回 `false`。
         *  @note 成功时写入的朝向是单位四元数，因此任何输入下都不会把非有限朝向写进标架。
         *  @note 构造的是右手基：局部 +X = `up × forward`，局部 +Y = `forward × X`。
         *        `forward` 保持精确，`up` 被正交化（Gram–Schmidt），因此传入的 `up`
         *        不需要与 `forward` 垂直。
         *  @note 内部只用常量表达式原语，可在编译期求值。
         */
        static constexpr bool try_from_forward_up(const BasicPosition<T>& origin, const Vector<T, 3>& forward, const Vector<T, 3>& up, BasicCoordinate& out) noexcept;

        /**
         *  @brief z 镜像手性翻转：关于 parent 空间 `z = 0` 平面镜像
         *  @return 位置 `z` 取反、朝向四元数 `(x, y, z, w)` 变为 `(-x, -y, z, w)` 的标架
         *  @note 等价于 `M · R · M`，`M = diag(1, 1, -1)`；镜像后的局部基是左手系，
         *        本类型仍按右手系四元数表示该镜像朝向（即“右手系的镜像表示”约定），
         *        不另立手性字段。朝向四元数保持单位长度，因此不重复归一化。
         */
        ID_FORCEINLINE constexpr BasicCoordinate mirrored() const noexcept
        {
            const Quaternion<T> mirrored_orientation{ -m_orientation.x(), -m_orientation.y(), m_orientation.z(), m_orientation.w() };
            const BasicPosition<T> mirrored_origin{ m_origin.x(), m_origin.y(), -m_origin.z() };
            return BasicCoordinate{ DirectInitTag{}, mirrored_origin, mirrored_orientation };
        }

    public:
        ID_FORCEINLINE constexpr const BasicPosition<T>& origin() const noexcept { return m_origin; }
        ID_FORCEINLINE constexpr const Quaternion<T>& orientation() const noexcept { return m_orientation; }

        ID_FORCEINLINE constexpr void set_origin(const BasicPosition<T>& origin) noexcept { m_origin = origin; }

        // 就地归一：调用方可以传入任意四元数，不变量由这里恢复
        ID_FORCEINLINE constexpr void set_orientation(const Quaternion<T>& orientation) noexcept { m_orientation = orientation.normalized(); }

    public:
        // local 点 -> parent 点：origin + R·p
        ID_FORCEINLINE constexpr BasicPosition<T> to_parent(const BasicPosition<T>& local_point) const noexcept
        {
            return m_origin + m_orientation.rotate(local_point.underlying());
        }

        // local 方向 -> parent 方向：R·v；刚体变换下局部法线与局部方向同式
        ID_FORCEINLINE constexpr Vector<T, 3> to_parent(const Vector<T, 3>& local_direction) const noexcept
        {
            return m_orientation.rotate(local_direction);
        }

        // parent 点 -> local 点：Rᵀ·(p − origin)
        ID_FORCEINLINE constexpr BasicPosition<T> to_local(const BasicPosition<T>& parent_point) const noexcept
        {
            return BasicPosition<T>{ m_orientation.conjugate().rotate(parent_point - m_origin) };
        }

        // parent 方向 -> local 方向：Rᵀ·v；刚体变换下局部法线与局部方向同式
        ID_FORCEINLINE constexpr Vector<T, 3> to_local(const Vector<T, 3>& parent_direction) const noexcept
        {
            return m_orientation.conjugate().rotate(parent_direction);
        }

        // 逆标架：{ −Rᵀ·origin, conjugate(R) }。朝向部分只取共轭（恒为单位四元数），
        // 因此这里精确、不会失败
        ID_FORCEINLINE constexpr BasicCoordinate inverted() const noexcept
        {
            const Quaternion<T> inverted_orientation = m_orientation.conjugate();
            return BasicCoordinate{ DirectInitTag{}, BasicPosition<T>{ -inverted_orientation.rotate(m_origin.underlying()) }, inverted_orientation };
        }

        // other⁻¹ ∘ this，即“把本标架表达在 other 的局部空间里”
        ID_FORCEINLINE constexpr BasicCoordinate relative_to(const BasicCoordinate& other) const noexcept
        {
            return compose(other.inverted(), *this);
        }

        // 齐次矩阵：左上 3x3 = 旋转，第 4 列 = origin，末行 (0,0,0,1)
        constexpr Matrix<T, 4, 4> to_matrix4() const noexcept;

    private:
        // 内部标签：这两个自由函数与 inverted()/mirrored()/try_* 传入的四元数已经单位化，
        // 跳过归一化省一次开方。归一化仍由公开构造函数与 set_orientation 这两个入口负责，不变量不变。
        struct DirectInitTag { };

        ID_FORCEINLINE constexpr BasicCoordinate(DirectInitTag, const BasicPosition<T>& origin, const Quaternion<T>& orientation) noexcept
            : m_orientation{ orientation }, m_origin{ origin } { }

        template <typename ScalarType> requires IsDecimal<ScalarType>
        friend ID_FORCEINLINE constexpr BasicCoordinate<ScalarType> compose(const BasicCoordinate<ScalarType>& lhs, const BasicCoordinate<ScalarType>& rhs) noexcept;

        template <typename ScalarType> requires IsDecimal<ScalarType>
        friend ID_FORCEINLINE constexpr BasicCoordinate<ScalarType> lerp(const BasicCoordinate<ScalarType>& from, const BasicCoordinate<ScalarType>& to, ScalarType t) noexcept;

    private:
        Quaternion<T>       m_orientation{};
        BasicPosition<T>    m_origin{};
    };

    using Coordinate  = BasicCoordinate<float>;
    using Coordinated = BasicCoordinate<double>;

    // 组合：先 rhs 后 lhs，与 Quat::operator* / Matrix::operator* 同序
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicCoordinate<T> compose(const BasicCoordinate<T>& lhs, const BasicCoordinate<T>& rhs) noexcept;

    // 插值：原点线性插值 + 朝向 nlerp。nlerp 的输出已在单位长度上，因此这里不再二次归一化
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicCoordinate<T> lerp(const BasicCoordinate<T>& from, const BasicCoordinate<T>& to, T t) noexcept;
} // namespace ID::Math::Geometry3D

// `constexpr` 成员与两个自由函数的定义放在 Detail/Coordinate3DImpl.hpp 中，在此包含以保证
// Coordinate.hpp 自包含。该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/Coordinate3DImpl.hpp"
