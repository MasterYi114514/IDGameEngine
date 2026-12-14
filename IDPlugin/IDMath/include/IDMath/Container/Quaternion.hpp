#pragma once

#include "IDMathCore.hpp"
#include "IDMath/Container/Matrix.hpp"
#include "IDMath/Container/Vector.hpp"

#include <cstddef>

namespace ID::Math
{
    /**
     *  单位四元数，内部按 (x, y, z, w) 顺序存放，w 是实部。
     *
     *  约定：
     *  - 作用方向与 `Matrix` 一致：`q.rotate(v)` 等价于 `q.to_matrix3() * v`，是
     *    对**列向量**做旋转；`q1 * q2` 表示“先 q2 后 q1”，与矩阵乘法同序；
     *  - 默认构造是单位四元数（w = 1），不是零；
     *  - 这一族类型不校验长度：`from_axis_angle` 会自己单位化轴，
     *    `rotate` / `to_matrix3` 假定四元数已单位化（`normalized()`）。
     *    未单位化的四元数会产生缩放，不是本类型的契约；
     *  - 布局与 `Vector<T,4>` 相同的 4 个标量，可整体上传、可直接 memcpy。
     *
     *  编译期能力：不涉及三角函数的接口（`identity` / `conjugate` / `inverted` /
     *  `operator*` / `rotate` / `to_matrix3` / `to_matrix4`）都是 constexpr；
     *  `from_axis_angle` / `from_euler_xyz` / `slerp` 依赖 `sin`/`cos`/`acos`，
     *  在 C++20 里不是常量表达式，因此只在运行期可用。
     *
     *  实现放在哪里：
     *  - 本头只留声明与一行式访问器；`constexpr` 成员的定义在
     *    `IDMath/Detail/QuaternionImpl.hpp`（模板定义必须在头里，但不必留在公开头）；
     *  - 上面三个运行期函数本来就进不了常量表达式，定义在 `src/Container/Quaternion.cpp`，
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

        // 虚部 (x, y, z)
        ID_FORCEINLINE constexpr VectorType imaginary() const noexcept { return VectorType{ m_data[0], m_data[1], m_data[2] }; }

        ID_FORCEINLINE constexpr const T* data() const noexcept { return m_data; }
        ID_FORCEINLINE constexpr T* data() noexcept { return m_data; }

    public:
        static constexpr Quaternion identity() noexcept { return Quaternion{}; }

        // 轴角：axis 不必单位化；radians 用弧度（依赖 sin/cos，定义在 src）
        static Quaternion from_axis_angle(const VectorType& axis, T radians) noexcept;

        // 欧拉角：等价于 Rz * Ry * Rx，即先把向量绕 X 转、再绕 Y、最后绕 Z
        static Quaternion from_euler_xyz(T x_radians, T y_radians, T z_radians) noexcept;

    public:
        ID_FORCEINLINE constexpr T dot(const Quaternion& other) const noexcept;

        ID_FORCEINLINE constexpr T length_squared() const noexcept;
        ID_FORCEINLINE constexpr T length() const noexcept;

        constexpr Quaternion  normalized() const noexcept;
        constexpr Quaternion& normalize() noexcept;

        // 共轭：(x, y, z, w) -> (-x, -y, -z, w)
        constexpr Quaternion conjugate() const noexcept;

        // 逆：共轭除以模长的平方；单位四元数下等价于共轭
        constexpr Quaternion inverted() const noexcept;

        // Hamilton 积：q1 * q2 表示“先 q2 后 q1”
        ID_FORCEINLINE constexpr Quaternion operator*(const Quaternion& other) const noexcept;
        constexpr Quaternion& operator*=(const Quaternion& other) noexcept;

        constexpr Quaternion operator+(const Quaternion& other) const noexcept;
        constexpr Quaternion operator-(const Quaternion& other) const noexcept;
        constexpr Quaternion operator-() const noexcept;

        constexpr Quaternion  operator*(T scalar) const noexcept;
        constexpr Quaternion& operator*=(T scalar) noexcept;

    public:
        // 旋转向量：v' = v + 2w(u × v) + 2u × (u × v)，u 为虚部
        ID_FORCEINLINE constexpr VectorType rotate(const VectorType& v) const noexcept;

        // 3x3 旋转矩阵（与 rotate 等价）
        ID_FORCEINLINE constexpr Matrix3 to_matrix3() const noexcept;

        // 4x4 旋转矩阵（平移分量留空，与 to_matrix3 的左上 3x3 一致）
        constexpr Matrix4 to_matrix4() const noexcept;

    public:
        // 归一化插值：便宜、无三角函数，t 较小时与 slerp 几乎一致
        static constexpr Quaternion nlerp(const Quaternion& from, const Quaternion& to, T t) noexcept;

        // 球面插值：沿最短路径；两端重合时自动退化为 nlerp（依赖 acos/sin，定义在 src）
        static Quaternion slerp(const Quaternion& from, const Quaternion& to, T t) noexcept;

    private:
        T m_data[4];
    };

    using Quat  = Quaternion<float>;
    using Quatd = Quaternion<double>;
} // namespace ID::Math

// 成员函数的模板定义放在 Detail/QuaternionImpl.hpp 中，在此包含以保证 Quaternion.hpp 自包含。
// 该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/QuaternionImpl.hpp"
