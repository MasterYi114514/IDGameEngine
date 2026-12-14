#pragma once

/**
 *  图元 `convert_structure` 完整性的编译期检查器（实现细节，**不属于公开契约**，消费者不要直接包含）。
 *
 *  为什么需要它：多表示图元用 `XxxDataStructure` 枚举描述同一图元的几种数据表示，
 *  `convert_structure<From, To>` 由各自的 `Detail/XxxCalcImpl.hpp` 以显式特化给出。漏写一个方向
 *  在别处不会报错，只有真正调用到那个方向时才失败；本文件把“全部有向组合都在、返回类型正确、
 *  能作为常量表达式求值”变成每个 `XxxCalcImpl.hpp` 末尾的一条 `static_assert`，缺哪个方向在
 *  构建阶段就暴露。
 *
 *  用途与用法（只在 `Detail/XxxCalcImpl.hpp` 里用，不写运行期代码）：
 *
 *      static_assert(
 *          GeoCalcChecker<Geometry2D::LineDataStructure, Geometry2D::Line,
 *                         Geometry2D::LineDataStructure::TwoPoints,
 *                         Geometry2D::LineDataStructure::PointAndDirection,
 *                         Geometry2D::LineDataStructure::PointAndNormal>(),
 *          "Geometry2D::Line 的 convert_structure 未实现全部有向组合");
 *
 *  调用点必须放在关闭 `Geometry2D` / `Geometry3D` 命名空间之后的 `namespace ID::Math::Detail` 里，
 *  否则 2D / 3D 的同名特化会被内层命名空间遮蔽。
 *
 *  检查口径（每个有向组合 From != To）：
 *  1. `convert_structure<From, To>(const Primitive<From>&)` 必须可用，且返回类型恰为
 *     `Primitive<To>`；不满足时本对返回 `false`，由调用点的 `static_assert` 报错。
 *  2. 满足后按 `geo_check_probe<Primitive<From>>()` 给出的样本在常量表达式里实际调用一次：
 *     只有声明没有定义、或实现不是 `constexpr` 时，常量求值失败即编译错误。
 *  3. `From == To` 不构成组合，不实例化 `convert_structure<From, From>`，直接算成立。
 *
 *  依赖：只包含标准库头 `<concepts>`（`std::same_as`），不依赖 IDMath 的其它头，可单独 include。
 *  不写运行期分支，不使用日志、异常、RTTI，不分配。
 *
 *  已知边界：
 *  - **枚举值必须由调用方列全**：C++20 没有反射，检查器只能遍历调用点给出的取值集合，少列一个
 *    枚举值就等于少检查它参与的全部有向组合；`XxxDataStructure` 新增取值时调用点必须同步补上。
 *    调用点给的取值少于 2 个时 `GeoCalcChecker` 直接 `static_assert` 失败（单表示图元没有
 *    `convert_structure`，不该调用本检查器）。
 *  - 只检查有向组合的完整性与可编译期求值，**不检查转换结果的数值正确性**（往返值断言在
 *    `src/IDMath.cpp`）。
 *  - 探针样本默认是值初始化的 `Primitive{}`（所有分量为零）。零值会违反图元自身前置条件的表示
 *    （当前只有 3D 平面的 `NormalAndOffset`：零法向量让 `convert_structure` 算 0/0，按
 *    `Geometry/3D/Plane.hpp` 的口径那是退化输入而不是实现缺陷）由该图元的 Impl 在首次使用前
 *    特化 `geo_check_probe` 给出满足前置条件的样本，见 `IDMath/Detail/PlaneCalcImpl.hpp`。
 */

#include <concepts>

