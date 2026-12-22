#pragma once

#include "IDGameWorldECS/Component/ComponentRegistry.hpp"

// 共享类型声明，不共享注册列表、顺序或 DLL 私有类型。
namespace Engine
{
    struct Position;
    struct Velocity;
}

namespace Plugin
{
    struct Mana;
}

// 演示可选的跨工具链名称；Position 和 Velocity 走默认的同工具链路径。
template <>
inline constexpr std::string_view
    ID::Common::type_registry_name<ID::GameWorldECS::ComponentTag, Plugin::Mana> = "example.components.Mana.v1";
