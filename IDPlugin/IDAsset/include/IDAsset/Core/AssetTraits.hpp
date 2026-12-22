#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "IDAsset/Core/AssetType.hpp"

/**
 *  资源类型接线表：`AssetTraits<T>` 把逻辑资源类型 T 绑定到语义类型编号、默认布局索引、
 *  视图版本与只读视图构造函数。
 *
 *  维护清单（新增、修改或删除一个已支持资源类型时必须同步）：
 *      1. 在 `include/IDAsset/Types/` 下给出类型标签 T 与只读 View，并特化本文件的 `AssetTraits<T>`；
 *      2. 特化成员固定为 `kType` / `kLayoutIndex` / `kViewVersion` / `View` / `make_view`，且构造函数被删除
 *         （traits 只承载类型信息，不实例化）；
 *      3. 在 T 的公开头末尾用 `static_assert(IsAssetType<T>)` 校验接线完整；
 *      4. 内容解析/校验与提交走 Manager 的同一受检提交路径，不另建第二套槽分配与预算逻辑；
 *      5. 类型编号取专项设计第 4.2 节的固定编号，不复用旧编号、不依赖枚举顺序或 RTTI。
 *
 *  主模板只有声明：未特化的类型用作 `load` / `load_memory` / `acquire` 的模板实参时 concept 不满足而
 *  编译失败，不会退化为默认行为。
 */

namespace ID::Asset
{
    template <typename T>
    struct AssetTraits;

    template <typename T>
    concept IsAssetType = requires {
        typename AssetTraits<T>::View;
        { AssetTraits<T>::kType } -> std::convertible_to<AssetType>;
        { AssetTraits<T>::kLayoutIndex } -> std::convertible_to<std::uint16_t>;
        { AssetTraits<T>::kViewVersion } -> std::convertible_to<std::uint32_t>;
        { AssetTraits<T>::make_view(static_cast<const void*>(nullptr), std::size_t{0}) } -> std::same_as<typename AssetTraits<T>::View>;
    };
} // namespace ID::Asset
