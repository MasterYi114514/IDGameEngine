#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

/**
 *  载荷字节视图与通用 CPU 负载所有权描述。
 *
 *  - `ByteView` / `PayloadView` 是跨模块传递的 POD：只含指针与长度，不拥有内存；
 *  - 通用 CPU 负载可以是库内受检对齐复制的不可变 canonical bytes，也可以是消费者模块拥有的
 *    外部存储：外部存储必须同时给出 `owner` 与释放回调，库在成功提交或失败回滚时恰好调用一次；
 *  - 对齐只接受 1..4096 的二次幂；所有 `size` 与对齐运算都由库做溢出检查。
 */

namespace ID::Asset
{
    inline constexpr std::size_t kMaxPayloadAlignment = 4096;

    /**
     *  只读载荷字节视图（跨模块 POD）。
     */
    struct ByteView
    {
        const std::byte*    data    = nullptr;
        std::size_t         size    = 0;
    };

    static_assert(sizeof(ByteView) == 2 * sizeof(void*), "ByteView 只能包含指针与长度两个字段");
    static_assert(std::is_trivially_copyable_v<ByteView>, "ByteView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<ByteView>, "ByteView 必须标准布局");

    /**
     *  @brief 由连续字节范围构造 ByteView
     */
    inline constexpr ByteView make_byte_view(std::span<const std::byte> bytes) noexcept
    {
        return ByteView{ bytes.data(), bytes.size() };
    }

    /**
     *  不可变 canonical CPU 负载视图（跨模块 POD）。
     */
    struct PayloadView
    {
        const void*     data    = nullptr;
        std::size_t     size    = 0;
    };

    static_assert(sizeof(PayloadView) == 2 * sizeof(void*), "PayloadView 只能包含指针与长度两个字段");
    static_assert(std::is_trivially_copyable_v<PayloadView>, "PayloadView 必须可平凡复制");
    static_assert(std::is_standard_layout_v<PayloadView>, "PayloadView 必须标准布局");

    /**
     *  外部存储的释放回调：库在所有权成立后恰好调用一次。
     *  @param owner 传入 `adopt_payload` 的 owner 指针；不得为 nullptr
     *  @note 回调必须在本模块内释放，不跨 DLL 释放其它模块分配的内存
     */
    using AssetDestroyFn = void (*)(void* owner) noexcept;

    /**
     *  @brief 检查对齐值是否为 1..4096 的二次幂
     */
    inline constexpr bool is_valid_payload_alignment(std::size_t alignment) noexcept
    {
        return alignment >= 1 && alignment <= kMaxPayloadAlignment && (alignment & (alignment - 1)) == 0;
    }

    /**
     *  @brief 检查 `count * element_size` 是否溢出
     */
    inline constexpr bool is_size_multiply_overflow(std::size_t count, std::size_t element_size) noexcept
    {
        return element_size != 0 && count > (static_cast<std::size_t>(-1) / element_size);
    }

    /**
     *  @brief 检查 `base + offset` 是否溢出
     */
    inline constexpr bool is_size_add_overflow(std::size_t base, std::size_t offset) noexcept
    {
        return base > static_cast<std::size_t>(-1) - offset;
    }

    /**
     *  @brief 把值向上取整到 2 的幂对齐；溢出时返回 false
     */
    inline constexpr bool align_up_checked(std::size_t value, std::size_t alignment, std::size_t& out) noexcept
    {
        if (!is_valid_payload_alignment(alignment))
        {
            return false;
        }
        const std::size_t mask = alignment - 1u;
        if (value > static_cast<std::size_t>(-1) - mask)
        {
            return false;
        }
        out = (value + mask) & ~mask;
        return true;
    }
} // namespace ID::Asset
