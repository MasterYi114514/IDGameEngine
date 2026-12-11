#pragma once

#include "IDMathCore.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Container/WrappedContainer/Wrapper.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

namespace ID::Math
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
     *  - 不做整数/浮点量化：像素格点位置用独立类型（Position2i 之类），不要靠取整约定混用；
     *  - 所有可调用入口都是 `ID_FORCEINLINE constexpr noexcept`：既能在运行期按值调用，
     *    也能在编译期求值，且不引入函数调用开销。
     *
     *  内存布局与 Vec2 完全一致（8 字节、standard layout、trivially copyable），
     *  可以直接 memcpy 或上传到顶点/常量缓冲。
     *
     *  与 Vec2 的互操作方向是有意不对称的：
     *  - Vec2 → Position2：需要显式构造（防止任意向量被悄悄当成位置）；
     *  - Position2 → const Vec2&：隐式，因此能直接作为 `const Vec2&` 实参传给需要向量的接口，
     *    `data()`/`operator[]` 更是由 Wrapper 直接提供；`length/dot` 这类成员函数不在此列
     *    （隐式转换不会带来成员继承），需要时先 `static_cast<const Vec2&>(position).length()`。
     */
    struct Position2 : Wrapper<Vec2>
    {
        using BaseType   = Wrapper<Vec2>;
        using VectorType = Vec2;

        using BaseType::BaseType;

        // 具名分量：引用式访问器，读写一体，因此不再提供 set_x/set_y
        ID_FORCEINLINE constexpr float&       x() noexcept       { return (*this)[0]; }
        ID_FORCEINLINE constexpr const float& x() const noexcept { return (*this)[0]; }

        ID_FORCEINLINE constexpr float&       y() noexcept       { return (*this)[1]; }
        ID_FORCEINLINE constexpr const float& y() const noexcept { return (*this)[1]; }

        // 平移：右值是位移（向量），复合赋值后仍然是位置
        ID_FORCEINLINE constexpr Position2& operator+=(const VectorType& displacement) noexcept
        {
            underlying() += displacement;
            return *this;
        }

        ID_FORCEINLINE constexpr Position2& operator-=(const VectorType& displacement) noexcept
        {
            underlying() -= displacement;
            return *this;
        }

        // 以原点为中心缩放，也用于单位换算（米 ↔ 像素之类）
        ID_FORCEINLINE constexpr Position2& operator*=(float scalar) noexcept
        {
            underlying() *= scalar;
            return *this;
        }

        ID_FORCEINLINE constexpr Position2& operator/=(float scalar) noexcept
        {
            underlying() /= scalar;
            return *this;
        }

        // 位置之间只能相减得到位移；这两个 = delete 让误写落在“已删除的函数”上，
        // 而不是被隐式转换接住、悄悄算成“点和点相加”
        constexpr Position2& operator+=(const Position2&) = delete;
        constexpr Position2& operator-=(const Position2&) = delete;
    };

    /**
     *  三维位置：Vec3 的具名视图，约定与 Position2 相同。
     *
     *  没有 Position4：齐次第四分量 w 的意义依赖上下文（裁剪空间坐标、投影权重），
     *  把它塞进同一个类型就得再区分色彩空间那样的东西，需要时用 Vec4 显式处理。
     */
    struct Position3 : Wrapper<Vec3>
    {
        using BaseType   = Wrapper<Vec3>;
        using VectorType = Vec3;

        using BaseType::BaseType;

        // 二维位置 + 高度：把平面上的点抬到指定 z，继承构造函数覆盖不到，只能手写
        ID_FORCEINLINE constexpr Position3(const Position2& xy, float z) noexcept
            : BaseType{ VectorType{ xy.x(), xy.y(), z } } { }

        ID_FORCEINLINE constexpr float&       x() noexcept       { return (*this)[0]; }
        ID_FORCEINLINE constexpr const float& x() const noexcept { return (*this)[0]; }

        ID_FORCEINLINE constexpr float&       y() noexcept       { return (*this)[1]; }
        ID_FORCEINLINE constexpr const float& y() const noexcept { return (*this)[1]; }

        ID_FORCEINLINE constexpr float&       z() noexcept       { return (*this)[2]; }
        ID_FORCEINLINE constexpr const float& z() const noexcept { return (*this)[2]; }

        // 投到 z == 0 平面上
        ID_FORCEINLINE constexpr Position2 xy() const noexcept { return Position2{ x(), y() }; }

        ID_FORCEINLINE constexpr Position3& operator+=(const VectorType& displacement) noexcept
        {
            underlying() += displacement;
            return *this;
        }

        ID_FORCEINLINE constexpr Position3& operator-=(const VectorType& displacement) noexcept
        {
            underlying() -= displacement;
            return *this;
        }

        ID_FORCEINLINE constexpr Position3& operator*=(float scalar) noexcept
        {
            underlying() *= scalar;
            return *this;
        }

        ID_FORCEINLINE constexpr Position3& operator/=(float scalar) noexcept
        {
            underlying() /= scalar;
            return *this;
        }

        constexpr Position3& operator+=(const Position3&) = delete;
        constexpr Position3& operator-=(const Position3&) = delete;
    };

    // 平移：位置 + 位移 = 位置；交换律与内置的向量加法一致
    ID_FORCEINLINE constexpr Position2 operator+(const Position2& position, const Vec2& displacement) noexcept
    {
        return Position2{ position.underlying() + displacement };
    }

    ID_FORCEINLINE constexpr Position2 operator+(const Vec2& displacement, const Position2& position) noexcept
    {
        return position + displacement;
    }

    // 反向平移：位置 - 位移 = 位置
    ID_FORCEINLINE constexpr Position2 operator-(const Position2& position, const Vec2& displacement) noexcept
    {
        return Position2{ position.underlying() - displacement };
    }

    // 位移：位置 - 位置 = 向量，这是位置之间唯一有定义的二元运算
    ID_FORCEINLINE constexpr Vec2 operator-(const Position2& left, const Position2& right) noexcept
    {
        return left.underlying() - right.underlying();
    }

    // 位置 + 位置 没有定义：显式删除，给出清晰诊断
    Position2 operator+(const Position2& left, const Position2& right) = delete;

    ID_FORCEINLINE constexpr Position2 operator*(const Position2& position, float scalar) noexcept
    {
        return Position2{ position.underlying() * scalar };
    }

    ID_FORCEINLINE constexpr Position2 operator*(float scalar, const Position2& position) noexcept
    {
        return position * scalar;
    }

    ID_FORCEINLINE constexpr Position2 operator/(const Position2& position, float scalar) noexcept
    {
        return Position2{ position.underlying() / scalar };
    }

    ID_FORCEINLINE constexpr Position3 operator+(const Position3& position, const Vec3& displacement) noexcept
    {
        return Position3{ position.underlying() + displacement };
    }

    ID_FORCEINLINE constexpr Position3 operator+(const Vec3& displacement, const Position3& position) noexcept
    {
        return position + displacement;
    }

    ID_FORCEINLINE constexpr Position3 operator-(const Position3& position, const Vec3& displacement) noexcept
    {
        return Position3{ position.underlying() - displacement };
    }

    ID_FORCEINLINE constexpr Vec3 operator-(const Position3& left, const Position3& right) noexcept
    {
        return left.underlying() - right.underlying();
    }

    Position3 operator+(const Position3& left, const Position3& right) = delete;

    ID_FORCEINLINE constexpr Position3 operator*(const Position3& position, float scalar) noexcept
    {
        return Position3{ position.underlying() * scalar };
    }

    ID_FORCEINLINE constexpr Position3 operator*(float scalar, const Position3& position) noexcept
    {
        return position * scalar;
    }

    ID_FORCEINLINE constexpr Position3 operator/(const Position3& position, float scalar) noexcept
    {
        return Position3{ position.underlying() / scalar };
    }

    // Position 相关的工具函数，后续会移动到 Calculate/ 下

    // 两点间距离的平方：只比大小、不求距离时用它，省一次开方
    ID_FORCEINLINE constexpr float distance_squared(const Position2& left, const Position2& right) noexcept
    {
        return (left - right).length_squared();
    }

    ID_FORCEINLINE constexpr float distance_squared(const Position3& left, const Position3& right) noexcept
    {
        return (left - right).length_squared();
    }

    // 两点间距离；与 Vector::length() 一样内部走 std::sqrt，C++20 下不能在常量求值里使用
    ID_FORCEINLINE constexpr float distance(const Position2& left, const Position2& right) noexcept
    {
        return (left - right).length();
    }

    ID_FORCEINLINE constexpr float distance(const Position3& left, const Position3& right) noexcept
    {
        return (left - right).length();
    }

    // 分量线性插值；t == 0 取 from，t == 1 取 to，t 超出 [0, 1] 时外插
    ID_FORCEINLINE constexpr Position2 lerp(const Position2& from, const Position2& to, float t) noexcept
    {
        return Position2{ from.underlying() + (to.underlying() - from.underlying()) * t };
    }

    ID_FORCEINLINE constexpr Position3 lerp(const Position3& from, const Position3& to, float t) noexcept
    {
        return Position3{ from.underlying() + (to.underlying() - from.underlying()) * t };
    }
} // namespace ID::Math
