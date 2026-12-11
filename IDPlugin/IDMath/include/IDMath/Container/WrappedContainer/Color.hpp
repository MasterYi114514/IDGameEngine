#pragma once

#include "IDMathCore.hpp"
#include "IDMath/Container/Vector.hpp"
#include "IDMath/Container/WrappedContainer/Wrapper.hpp"

// ID_FORCEINLINE 定义在 Common 的 Core/Core.hpp 里，本头直接用，故直接包含而不依赖传递包含
#include "Core/Core.hpp"

namespace ID::Math
{
    /**
     *  RGB 颜色：Vec3 的具名视图。
     *
     *  约定：
     *  - 分量取值范围是 [0, 1]；
     *  - 本类型不校验、不 clamp：越界是调用方的责任，clamp 由 saturate() 显式表达；
     *  - 不区分线性/sRGB 与 8bit 量化，需要时用独立类型（ColorRGB8、LinearColorRGB），
     *    不要把色彩空间信息藏在同一个类型里；
     *  - 所有可调用入口都是 `ID_FORCEINLINE constexpr noexcept`：既能在运行期按值调用，
     *    也能在编译期求值，且不引入函数调用开销。
     *
     *  内存布局与 Vec3 完全一致（12 字节、standard layout、trivially copyable），
     *  可以直接 memcpy 或上传到顶点/常量缓冲。
     *
     *  与 Vec3 的互操作方向是有意不对称的：
     *  - Vec3 → ColorRGB：需要显式构造（防止任意向量被悄悄当成颜色）；
     *  - ColorRGB → const Vec3&：隐式，因此能直接作为 `const Vec3&` 实参传给需要向量的接口，
     *    `data()`/`operator[]` 更是由 Wrapper 直接提供；`dot/length/normalize` 这类成员函数不在此列
     *    （隐式转换不会带来成员继承），需要时先 `static_cast<const Vec3&>(color).length()`。
     */
    struct ColorRGB : Wrapper<Vec3>
    {
        using BaseType   = Wrapper<Vec3>;
        using VectorType = Vec3;

        using BaseType::BaseType;

        // 具名分量：引用式访问器，读写一体，因此不再提供 set_r/set_g/set_b
        ID_FORCEINLINE constexpr float&       r() noexcept       { return (*this)[0]; }
        ID_FORCEINLINE constexpr const float& r() const noexcept { return (*this)[0]; }

        ID_FORCEINLINE constexpr float&       g() noexcept       { return (*this)[1]; }
        ID_FORCEINLINE constexpr const float& g() const noexcept { return (*this)[1]; }

        ID_FORCEINLINE constexpr float&       b() noexcept       { return (*this)[2]; }
        ID_FORCEINLINE constexpr const float& b() const noexcept { return (*this)[2]; }

        // 复合赋值保留颜色类型；对应内置的 Vector 复合赋值
        ID_FORCEINLINE constexpr ColorRGB& operator+=(const ColorRGB& other) noexcept
        {
            underlying() += other.underlying();
            return *this;
        }

        ID_FORCEINLINE constexpr ColorRGB& operator*=(float scalar) noexcept
        {
            underlying() *= scalar;
            return *this;
        }

        // 逐分量乘（调制）
        ID_FORCEINLINE constexpr ColorRGB& operator*=(const ColorRGB& other) noexcept
        {
            underlying() *= other.underlying();
            return *this;
        }
    };

    /**
     *  RGBA 颜色：Vec4 的具名视图，约定与 ColorRGB 相同，额外带不透明度 alpha（同样在 [0, 1]）。
     */
    struct ColorRGBA : Wrapper<Vec4>
    {
        using BaseType   = Wrapper<Vec4>;
        using VectorType = Vec4;

        using BaseType::BaseType;

        // RGB 颜色 + alpha 的常见构造，继承构造函数覆盖不到，只能手写
        ID_FORCEINLINE constexpr ColorRGBA(const ColorRGB& rgb, float alpha) noexcept
            : BaseType{ VectorType{ rgb.r(), rgb.g(), rgb.b(), alpha } } { }

        ID_FORCEINLINE constexpr float&       r() noexcept       { return (*this)[0]; }
        ID_FORCEINLINE constexpr const float& r() const noexcept { return (*this)[0]; }

        ID_FORCEINLINE constexpr float&       g() noexcept       { return (*this)[1]; }
        ID_FORCEINLINE constexpr const float& g() const noexcept { return (*this)[1]; }

        ID_FORCEINLINE constexpr float&       b() noexcept       { return (*this)[2]; }
        ID_FORCEINLINE constexpr const float& b() const noexcept { return (*this)[2]; }

        ID_FORCEINLINE constexpr float&       a() noexcept       { return (*this)[3]; }
        ID_FORCEINLINE constexpr const float& a() const noexcept { return (*this)[3]; }

