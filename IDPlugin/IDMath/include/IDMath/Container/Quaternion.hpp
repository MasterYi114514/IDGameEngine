#pragma once

#include "IDMathCore.hpp"
#include "IDMath/Container/Matrix.hpp"
#include "IDMath/Container/Vector.hpp"

#include <cstddef>
#include <type_traits>

namespace ID::Math
{
    /**
     *  @brief 轴角表示：单位轴 + 弧度角
     *
     *  纯数据载体（无成员函数、可平凡复制）；`Quaternion::to_axis_angle` 是唯一的生产者。
     */
    template <typename T>
    requires IsDecimal<T>
    struct AxisAngle
    {
        Vector<T, 3>    axis    = {};       // 单位轴；零旋转（单位四元数）取 (0, 0, 1)
        T               angle   = T{ 0 };   // 转角，弧度，取值 [0, π]
    };

    static_assert(std::is_trivially_copyable_v<AxisAngle<float>> && std::is_trivially_copyable_v<AxisAngle<double>>,
                  "AxisAngle 必须可平凡复制，否则不能整块搬运");
    static_assert(std::is_standard_layout_v<AxisAngle<float>> && std::is_standard_layout_v<AxisAngle<double>>,
                  "AxisAngle 必须标准布局");
    static_assert(sizeof(AxisAngle<float>) == sizeof(Vector<float, 3>) + sizeof(float)
               && sizeof(AxisAngle<double>) == sizeof(Vector<double, 3>) + sizeof(double),
                  "AxisAngle 必须恰好是轴与角两个字段、无填充");

    /**
     *  @brief 欧拉角（弧度，绕局部 X / Y / Z 的转角）
     *
     *  顺序与 `Quaternion::from_euler_xyz` 一致：`R = Rz(z) * Ry(y) * Rx(x)`
     *  （`x` 是 roll、`y` 是 pitch、`z` 是 yaw）。纯数据载体，可平凡复制。
     */
    template <typename T>
    requires IsDecimal<T>
    struct EulerAngles
    {
        T   x   = T{ 0 };   // 绕 X 轴转角（roll），弧度
        T   y   = T{ 0 };   // 绕 Y 轴转角（pitch），弧度，取值 [-π/2, π/2]
        T   z   = T{ 0 };   // 绕 Z 轴转角（yaw），弧度
    };

    static_assert(std::is_trivially_copyable_v<EulerAngles<float>> && std::is_trivially_copyable_v<EulerAngles<double>>,
                  "EulerAngles 必须可平凡复制");
    static_assert(std::is_standard_layout_v<EulerAngles<float>> && std::is_standard_layout_v<EulerAngles<double>>,
                  "EulerAngles 必须标准布局");
    static_assert(sizeof(EulerAngles<float>) == 3 * sizeof(float) && sizeof(EulerAngles<double>) == 3 * sizeof(double),
                  "EulerAngles 必须恰好是三个标量字段、无填充");

    template <typename T>
    requires IsDecimal<T>
    struct TwistSwing;

