#pragma once

#include <concepts>
#include <type_traits>
#include <utility>

#include "IDMathCore.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Container/ContainerWrapper.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

namespace ID::Math::Geometry2D
{
    /**
     *  二维位置：`Vector<T, 2>` 的具名视图。
     *
     *  `T` 只能是 `float` 或 `double`（`IsDecimal`）；别名 `Position` 是 `float` 版本
     *  （源兼容的默认精度），`Positiond` 是 `double` 版本。
     *
     *  约定：
     *  - 位置是仿射空间里的“点”，不是“位移”：位置 + 位移 = 位置，位置 - 位置 = 位移；
     *    “位置 + 位置”没有定义，本类型用 = delete 明确拒绝，而不是让它静默退化成向量加法，
     *    也不是在重载解析阶段报一个看不懂的歧义错误；
     *  - 本类型不承载坐标系信息：不区分世界/局部/屏幕空间，不区分 y 轴朝上还是朝下，
     *    也不区分单位（像素、米、度）。这些约定需要时由独立的类型表达，
     *    不要把坐标系信息藏在同一个类型里；
     *  - 数值范围不做校验：位置的每个分量都可以是任意实数，包括负值；
     *  - 不做整数/浮点量化：像素格点位置用独立类型（`PixelPosition` 之类），不要靠取整约定混用；
     *  - 所有可调用入口都是 `ID_FORCEINLINE constexpr noexcept`：既能在运行期按值调用，
     *    也能在编译期求值，且不引入函数调用开销；
     *  - 标量形参（`operator*`、`operator/`、`lerp`）置于**非推导上下文**
     *    （`std::type_identity_t<T>`）：`T` 只从位置实参推导，标量实参按 `T` 隐式转换，
     *    因此 `p * 2`、`2 * p`、`p / 2`、`lerp(p, q, 0.5)` 这类字面量实参与既有
     *    非模板用法保持源兼容；成员复合赋值 `p *= 2` / `p /= 2` 由对象类型确定 `T`，同理可用。
     *
     *  内存布局与 `Vector<T, 2>` 完全一致（`float` 版 8 字节、`double` 版 16 字节，
     *  standard layout、trivially copyable），可以直接 memcpy 或上传到顶点/常量缓冲。
     *
     *  与向量的互操作方向是有意不对称的：
     *  - `Vector<T, 2>` → 位置：需要显式构造（防止任意向量被悄悄当成位置）；
     *  - 位置 → `const Vector<T, 2>&`：隐式，因此能直接作为 `const Vector<T, 2>&` 实参传给
     *    需要向量的接口，`data()`/`operator[]` 更是由 ContainerWrapper 直接提供；
     *    `length/dot` 这类成员函数不在此列（隐式转换不会带来成员继承），
     *    需要时先 `static_cast<const Vector<T, 2>&>(position).length()`。
     *
     *  实现放在哪里：本头只留声明与一行式访问器；复合赋值、自由运算符与位置工具函数的定义
     *  在 `IDMath/Detail/Position2DImpl.hpp`。
     */
    template <typename T>
    requires IsDecimal<T>
    struct BasicPosition : ContainerWrapper<Vector<T, 2>>
    {
        using BaseType   = ContainerWrapper<Vector<T, 2>>;
        using VectorType = Vector<T, 2>;

        constexpr BasicPosition() noexcept = default;
        constexpr BasicPosition(const BasicPosition&) noexcept = default;
        constexpr BasicPosition& operator=(const BasicPosition&) noexcept = default;
        constexpr BasicPosition(BasicPosition&&) noexcept = default;
        constexpr BasicPosition& operator=(BasicPosition&&) noexcept = default;

        // 转发构造：把参数交给内层 Vector<T, 2>（显式排除自身，避免劫持拷贝/移动）
        template <typename... Args>
            requires (sizeof...(Args) > 0)
                  && (!(sizeof...(Args) == 1 && (std::same_as<std::remove_cvref_t<Args>, BasicPosition> && ...)))
                  && std::constructible_from<VectorType, Args&&...>
        explicit constexpr BasicPosition(Args&&... args) noexcept(std::is_nothrow_constructible_v<BaseType, Args&&...>)
            : BaseType{ std::forward<Args>(args)... } { }

        // 直接提供引用，不再设置单独的 setter/getter
        ID_FORCEINLINE constexpr T&       x() noexcept       { return (*this)[0]; }
        ID_FORCEINLINE constexpr const T& x() const noexcept { return (*this)[0]; }

        ID_FORCEINLINE constexpr T&       y() noexcept       { return (*this)[1]; }
        ID_FORCEINLINE constexpr const T& y() const noexcept { return (*this)[1]; }

        // 平移：右值是位移（向量），复合赋值后仍然是位置
        ID_FORCEINLINE constexpr BasicPosition& operator+=(const VectorType& displacement) noexcept;

        ID_FORCEINLINE constexpr BasicPosition& operator-=(const VectorType& displacement) noexcept;

        // 以原点为中心缩放，也用于单位换算
        ID_FORCEINLINE constexpr BasicPosition& operator*=(T scalar) noexcept;

        ID_FORCEINLINE constexpr BasicPosition& operator/=(T scalar) noexcept;

        // 没有意义的运算，予以显式删除
        constexpr BasicPosition& operator+=(const BasicPosition&) = delete;
        constexpr BasicPosition& operator-=(const BasicPosition&) = delete;
    };

    using Position  = BasicPosition<float>;
    using Positiond = BasicPosition<double>;

    // 平移：位置 + 位移 = 位置；交换律与内置的向量加法一致
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator+(const BasicPosition<T>& position, const Vector<T, 2>& displacement) noexcept;

    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator+(const Vector<T, 2>& displacement, const BasicPosition<T>& position) noexcept;

    // 反向平移：位置 - 位移 = 位置
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr BasicPosition<T> operator-(const BasicPosition<T>& position, const Vector<T, 2>& displacement) noexcept;

    // 位移：位置 - 位置 = 向量，这是位置之间唯一有定义的二元运算
    template <typename T> requires IsDecimal<T>
    ID_FORCEINLINE constexpr Vector<T, 2> operator-(const BasicPosition<T>& left, const BasicPosition<T>& right) noexcept;

    // 没有定义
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
} // namespace ID::Math::Geometry2D

// 复合赋值、自由运算符与工具函数的定义放在 Detail/Position2DImpl.hpp 中，在此包含以保证
// Position.hpp 自包含。该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/Position2DImpl.hpp"
