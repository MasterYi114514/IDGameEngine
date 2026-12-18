#pragma once

#include "IDMathCore.hpp"

#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace ID::Math
{
    /**
     *  可被 ContainerWrapper 包装的定长可下标容器。
     *
     *  约束都是 ContainerWrapper 的语义所必需：
     *  - 提供 `ValueType` 与正的 `kDimension`：ContainerWrapper 只转发下标，不知道长度就无法保证
     *    “具名访问器落在合法范围内”，因此拒绝 std::vector 这类运行期长度容器；
     *  - const 下标可读、非 const 下标可写：ContainerWrapper 对外只暴露下标语义，元素不可写时
     *    派生类的写访问器会在很深的实例化里报错，不如在这里就拒绝；
     *  - `data()` 可读、非 const 可取指针：`ContainerWrapper::data()` 是直接转发，
     *    概念必须与成员一致，否则缺失 `data()` 的内层容器会在成员函数体里报错而不是在这里被拒绝。
     *
     *  长度与迭代（`size()` / `begin()` / `end()`）不在概念的硬要求里：它们由成员函数上的
     *  `requires` 约束，内层容器支持时才可用。
     */
    template <typename T>
    concept IsContainerWrappable = requires(T container, const T constContainer, std::size_t index)
    {
        typename T::ValueType;
        requires (T::kDimension > 0);
        { constContainer[index] } -> std::convertible_to<const typename T::ValueType&>;
        { container[index] }      -> std::convertible_to<typename T::ValueType&>;
        { constContainer.data() } -> std::convertible_to<const typename T::ValueType*>;
        { container.data() }      -> std::convertible_to<typename T::ValueType*>;
    };

    /**
     *  定长容器的“具名访问”基类：只做下标与指针转发，不改变内存布局
     *  （sizeof、standard layout、trivially copyable 均与内层容器一致）。
     *
     *  使用方式是继承：派生类提供具名访问器（`Geometry2D::Position` 的 `x()`/`y()`、
     *  `Geometry3D::Position` 的 `x()`/`y()`/`z()`），算术与数据访问由内层容器提供——
     *  通过只读隐式转换或 underlying() 取用，派生类里不需要重写任何运算符。
     *  具名访问器本身归派生类；基类只提供下标、`data()`、`underlying()`、只读转换，
     *  以及内层容器支持时的 `size()` / `begin()` / `end()` 转发。
     */
    template <typename T>
    requires IsContainerWrappable<T>
    class ID_MATH_API ContainerWrapper
    {
    public:
        using ContainerType  = T;
        using ValueType      = typename T::ValueType;
        using Reference      = ValueType&;
        using ConstReference = const ValueType&;

        static constexpr std::size_t kDimension = T::kDimension;

    public:
        constexpr ContainerWrapper() noexcept = default;
        ~ContainerWrapper() = default;

        constexpr ContainerWrapper(const ContainerWrapper&) noexcept = default;
        constexpr ContainerWrapper& operator=(const ContainerWrapper&) noexcept = default;

        constexpr ContainerWrapper(ContainerWrapper&&) noexcept = default;
        constexpr ContainerWrapper& operator=(ContainerWrapper&&) noexcept = default;

        // 完美转发构造：显式排除自身，否则非 const 左值的拷贝会被这个模板劫持，
        // 报错还会落在内层容器的构造函数里。
        template <typename... Args>
            requires (sizeof...(Args) > 0)
                  && (!(sizeof...(Args) == 1 && (std::same_as<std::remove_cvref_t<Args>, ContainerWrapper> && ...)))
                  && std::constructible_from<T, Args&&...>
        explicit constexpr ContainerWrapper(Args&&... args)
            noexcept(std::is_nothrow_constructible_v<T, Args&&...>)
            : m_container(std::forward<Args>(args)...) { }

    public:
        // decltype(auto)：内层容器若用代理或按值返回下标，auto& 会退化成悬垂引用
        ID_FORCEINLINE constexpr decltype(auto) operator[](std::size_t index) noexcept       { return m_container[index]; }
        ID_FORCEINLINE constexpr decltype(auto) operator[](std::size_t index) const noexcept { return m_container[index]; }

        ID_FORCEINLINE constexpr ValueType*       data() noexcept       { return m_container.data(); }
        ID_FORCEINLINE constexpr const ValueType* data() const noexcept { return m_container.data(); }

        // 长度与迭代：仅转发内层容器已有的对应成员，内层没有时不参与重载；
        // 本类不引入额外的长度字段或缓冲，布局仍只有内层容器一个成员
        ID_FORCEINLINE constexpr decltype(auto) size() const noexcept requires requires (const T& inner) { inner.size(); }
        {
            return m_container.size();
        }

        ID_FORCEINLINE constexpr decltype(auto) begin() noexcept requires requires (T& inner) { inner.begin(); }
        {
            return m_container.begin();
        }

        ID_FORCEINLINE constexpr decltype(auto) begin() const noexcept requires requires (const T& inner) { inner.begin(); }
        {
            return m_container.begin();
        }

        ID_FORCEINLINE constexpr decltype(auto) end() noexcept requires requires (T& inner) { inner.end(); }
        {
            return m_container.end();
        }

        ID_FORCEINLINE constexpr decltype(auto) end() const noexcept requires requires (const T& inner) { inner.end(); }
        {
            return m_container.end();
        }

        // 显式取回内层容器，供需要完整可变接口（dot/normalize/复合赋值）的场合使用
        ID_FORCEINLINE constexpr T&       underlying() noexcept       { return m_container; }
        ID_FORCEINLINE constexpr const T& underlying() const noexcept { return m_container; }

        // 只读隐式转换：派生类型因此白拿内层容器的全部算术，同时不会改到底层数据
        ID_FORCEINLINE constexpr operator const T&() const noexcept { return m_container; }

    private:
        T m_container{};
    };
} // namespace ID::Math

// 本头没有对应的 Detail/XxxImpl.hpp：ContainerWrapper 的每个成员都是单表达式的下标/指针转发，
// 类内定义既无损可读性也不会带来任何代码生成差异，拆出去只会让两份声明隔得更远。
// 派生类（`Geometry2D::Position` / `Geometry3D::Position`）中带逻辑的实现才在各自的 Detail 实现头里。