namespace ID::Math::Detail
{
    /**
     *  @brief 检查用的探针样本
     *  @tparam PrimitiveType 图元的某个数据表示
     *  @return 值初始化的 `PrimitiveType{}`（所有分量为零）
     *  @note 默认样本只保证“不读未初始化值”，不保证满足图元自身的前置条件。零值是退化输入的表示
     *        必须在对应的 `XxxCalcImpl.hpp` 里、首次使用前特化本函数给出合法样本，否则常量求值会
     *        因为拿零值做退化运算（例如 0/0）而失败，那不是 `convert_structure` 的实现缺陷。
     */
    template <typename PrimitiveType>
    consteval PrimitiveType geo_check_probe() noexcept
    {
        return PrimitiveType{};
    }

    /**
     *  @brief 检查单个有向组合 `From -> To`
     *  @tparam DataStructureType 图元的数据表示枚举类型
     *  @tparam PrimitiveTemplate 图元模板：`DataStructureType -> 类型`
     *  @tparam From 源表示
     *  @tparam To 目标表示
     *  @return `From == To` 恒为 `true`；`From != To` 时，`convert_structure<From, To>` 可用、返回类型
     *          恰为 `PrimitiveTemplate<To>` 且能在常量表达式里求值为 `true`，否则为 `false`
     *  @note 不在 `ID::Math::Detail` 里为 `convert_structure` 加 using 声明、也不写限定调用：它靠实参类型
     *        `PrimitiveTemplate<From>` 的关联命名空间（ADL）找到 `Geometry2D` / `Geometry3D` 里的特化。
     */
    template <typename DataStructureType,
              template <DataStructureType> class PrimitiveTemplate,
              DataStructureType From,
              DataStructureType To>
    consteval bool geo_check_convert_structure_pair() noexcept
    {
        if constexpr (From == To)
        {
            return true;    // 自身不构成组合，不实例化 convert_structure<From, From>
        }
        else
        {
            using Primitive = PrimitiveTemplate<From>;

            if constexpr (requires(const Primitive& primitive)
                          {
                              { convert_structure<From, To>(primitive) } -> std::same_as<PrimitiveTemplate<To>>;
                          })
            {
                (void)convert_structure<From, To>(geo_check_probe<Primitive>());
                return true;
            }
            else
            {
                return false;
            }
        }
    }

    /**
     *  @brief 固定 `From`，检查它到 `Targets...` 的全部有向组合
     *  @tparam DataStructureType 图元的数据表示枚举类型
     *  @tparam PrimitiveTemplate 图元模板：`DataStructureType -> 类型`
     *  @tparam From 源表示
     *  @tparam Targets 目标表示集合；其中与 `From` 相同的取值自动跳过
     *  @return 全部组合成立时为 `true`
     */
    template <typename DataStructureType,
              template <DataStructureType> class PrimitiveTemplate,
              DataStructureType From,
              DataStructureType... Targets>
    consteval bool geo_check_convert_structure_from() noexcept
    {
        return (geo_check_convert_structure_pair<DataStructureType, PrimitiveTemplate, From, Targets>() && ...);
    }

    /**
     *  @brief 图元 `convert_structure` 完整性检查的公开入口
     *  @tparam DataStructureType 图元的数据表示枚举类型
     *  @tparam PrimitiveTemplate 图元模板：`DataStructureType -> 类型`
     *  @tparam DataStructures 该枚举的**全部**取值，至少 2 个（检查器无法自行枚举，必须由调用方列全）
     *  @return 全部 `From != To` 的有向组合都成立时为 `true`
     *  @note 单表示图元没有 `convert_structure`，调用本函数会在下面的 `static_assert` 处编译失败。
     */
    template <typename DataStructureType,
              template <DataStructureType> class PrimitiveTemplate,
              DataStructureType... DataStructures>
    consteval bool GeoCalcChecker() noexcept
    {
        static_assert(sizeof...(DataStructures) >= 2,
                      "GeoCalcChecker 至少需要两个数据表示枚举值：单表示图元没有 convert_structure，不该调用本检查器");

        return (geo_check_convert_structure_from<DataStructureType, PrimitiveTemplate, DataStructures, DataStructures...>() && ...);
    }
} // namespace ID::Math::Detail
