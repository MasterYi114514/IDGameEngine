#pragma once

#include "TypeRegistry.hpp"

namespace ID::GameWorldECS
{
    struct ComponentTag {};
    using ComponentRegistry = Common::TypeRegistry<ComponentTag>;
    using ComponentHandle = ComponentRegistry::TypeHandle;
} // namespace ID::GameWorldECS
