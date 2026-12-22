#pragma once

#include <cstdint>
#include <type_traits>

#include "IDHandle.hpp"

namespace ID::Physics::RigidBody
{
    class RigidBodyManager;

    // 低 24 位为槽号，高 40 位为跨管理器分配的代号。is_valid 仅排除哨兵；
    // 存活性由所属管理器的 contains 校验。不可持久化、不可跨模块重载使用。
    using RigidBodyUINT   = std::uint64_t;
    using RigidBodyHandle = Common::Handle<RigidBodyUINT, RigidBodyManager>;

    static_assert(sizeof(RigidBodyHandle) == sizeof(std::uint64_t));
    static_assert(std::is_trivially_copyable_v<RigidBodyHandle>, "RigidBodyHandle 必须可平凡复制，否则不能跨模块按值传递");
} // namespace ID::Physics::RigidBody
