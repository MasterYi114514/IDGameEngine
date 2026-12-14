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
     *  约束三条，都是 ContainerWrapper 的语义所必需：
     *  - 提供 `ValueType` 与正的 `kDimension`：ContainerWrapper 只转发下标，不知道长度就无法保证
     *    “具名访问器落在合法范围内”，因此拒绝 std::vector 这类运行期长度容器；
     *  - const 下标可读、非 const 下标可写：ContainerWrapper 对外只暴露下标语义，元素不可写时
     *    派生类的写访问器会在很深的实例化里报错，不如在这里就拒绝。
     */
    template <typename T>
    concept IsContainerWrappable = requires(T container, const T constContainer, std::size_t index)
    {
        typename T::ValueType;
        requires (T::kDimension > 0);
        { constContainer[index] } -> std::convertible_to<const typename T::ValueType&>;
        { container[index] }      -> std::convertible_to<typename T::ValueType&>;
    };

    /**
     *  定长容器的“具名访问”外壳：只做下标转发，不改变内存布局
     *  （sizeof、standard layout、trivially copyable 均与原容器一致）。
     *
     *  使用方式是派生：派生类提供具名访问器（如 ColorRGB 的 r()/g()/b()），
     *  算术与数据访问由内层容器提供——通过只读隐式转换或 underlying() 取用，
     *  派生类里不需要重写任何运算符。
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
        constexpr decltype(auto) operator[](std::size_t index) noexcept       { return m_container[index]; }
        constexpr decltype(auto) operator[](std::size_t index) const noexcept { return m_container[index]; }

        constexpr ValueType*       data() noexcept       { return m_container.data(); }
        constexpr const ValueType* data() const noexcept { return m_container.data(); }

        // 显式取回内层容器，供需要完整可变接口（dot/normalize/复合赋值）的场合使用
        constexpr T&       underlying() noexcept       { return m_container; }
        constexpr const T& underlying() const noexcept { return m_container; }

        // 只读隐式转换：派生类型因此白拿内层容器的全部算术，同时不会改到底层数据
        constexpr operator const T&() const noexcept { return m_container; }

    private:
        T m_container{};
    };
} // namespace ID::Math

// 本头没有对应的 Detail/XxxImpl.hpp：ContainerWrapper 的每个成员都是单表达式的下标/指针转发，
// 类内定义既无损可读性也不会带来任何代码生成差异，拆出去只会让两份声明隔得更远。
// 派生类（Color / Position）中带逻辑的实现才在各自的 Detail 实现头里。
