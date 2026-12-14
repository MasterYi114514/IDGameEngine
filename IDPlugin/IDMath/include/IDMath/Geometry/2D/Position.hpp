#pragma once

#include "IDMathCore.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Container/ContainerWrapper.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

namespace ID::Math::Geometry2D
{
    /**
     *  二维位置：Vec2 的具名视图。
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
     *    也能在编译期求值，且不引入函数调用开销。
     *
     *  内存布局与 Vec2 完全一致（8 字节、standard layout、trivially copyable），
     *  可以直接 memcpy 或上传到顶点/常量缓冲。
     *
     *  与 Vec2 的互操作方向是有意不对称的：
     *  - Vec2 → Position：需要显式构造（防止任意向量被悄悄当成位置）；
     *  - Position → const Vec2&：隐式，因此能直接作为 `const Vec2&` 实参传给需要向量的接口，
     *    `data()`/`operator[]` 更是由 ContainerWrapper 直接提供；`length/dot` 这类成员函数不在此列
     *    （隐式转换不会带来成员继承），需要时先 `static_cast<const Vec2&>(position).length()`。
     *
     *  实现放在哪里：本头只留声明与一行式访问器；复合赋值、自由运算符与位置工具函数的定义
     *  在 `IDMath/Detail/Position2DImpl.hpp`。
     */
    struct Position : ContainerWrapper<Vec2>
    {
        using BaseType   = ContainerWrapper<Vec2>;
        using VectorType = Vec2;

        using BaseType::BaseType;

        // 直接提供引用，不再设置单独的 setter/getter
        ID_FORCEINLINE constexpr float&       x() noexcept       { return (*this)[0]; }
        ID_FORCEINLINE constexpr const float& x() const noexcept { return (*this)[0]; }

        ID_FORCEINLINE constexpr float&       y() noexcept       { return (*this)[1]; }
        ID_FORCEINLINE constexpr const float& y() const noexcept { return (*this)[1]; }

        // 平移：右值是位移（向量），复合赋值后仍然是位置
        ID_FORCEINLINE constexpr Position& operator+=(const VectorType& displacement) noexcept;

        ID_FORCEINLINE constexpr Position& operator-=(const VectorType& displacement) noexcept;

        // 以原点为中心缩放，也用于单位换算
        ID_FORCEINLINE constexpr Position& operator*=(float scalar) noexcept;

        ID_FORCEINLINE constexpr Position& operator/=(float scalar) noexcept;

        // 没有意义的运算，予以显示删除
        constexpr Position& operator+=(const Position&) = delete;
        constexpr Position& operator-=(const Position&) = delete;
    };

    // 平移：位置 + 位移 = 位置；交换律与内置的向量加法一致
    ID_FORCEINLINE constexpr Position operator+(const Position& position, const Vec2& displacement) noexcept;

    ID_FORCEINLINE constexpr Position operator+(const Vec2& displacement, const Position& position) noexcept;

    // 反向平移：位置 - 位移 = 位置
    ID_FORCEINLINE constexpr Position operator-(const Position& position, const Vec2& displacement) noexcept;

    // 位移：位置 - 位置 = 向量，这是位置之间唯一有定义的二元运算
    ID_FORCEINLINE constexpr Vec2 operator-(const Position& left, const Position& right) noexcept;

    // 没有定义
    Position operator+(const Position& left, const Position& right) = delete;

    ID_FORCEINLINE constexpr Position operator*(const Position& position, float scalar) noexcept;

    ID_FORCEINLINE constexpr Position operator*(float scalar, const Position& position) noexcept;

    ID_FORCEINLINE constexpr Position operator/(const Position& position, float scalar) noexcept;

    // 两点间距离的平方：只比大小、不求距离时用它，省一次开方
    ID_FORCEINLINE constexpr float distance_squared(const Position& left, const Position& right) noexcept;

    // 两点间距离；与 Vector::length() 一样内部走 std::sqrt，C++20 下不能在常量求值里使用
    ID_FORCEINLINE constexpr float distance(const Position& left, const Position& right) noexcept;

    // 分量线性插值；t == 0 取 from，t == 1 取 to，t 超出 [0, 1] 时外插
    ID_FORCEINLINE constexpr Position lerp(const Position& from, const Position& to, float t) noexcept;
} // namespace ID::Math::Geometry2D

// 复合赋值、自由运算符与工具函数的定义放在 Detail/Position2DImpl.hpp 中，在此包含以保证
// Position.hpp 自包含。该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/Position2DImpl.hpp"