    /**
     *  单位四元数，内部按 (x, y, z, w) 顺序存放，w 是实部。
     *
     *  约定：
     *  - 作用方向与 `Matrix` 一致：`q.rotate(v)` 等价于 `q.to_matrix3() * v`，是
     *    对**列向量**做旋转；`q1 * q2` 表示“先 q2 后 q1”，与矩阵乘法同序；
     *  - 默认构造是单位四元数（w = 1），不是零；
     *  - 这一族类型不校验长度：`from_axis_angle` 会自己单位化轴，
     *    `rotate` / `to_matrix3` / `to_matrix4` / `to_axis_angle` / `to_euler_xyz` 假定四元数已单位化
     *    （`normalized()` 或零安全入口 `try_normalize()` / `try_normalized()`）。
     *    未单位化的四元数会产生缩放或角度错误，不是本类型的契约；
     *  - 布局与 `Vector<T,4>` 相同的 4 个标量，可整体上传、可直接 memcpy。
     *
     *  失败语义（零与非有限输入，全部不抛异常、不分配）：
     *  - `normalized()` / `normalize()` 对零四元数产生 NaN 分量；
     *  - `inverted()` 对零四元数产生 NaN 分量；
     *  - `from_axis_angle` 对零轴产生 NaN 分量；
     *  - `from_matrix3` / `from_matrix4` / `from_to` 对非有限输入返回 NaN 四元数，
     *    `from_to` 的零方向同样返回 NaN 四元数；
     *  - `to_axis_angle` / `to_euler_xyz` / `log` 对零四元数或非有限输入返回 NaN 结果，
     *    `twist_swing` 对零轴、非有限轴、非有限四元数或零四元数返回 NaN 分量；其投影退化判据为
     *    `w² + (虚部·axis)² <= kZeroToleranceSquared`：`w == 0` 时回退 `twist = identity()`、
     *    `swing = q`，`w != 0` 但投影落容差带内时返回 NaN 分量；
     *    `angle_between` 对零四元数返回 NaN；
     *  - 需要判定失败请用 `try_normalize` / `try_normalized` / `try_inverted` /
     *    `try_from_axis_angle`：它们返回 `bool` 且失败时不修改输出对象。
     *
     *  编译期能力：不涉及三角函数的接口（`identity` / `conjugate` / `inverted` /
     *  `operator*` / `rotate` / `to_matrix3` / `to_matrix4` / `nlerp` / `from_matrix3` /
     *  `from_matrix4` / `from_to` / `twist_swing` / `try_normalize` / `try_normalized` /
     *  `try_inverted` / `operator[]` / `operator==`）都是 constexpr；
     *  `from_axis_angle` / `try_from_axis_angle` / `from_euler_xyz` / `slerp` / `angle_between` /
     *  `to_axis_angle` / `to_euler_xyz` / `exp` / `log` 依赖 `sin`/`cos`/`acos`/`atan2`/`exp`，
     *  在 C++20 里不是常量表达式，因此只在运行期可用。
     *
     *  实现放在哪里：
     *  - 本头只留声明与一行式访问器；`constexpr` 成员的定义在
     *    `IDMath/Detail/QuaternionImpl.hpp`（模板定义必须在头里，但不必留在公开头）；
     *  - 上面那批运行期函数本来就进不了常量表达式，定义在 `src/Container/Quaternion.cpp`，
     *    头里只有声明，消费者需要链接 IDMath。该文件为 `float` / `double` 显式实例化
     *    （`IsDecimal` 已把 `T` 限定为这两者），因此包含本头的翻译单元不必各自
     *    实例化一份三角函数代码。
     */
    template <typename T = float>
    requires IsDecimal<T>
    class ID_MATH_API alignas(kVectorAlignment<T, 4>) Quaternion
    {
    public:
        using ValueType  = T;
        using VectorType = Vector<T, 3>;
        using Matrix3    = Matrix<T, 3, 3>;
        using Matrix4    = Matrix<T, 4, 4>;

        static constexpr std::size_t kAlignment = kVectorAlignment<T, 4>;

        // 零判定阈值（长度平方）：沿用 Vector 的取值（float 1e-12f / double 1e-24），不另立新阈值
        static constexpr T kZeroToleranceSquared = Vector<T, 4>::kZeroToleranceSquared;

    public:
        // 单位四元数
        constexpr Quaternion() noexcept : m_data{ T{ 0 }, T{ 0 }, T{ 0 }, T{ 1 } } { }

        constexpr Quaternion(T x, T y, T z, T w) noexcept : m_data{ x, y, z, w } { }

        // 由实部 / 虚部构造，便于和 Vector 互操作
        constexpr Quaternion(const VectorType& imaginary, T real) noexcept
            : m_data{ imaginary[0], imaginary[1], imaginary[2], real } { }

        constexpr explicit Quaternion(UninitializedTag) noexcept { }

