#pragma once

#include <optional>
#include <type_traits>
#include <utility>

#include "IDAsset/Core/AssetError.hpp"

/**
 *  无分配的结果封装：要么持有一个值，要么持有一个 `AssetError`。
 *
 *  - `operator bool` 表达成败（`error() == AssetError::None` 时为真）；
 *  - `value()` 只允许在成功时调用：对错误结果调用是调用方违约，行为未定义，本实现不抛异常；
 *  - 值类型 T 不可复制（例如 `AssetLease<T>`）时，`Result<T>` 的复制成员自动被删除、移动仍可用；
 *  - `Result<void>` 只携带成败与错误码，成功用 `Result<void>::success()` 构造。
 */

namespace ID::Asset
{
    template <typename T>
    class Result
    {
    public:
        Result(T value) noexcept(std::is_nothrow_move_constructible_v<T>)
            : m_value(std::move(value)),
              m_error(AssetError::None)
        {
        }

        Result(AssetError error) noexcept
            : m_value(std::nullopt),
              m_error(error)
        {
        }

        Result(const Result&) = default;
        Result& operator=(const Result&) = default;
        Result(Result&&) = default;
        Result& operator=(Result&&) = default;

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return m_error == AssetError::None;
        }

        [[nodiscard]] AssetError error() const noexcept
        {
            return m_error;
        }

        [[nodiscard]] T& value() & noexcept
        {
            return *m_value;
        }

        [[nodiscard]] const T& value() const& noexcept
        {
            return *m_value;
        }

        [[nodiscard]] T&& value() && noexcept
        {
            return std::move(*m_value);
        }

    private:
        std::optional<T>    m_value;
        AssetError          m_error = AssetError::None;
    };

    template <>
    class Result<void>
    {
    public:
        Result(AssetError error) noexcept
            : m_error(error)
        {
        }

        [[nodiscard]] static Result<void> success() noexcept
        {
            return Result<void>(AssetError::None);
        }

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return m_error == AssetError::None;
        }

        [[nodiscard]] AssetError error() const noexcept
        {
            return m_error;
        }

    private:
        AssetError  m_error = AssetError::None;
    };
} // namespace ID::Asset
