#pragma once

#include <concepts>
#include <type_traits>
#include <utility>

#include "IDMathCore.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Container/ContainerWrapper.hpp"
#include "IDMath/Geometry/2D/Position.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

namespace ID::Math::Geometry3D
{
    /**
     *  三维位置：`Vector<T, 3>` 的具名视图，约定与 `Geometry2D::BasicPosition<T>` 相同。
     *
     *  `T` 只能是 `float` 或 `double`（`IsDecimal`）；别名 `Position` 是 `float` 版本
     *  （源兼容的默认精度），`Positiond` 是 `double` 版本。
     *
     *  标量形参（`operator*`、`operator/`、`lerp`）与 `Geometry2D::BasicPosition<T>` 同口径
     *  置于非推导上下文（`std::type_identity_t<T>`）：`p * 2`、`2 * p`、`p / 2`、`lerp(p, q, 0.5)`
     *  这类字面量实参按 `T` 隐式转换，与非模板用法保持源兼容。
     *
     *  没有 Position4：齐次第四分量 w 的意义依赖上下文（裁剪空间坐标、投影权重），
     *  把它塞进同一个类型就得再区分色彩空间那样的东西，需要时用 `Vector<T, 4>` 显式处理。
     *
     *  内存布局与 `Vector<T, 3>` 完全一致（`float` 版 12 字节、`double` 版 24 字节，
     *  standard layout、trivially copyable）。
     *
     *  实现放在哪里：本头只留声明与一行式访问器；复合赋值、自由运算符与位置工具函数的定义
     *  在 `IDMath/Detail/Position3DImpl.hpp`。
     */
    template <typename T>
    requires IsDecimal<T>
    struct BasicPosition : ContainerWrapper<Vector<T, 3>>
    {
        using BaseType   = ContainerWrapper<Vector<T, 3>>;
        using VectorType = Vector<T, 3>;

        constexpr BasicPosition() noexcept = default;
        constexpr BasicPosition(const BasicPosition&) noexcept = default;
        constexpr BasicPosition& operator=(const BasicPosition&) noexcept = default;
        constexpr BasicPosition(BasicPosition&&) noexcept = default;
        constexpr BasicPosition& operator=(BasicPosition&&) noexcept = default;

        // 转发构造：把参数交给内层 Vector<T, 3>（显式排除自身，避免劫持拷贝/移动）
        template <typename... Args>
            requires (sizeof...(Args) > 0)
                  && (!(sizeof...(Args) == 1 && (std::same_as<std::remove_cvref_t<Args>, BasicPosition> && ...)))
                  && std::constructible_from<VectorType, Args&&...>
        explicit constexpr BasicPosition(Args&&... args) noexcept(std::is_nothrow_constructible_v<BaseType, Args&&...>)
            : BaseType{ std::forward<Args>(args)... } { }

        ID_FORCEINLINE constexpr BasicPosition(const ID::Math::Geometry2D::BasicPosition<T>& xy, T z) noexcept
            : BaseType{ VectorType{ xy.x(), xy.y(), z } } { }

        ID_FORCEINLINE constexpr T&       x() noexcept       { return (*this)[0]; }
        ID_FORCEINLINE constexpr const T& x() const noexcept { return (*this)[0]; }

        ID_FORCEINLINE constexpr T&       y() noexcept       { return (*this)[1]; }
        ID_FORCEINLINE constexpr const T& y() const noexcept { return (*this)[1]; }

        ID_FORCEINLINE constexpr T&       z() noexcept       { return (*this)[2]; }
        ID_FORCEINLINE constexpr const T& z() const noexcept { return (*this)[2]; }

        // 投到 z == 0 平面：取 3D 的 (x, y)
        ID_FORCEINLINE constexpr ID::Math::Geometry2D::BasicPosition<T> xy() const noexcept
        {
            return ID::Math::Geometry2D::BasicPosition<T>{ x(), y() };
        }

        // 投到 y == 0 平面：2D 的 (x, y) 对应 3D 的 (x, z)
        ID_FORCEINLINE constexpr ID::Math::Geometry2D::BasicPosition<T> xz() const noexcept
        {
            return ID::Math::Geometry2D::BasicPosition<T>{ x(), z() };
        }

        // 投到 x == 0 平面：2D 的 (x, y) 对应 3D 的 (y, z)
        ID_FORCEINLINE constexpr ID::Math::Geometry2D::BasicPosition<T> yz() const noexcept
        {
            return ID::Math::Geometry2D::BasicPosition<T>{ y(), z() };
        }

        ID_FORCEINLINE constexpr BasicPosition& operator+=(const VectorType& displacement) noexcept;

        ID_FORCEINLINE constexpr BasicPosition& operator-=(const VectorType& displacement) noexcept;

        ID_FORCEINLINE constexpr BasicPosition& operator*=(T scalar) noexcept;

        ID_FORCEINLINE constexpr BasicPosition& operator/=(T scalar) noexcept;

        constexpr BasicPosition& operator+=(const BasicPosition&) = delete;
        constexpr BasicPosition& operator-=(const BasicPosition&) = delete;
    };

    using Position  = BasicPosition<float>;
    using Positiond = BasicPosition<double>;

    // 平移：位置 + 位移 = 位置；交换律与内置的向量加法一致
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator+(const BasicPosition<T>& position, const Vector<T, 3>& displacement) noexcept;

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator+(const Vector<T, 3>& displacement, const BasicPosition<T>& position) noexcept;

    // 反向平移：位置 - 位移 = 位置
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator-(const BasicPosition<T>& position, const Vector<T, 3>& displacement) noexcept;

    // 位移：位置 - 位置 = 向量，这是位置之间唯一有定义的二元运算
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 3> operator-(const BasicPosition<T>& left, const BasicPosition<T>& right) noexcept;

    // 位置 + 位置 没有定义：显式删除，给出清晰诊断
    template <typename T> requires IsDecimal<T>
    BasicPosition<T> operator+(const BasicPosition<T>& left, const BasicPosition<T>& right) = delete;

    // 标量形参置于非推导上下文（见类文档）：字面量实参按 T 隐式转换，不参与 T 的推导
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator*(const BasicPosition<T>& position, std::type_identity_t<T> scalar) noexcept;

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator*(std::type_identity_t<T> scalar, const BasicPosition<T>& position) noexcept;

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator/(const BasicPosition<T>& position, std::type_identity_t<T> scalar) noexcept;

    // 两点间距离的平方：只比大小、不求距离时用它，省一次开方
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T distance_squared(const BasicPosition<T>& left, const BasicPosition<T>& right) noexcept;

    // 两点间距离：经 Vector::length() → Detail::sqrt，可在常量表达式中求值
    //（运行期是一条硬件 sqrt，编译期走 Newton 迭代）
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr T distance(const BasicPosition<T>& left, const BasicPosition<T>& right) noexcept;

    // 分量线性插值；t == 0 取 from，t == 1 取 to，t 超出 [0, 1] 时外插。
    // t 置于非推导上下文，因此 lerp(p, q, 0.5f) 与 lerp(p, q, 0.5)（Position）都按 T 隐式转换
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> lerp(const BasicPosition<T>& from, const BasicPosition<T>& to, std::type_identity_t<T> t) noexcept;
} // namespace ID::Math::Geometry3D

// 复合赋值、自由运算符与工具函数的定义放在 Detail/Position3DImpl.hpp 中，在此包含以保证
// Position.hpp 自包含。该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/Position3DImpl.hpp"
