#pragma once

#include "IDMathCore.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Container/ContainerWrapper.hpp"
#include "IDMath/Geometry/2D/Position.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

namespace ID::Math::Geometry3D
{
    /**
     *  三维位置：Vec3 的具名视图，约定与 `Geometry2D::Position` 相同。
     *
     *  没有 Position4：齐次第四分量 w 的意义依赖上下文（裁剪空间坐标、投影权重），
     *  把它塞进同一个类型就得再区分色彩空间那样的东西，需要时用 Vec4 显式处理。
     *
     *  内存布局与 Vec3 完全一致（12 字节、standard layout、trivially copyable）。
     *
     *  实现放在哪里：本头只留声明与一行式访问器；复合赋值、自由运算符与位置工具函数的定义
     *  在 `IDMath/Detail/Position3DImpl.hpp`。
     */
    struct Position : ContainerWrapper<Vec3>
    {
        using BaseType   = ContainerWrapper<Vec3>;
        using VectorType = Vec3;

        using BaseType::BaseType;

        ID_FORCEINLINE constexpr Position(const ID::Math::Geometry2D::Position& xy, float z) noexcept
            : BaseType{ VectorType{ xy.x(), xy.y(), z } } { }

        ID_FORCEINLINE constexpr float&       x() noexcept       { return (*this)[0]; }
        ID_FORCEINLINE constexpr const float& x() const noexcept { return (*this)[0]; }

        ID_FORCEINLINE constexpr float&       y() noexcept       { return (*this)[1]; }
        ID_FORCEINLINE constexpr const float& y() const noexcept { return (*this)[1]; }

        ID_FORCEINLINE constexpr float&       z() noexcept       { return (*this)[2]; }
        ID_FORCEINLINE constexpr const float& z() const noexcept { return (*this)[2]; }

        // 投到 z == 0 平面上
        ID_FORCEINLINE constexpr ID::Math::Geometry2D::Position xy() const noexcept
        {
            return ID::Math::Geometry2D::Position{ x(), y() };
        }

        ID_FORCEINLINE constexpr Position& operator+=(const VectorType& displacement) noexcept;

        ID_FORCEINLINE constexpr Position& operator-=(const VectorType& displacement) noexcept;

        ID_FORCEINLINE constexpr Position& operator*=(float scalar) noexcept;

        ID_FORCEINLINE constexpr Position& operator/=(float scalar) noexcept;

        constexpr Position& operator+=(const Position&) = delete;
        constexpr Position& operator-=(const Position&) = delete;
    };

    // 平移：位置 + 位移 = 位置；交换律与内置的向量加法一致
    ID_FORCEINLINE constexpr Position operator+(const Position& position, const Vec3& displacement) noexcept;

    ID_FORCEINLINE constexpr Position operator+(const Vec3& displacement, const Position& position) noexcept;

    // 反向平移：位置 - 位移 = 位置
    ID_FORCEINLINE constexpr Position operator-(const Position& position, const Vec3& displacement) noexcept;

    // 位移：位置 - 位置 = 向量，这是位置之间唯一有定义的二元运算
    ID_FORCEINLINE constexpr Vec3 operator-(const Position& left, const Position& right) noexcept;

    // 位置 + 位置 没有定义：显式删除，给出清晰诊断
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
} // namespace ID::Math::Geometry3D

// 复合赋值、自由运算符与工具函数的定义放在 Detail/Position3DImpl.hpp 中，在此包含以保证
// Position.hpp 自包含。该文件属于实现细节（Detail/），消费者不要直接包含。
#include "IDMath/Detail/Position3DImpl.hpp"