    public:
        ID_FORCEINLINE constexpr T x() const noexcept { return m_data[0]; }
        ID_FORCEINLINE constexpr T y() const noexcept { return m_data[1]; }
        ID_FORCEINLINE constexpr T z() const noexcept { return m_data[2]; }
        ID_FORCEINLINE constexpr T w() const noexcept { return m_data[3]; }

        ID_FORCEINLINE constexpr T& x() noexcept { return m_data[0]; }
        ID_FORCEINLINE constexpr T& y() noexcept { return m_data[1]; }
        ID_FORCEINLINE constexpr T& z() noexcept { return m_data[2]; }
        ID_FORCEINLINE constexpr T& w() noexcept { return m_data[3]; }

        // 下标访问：顺序与 data() 的存储一致（x = 0、y = 1、z = 2、w = 3）
        ID_FORCEINLINE constexpr const T& operator[](std::size_t index) const noexcept { return m_data[index]; }
        ID_FORCEINLINE constexpr T&       operator[](std::size_t index) noexcept { return m_data[index]; }

        // 虚部 (x, y, z)
        ID_FORCEINLINE constexpr VectorType imaginary() const noexcept { return VectorType{ m_data[0], m_data[1], m_data[2] }; }

        ID_FORCEINLINE constexpr const T* data() const noexcept { return m_data; }
        ID_FORCEINLINE constexpr T* data() noexcept { return m_data; }

    public:
        static constexpr Quaternion identity() noexcept { return Quaternion{}; }

        /**
         *  @brief 由 3x3 旋转矩阵构造四元数
         *  @param matrix 旋转矩阵（列为旋转后的三个基向量，与 `to_matrix3` 互逆）
         *  @return 单位四元数；输入含 NaN / ±inf 时返回 NaN 四元数
         *  @note Shepperd 分支：按矩阵对角和与三个对角元取数值最稳定的分支再开方，
         *        避免“迹接近 0 时精度崩塌”；输入不是严格正交矩阵时结果按最近旋转处理
         *        （分支后做一次单位化）；零矩阵等退化输入不保证有意义但不会除零
         */
        static constexpr Quaternion from_matrix3(const Matrix3& matrix) noexcept;

        /**
         *  @brief 由 4x4 齐次矩阵的旋转部分构造四元数
         *  @param matrix 齐次变换矩阵（与 `to_matrix4` 互逆）
         *  @return 单位四元数；左上 3x3 含 NaN / ±inf 时返回 NaN 四元数
         *  @note 只读取左上 3x3 的旋转部分，平移列与末行不参与；语义与 `from_matrix3` 一致
         */
        static constexpr Quaternion from_matrix4(const Matrix4& matrix) noexcept;

        // 轴角：axis 不必单位化；radians 用弧度（依赖 sin/cos，定义在 src）；零轴产生 NaN 分量
        static Quaternion from_axis_angle(const VectorType& axis, T radians) noexcept;

        /**
         *  @brief 零安全的轴角构造（写入调用方提供的对象）
         *  @param axis 旋转轴；不必单位化，内部单位化
         *  @param radians 转角，弧度
         *  @param out 成功时写入四元数；**失败时不修改**（调用方复用已有对象，热路径避免可选类型构造）
         *  @return 轴长度平方大于 `kZeroToleranceSquared` 且轴与角度均有限时返回 `true`；
         *          零轴、非有限轴或非有限角度返回 `false`
         *  @note 失败语义与 `from_axis_angle` 的“零轴产生 NaN 分量”对应，只是把失败显式化
         */
        static bool try_from_axis_angle(const VectorType& axis, T radians, Quaternion& out) noexcept;

        // 欧拉角：等价于 Rz * Ry * Rx，即先把向量绕 X 转、再绕 Y、最后绕 Z（定义在 src）
        static Quaternion from_euler_xyz(T x_radians, T y_radians, T z_radians) noexcept;

