#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

/**
 *  byte-backed typed value 的视图工厂辅助。
 *
 *  - 供 `AssetTraits<T>::make_view(const void* data, std::size_t size)` 使用的受检转换辅助；
 *  - 前提：`data` 指向的 revision 载荷已按 `alignof(T)` 对齐（由加载/提交路径的载荷对齐保证），
 *    长度与 `sizeof(T)` 或 `sizeof(T) * count` 一致；
 *  - 辅助函数在转换前复核长度与指针地址对齐；长度不匹配、地址未对齐或指针为空时返回空结果，
 *    不做越界访问；不检查元素内容语义。
 */

namespace ID::Asset
{
    /**
     *  @brief 把 canonical bytes 视为一个只读对象 T
     *  @param data 载荷起址；必须按 `alignof(T)` 对齐
     *  @param size 载荷字节数；必须等于 `sizeof(T)`
     *  @return 大小精确匹配且地址按 `alignof(T)` 对齐时返回指针，否则返回 nullptr
     */
    template <typename T>
    [[nodiscard]] const T* view_object_bytes(const void* data, std::size_t size) noexcept
    {
        if (data == nullptr || size != sizeof(T))
        {
            return nullptr;
        }
        if ((reinterpret_cast<std::uintptr_t>(data) % alignof(T)) != 0)
        {
            return nullptr;     // 地址未按 T 对齐：强转会构成未定义行为，返回空结果
        }
        return static_cast<const T*>(data);
    }

    /**
     *  @brief 把 canonical bytes 视为只读 T 数组
     *  @param data 载荷起址；必须按 `alignof(T)` 对齐
     *  @param size 载荷字节数；必须为 `sizeof(T)` 的整数倍
     *  @return 范围视图；长度不匹配或地址未按 `alignof(T)` 对齐时返回空 span
     */
    template <typename T>
    [[nodiscard]] std::span<const T> view_array_bytes(const void* data, std::size_t size) noexcept
    {
        if (data == nullptr || sizeof(T) == 0 || (size % sizeof(T)) != 0)
        {
            return {};
        }
        if ((reinterpret_cast<std::uintptr_t>(data) % alignof(T)) != 0)
        {
            return {};          // 地址未按 T 对齐：强转会构成未定义行为，返回空视图
        }
        return std::span<const T>(static_cast<const T*>(data), size / sizeof(T));
    }
} // namespace ID::Asset