        // 丢掉 alpha
        ID_FORCEINLINE constexpr ColorRGB rgb() const noexcept { return ColorRGB{ r(), g(), b() }; }

        ID_FORCEINLINE constexpr ColorRGBA& operator+=(const ColorRGBA& other) noexcept
        {
            underlying() += other.underlying();
            return *this;
        }

        ID_FORCEINLINE constexpr ColorRGBA& operator*=(float scalar) noexcept
        {
            underlying() *= scalar;
            return *this;
        }

        ID_FORCEINLINE constexpr ColorRGBA& operator*=(const ColorRGBA& other) noexcept
        {
            underlying() *= other.underlying();
            return *this;
        }
    };

    ID_FORCEINLINE constexpr ColorRGB operator+(const ColorRGB& left, const ColorRGB& right) noexcept
    {
        return ColorRGB{ left.underlying() + right.underlying() };
    }

    ID_FORCEINLINE constexpr ColorRGB operator*(const ColorRGB& color, float scalar) noexcept
    {
        return ColorRGB{ color.underlying() * scalar };
    }

    ID_FORCEINLINE constexpr ColorRGB operator*(float scalar, const ColorRGB& color) noexcept
    {
        return color * scalar;
    }

    ID_FORCEINLINE constexpr ColorRGB operator*(const ColorRGB& left, const ColorRGB& right) noexcept
    {
        return ColorRGB{ left.underlying() * right.underlying() };
    }

    ID_FORCEINLINE constexpr ColorRGBA operator+(const ColorRGBA& left, const ColorRGBA& right) noexcept
    {
        return ColorRGBA{ left.underlying() + right.underlying() };
    }

    ID_FORCEINLINE constexpr ColorRGBA operator*(const ColorRGBA& color, float scalar) noexcept
    {
        return ColorRGBA{ color.underlying() * scalar };
    }

    ID_FORCEINLINE constexpr ColorRGBA operator*(float scalar, const ColorRGBA& color) noexcept
    {
        return color * scalar;
    }

    ID_FORCEINLINE constexpr ColorRGBA operator*(const ColorRGBA& left, const ColorRGBA& right) noexcept
    {
        return ColorRGBA{ left.underlying() * right.underlying() };
    }

    // Color 相关的工具函数，后续会移动到 Calculate/ 下

    ID_FORCEINLINE constexpr float saturate(float value) noexcept
    {
        return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    }

    ID_FORCEINLINE constexpr ColorRGB saturate(const ColorRGB& color) noexcept
    {
        return ColorRGB{ saturate(color.r()), saturate(color.g()), saturate(color.b()) };
    }

    ID_FORCEINLINE constexpr ColorRGBA saturate(const ColorRGBA& color) noexcept
    {
        return ColorRGBA{ saturate(color.r()), saturate(color.g()), saturate(color.b()), saturate(color.a()) };
    }

    // 分量线性插值；t == 0 取 from，t == 1 取 to，t 超出 [0, 1] 时外插（需要夹取时再套 saturate）
    ID_FORCEINLINE constexpr ColorRGB lerp(const ColorRGB& from, const ColorRGB& to, float t) noexcept
    {
        return ColorRGB{ from.underlying() + (to.underlying() - from.underlying()) * t };
    }

    ID_FORCEINLINE constexpr ColorRGBA lerp(const ColorRGBA& from, const ColorRGBA& to, float t) noexcept
    {
        return ColorRGBA{ from.underlying() + (to.underlying() - from.underlying()) * t };
    }

    // 常用颜色常量
    namespace Colors
    {
        inline constexpr ColorRGB kBlack{ 0.0f, 0.0f, 0.0f };
        inline constexpr ColorRGB kWhite{ 1.0f, 1.0f, 1.0f };
        inline constexpr ColorRGB kRed{ 1.0f, 0.0f, 0.0f };
        inline constexpr ColorRGB kGreen{ 0.0f, 1.0f, 0.0f };
        inline constexpr ColorRGB kBlue{ 0.0f, 0.0f, 1.0f };
        inline constexpr ColorRGB kYellow{ 1.0f, 1.0f, 0.0f };
        inline constexpr ColorRGB kCyan{ 0.0f, 1.0f, 1.0f };
        inline constexpr ColorRGB kMagenta{ 1.0f, 0.0f, 1.0f };

        inline constexpr ColorRGBA kTransparent{ 0.0f, 0.0f, 0.0f, 0.0f };
        inline constexpr ColorRGBA kOpaqueBlack{ 0.0f, 0.0f, 0.0f, 1.0f };
        inline constexpr ColorRGBA kOpaqueWhite{ 1.0f, 1.0f, 1.0f, 1.0f };
    } // namespace Colors
} // namespace ID::Math