        /**
         *  @brief 把 `from_direction` 转到 `to_direction` 的最短旋转四元数
         *  @param from_direction 起始方向；不必单位化
         *  @param to_direction 目标方向；不必单位化
         *  @return 单位四元数 `q` 使 `q.rotate(from_direction)` 与 `to_direction` 同向；
         *          零向量或非有限输入返回 NaN 四元数
         *  @note 同向（`dot == 1`）返回单位四元数；反向（`dot == -1`）时轴不确定，约定取与
         *        `from_direction` 最不对齐的坐标轴 `e`（`|from[i]|` 最小的轴，相同时取编号最小者）
         *        并令轴为 `normalize(from × e)`、角度 180°（轴唯一确定，同输入必得同结果）
         *  @note 量级前提：两方向的最大分量需使 `length_squared()` 不溢出（不超过 `sqrt(max(T))` 量级）；
         *        超出时 `try_normalized` 失败，按零方向返回 NaN 四元数
         */
        static constexpr Quaternion from_to(const VectorType& from_direction, const VectorType& to_direction) noexcept;

        /**
         *  @brief 两个旋转之间的夹角
         *  @param q1 第一个四元数
         *  @param q2 第二个四元数
         *  @return `[0, π]` 弧度，按 `|dot(q1, q2)|` 取最短路径（`q` 与 `-q` 表示同一旋转，夹角为 0）；
         *          任一为零四元数时返回 NaN
         *  @note 不要求参数已单位化（内部按两者模长归一化）；依赖 `acos`，定义在 src
         */
        static T angle_between(const Quaternion& q1, const Quaternion& q2) noexcept;

    public:
        /**
         *  @brief 与另一四元数逐分量精确相等（`==`）
         *  @return 四个分量逐位相等返回 `true`；任一分量是 NaN 时返回 `false`
         *  @note `q` 与 `-q` 表示同一旋转但并不相等
         */
        ID_FORCEINLINE constexpr bool operator==(const Quaternion& other) const noexcept;

        ID_FORCEINLINE constexpr bool operator!=(const Quaternion& other) const noexcept;

        ID_FORCEINLINE constexpr T dot(const Quaternion& other) const noexcept;

        ID_FORCEINLINE constexpr T length_squared() const noexcept;
        ID_FORCEINLINE constexpr T length() const noexcept;

        // 单位化；零四元数产生 NaN 分量（需要判定请用 try_normalize / try_normalized）
        constexpr Quaternion  normalized() const noexcept;
        constexpr Quaternion& normalize() noexcept;

        // 单位化的安全版本：长度平方不大于 kZeroToleranceSquared 或非有限（极大分量溢出为 inf）
        // 时不改动 *this 并返回 false（NaN 同样走失败通道）
        constexpr bool try_normalize() noexcept;

        /**
         *  @brief 零安全的单位化（写入调用方提供的对象）
         *  @param out 成功时写入单位四元数；**失败时不修改**（调用方复用已有对象，热路径避免可选类型构造）
         *  @return 长度平方大于 `kZeroToleranceSquared` 且有限时返回 `true`；
         *          零四元数、次正规下溢、长度平方非有限（极大分量溢出为 inf）与 NaN 返回 `false`
         *  @note 量级前提：最大分量需使 `length_squared()` 不溢出（不超过 `sqrt(max(T))` 量级），
         *        超出时按失败返回而不是写出零四元数
         */
        constexpr bool try_normalized(Quaternion& out) const noexcept;

        // 共轭：(x, y, z, w) -> (-x, -y, -z, w)
        constexpr Quaternion conjugate() const noexcept;

        // 逆：共轭除以模长的平方；单位四元数下等价于共轭；零四元数产生 NaN 分量
        constexpr Quaternion inverted() const noexcept;

        /**
         *  @brief 零安全的求逆（写入调用方提供的对象）
         *  @param out 成功时写入逆四元数；**失败时不修改**（调用方复用已有对象，热路径避免可选类型构造）
         *  @return 长度平方大于 `kZeroToleranceSquared` 时返回 `true`；零四元数、次正规下溢与 NaN 返回 `false`
         */
        constexpr bool try_inverted(Quaternion& out) const noexcept;

        // Hamilton 积：q1 * q2 表示“先 q2 后 q1”
        ID_FORCEINLINE constexpr Quaternion operator*(const Quaternion& other) const noexcept;
        constexpr Quaternion& operator*=(const Quaternion& other) noexcept;

        constexpr Quaternion operator+(const Quaternion& other) const noexcept;
        constexpr Quaternion operator-(const Quaternion& other) const noexcept;
        constexpr Quaternion operator-() const noexcept;

        constexpr Quaternion  operator*(T scalar) const noexcept;
        constexpr Quaternion& operator*=(T scalar) noexcept;

    public:
        /**
         *  @brief 旋转向量
         *  @param v 待旋转向量
         *  @return `v + 2w(u × v) + 2u × (u × v)`（`u` 为虚部），与 `to_matrix3() * v` 代数等价
         *  @note 假定四元数已单位化；未单位化时结果与 `to_matrix3() * v` 仍一致，但不是纯旋转
         */
        ID_FORCEINLINE constexpr VectorType rotate(const VectorType& v) const noexcept;

        // 3x3 旋转矩阵（与 rotate 等价）
        ID_FORCEINLINE constexpr Matrix3 to_matrix3() const noexcept;

        // 4x4 旋转矩阵（平移分量留空，与 to_matrix3 的左上 3x3 一致）
        constexpr Matrix4 to_matrix4() const noexcept;

    public:
        /**
         *  @brief 提取轴角表示
         *  @return 单位轴与弧度角（`angle` ∈ `[0, π]`）
         *  @note 约定：
         *        - 零旋转（虚部为 0、实部为正）轴取 `(0, 0, 1)`、角为 0；
         *        - 实部为负时先取等价表示 `-q`，因此角度总在 `[0, π]`（`-q` 与 `q` 表示同一旋转）；
         *        - 极小非零虚部：轴直接由虚部单位化得到（下标为 0 时按零旋转约定）；
         *        - 零四元数与非有限输入：轴与角均为 NaN；
         *        - 不要求已单位化（用 `atan2(|虚部|, 实部)` 形式，与模长无关）。
         */
        AxisAngle<T> to_axis_angle() const noexcept;

        /**
         *  @brief 提取欧拉角，与 `from_euler_xyz` 互逆
         *  @return 欧拉角 POD（`x` = roll、`y` = pitch、`z` = yaw，弧度）
         *  @note 顺序 `R = Rz(z) * Ry(y) * Rx(x)`，与 `from_euler_xyz` 一致；
         *        万向锁（`|sin(y)| >= 1 - 16 * epsilon(T)`）时约定 `z = 0`、`y = ±π/2`，
         *        `x` 由剩余分量合成：`sin(y) = +1` 时 `x = atan2(R01, R02)`，
         *        `sin(y) = -1` 时 `x = atan2(-R01, -R02)`；
         *        常规分支：`y = asin(clamp(2(wy - xz), -1, 1))`、`x = atan2(R21, R22)`、`z = atan2(R10, R00)`；
         *        零四元数与非有限输入：三个角均为 NaN；假定已单位化（与 `to_matrix3` 一致）。
         */
        EulerAngles<T> to_euler_xyz() const noexcept;

        /**
         *  @brief 四元数指数
         *  @return `e^w * (cos|v| + (v / |v|) sin|v|)`；虚部为 0 时返回 `(0, 0, 0, e^w)`
         *  @note 主要用途是纯虚四元数（`w = 0`，即旋转向量 `v`）：结果为绕 `v / |v|`
         *        旋转 `2|v|` 弧度的单位四元数，零旋转（零四元数输入）得到单位四元数；
         *        一般四元数输入的结果模长不为 1；非有限输入返回 NaN 四元数。
         *        定义在 src（依赖 `sin`/`cos`/`exp`）。
         */
        Quaternion exp() const noexcept;

        /**
         *  @brief 四元数对数（主分支）
         *  @return `(v / |v|) * θ`（实部为 0），`θ = atan2(|v|, w)` ∈ `[0, π]`
         *  @note 约定：
         *        - 单位四元数的主分支对数，与 `exp()` 在纯虚输入上互逆；
         *        - 虚部为 0 且实部为正（零旋转）返回零四元数；
         *        - 虚部为 0 且实部为负（180° 旋转，轴不确定）约定轴取 `(1, 0, 0)`，返回 `(π, 0, 0, 0)`；
         *        - 零四元数与非有限输入返回 NaN 四元数；
         *        - 不要求已单位化（`atan2` 与模长无关）。定义在 src（依赖 `atan2`）。
         */
        Quaternion log() const noexcept;

        /**
         *  @brief 把旋转分解为绕 `axis` 的扭转与剩余的摆动：`q = swing * twist`
         *  @param axis 扭转轴；不必单位化（内部单位化）
         *  @return `twist`（绕 `axis` 的单位四元数）与 `swing`（单位四元数），先施加 `twist` 再施加 `swing`
         *  @note 零轴、非有限轴、非有限四元数或零四元数时 `twist` 与 `swing` 的分量都是 NaN；
         *        投影退化判据为投影 `(虚部·axis) * axis + w` 的长度平方 `w² + (虚部·axis)² <= kZeroToleranceSquared`
         *        （不是严格的 `w == 0` 且虚部垂直）；落到容差带时按 `w` 分流：`w == 0`（数学奇异点：
         *        180° 旋转且绕该轴没有扭转分量，含虚部近垂直于 `axis` 而投影落容差带内的情形）
         *        约定可观察回退 `twist = identity()`、`swing = q`（不返回 NaN）；`w != 0` 但投影落容差带内时
         *        返回 NaN 分量
         */
        constexpr TwistSwing<T> twist_swing(const VectorType& axis) const noexcept;

    public:
        // 归一化插值：便宜、无三角函数，t 较小时与 slerp 几乎一致
        static constexpr Quaternion nlerp(const Quaternion& from, const Quaternion& to, T t) noexcept;

        // 球面插值：沿最短路径；t == 0 / t == 1 精确返回 from / 最短路径目标；
        // 两端重合时自动退化为 nlerp（依赖 acos/sin，定义在 src）
        static Quaternion slerp(const Quaternion& from, const Quaternion& to, T t) noexcept;

    private:
        T m_data[4];
    };

    /**
     *  @brief twist-swing 分解结果：`q = swing * twist`
     *
     *  纯数据载体（无成员函数、可平凡复制）；`Quaternion::twist_swing` 是唯一的生产者。
     */
    template <typename T>
    requires IsDecimal<T>
    struct TwistSwing
    {
        Quaternion<T>   twist   = {};   // 绕给定轴的扭转分量（单位四元数）
        Quaternion<T>   swing   = {};   // 剩余的摆动分量（单位四元数）
    };

    static_assert(std::is_trivially_copyable_v<TwistSwing<float>> && std::is_trivially_copyable_v<TwistSwing<double>>,
                  "TwistSwing 必须可平凡复制");
    static_assert(std::is_standard_layout_v<TwistSwing<float>> && std::is_standard_layout_v<TwistSwing<double>>,
                  "TwistSwing 必须标准布局");
    static_assert(sizeof(TwistSwing<float>) == 2 * sizeof(Quaternion<float>)
               && sizeof(TwistSwing<double>) == 2 * sizeof(Quaternion<double>),
                  "TwistSwing 必须恰好是两个四元数、无填充");

    using Quat  = Quaternion<float>;
    using Quatd = Quaternion<double>;
} // namespace ID::Math

// 成员函数的模板定义放在 Detail/QuaternionImpl.hpp 中，在此包含以保证 Quaternion.hpp 自包含。
// 该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/QuaternionImpl.hpp"
