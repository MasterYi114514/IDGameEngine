#include "registries.hpp"

#ifdef _WIN32
#define PROBE_API extern "C" __declspec(dllexport)
#else
#define PROBE_API extern "C" __attribute__((visibility("default")))
#endif

using R = ID::GameWorldECS::ComponentRegistry;

#ifdef PLUGIN_REGISTRY
namespace Plugin { struct PrivateState {}; }

constexpr auto mana = R::append<Plugin::Mana>();
constexpr auto local = R::append<Plugin::PrivateState>();
constexpr auto position = R::append<Engine::Position>();

PROBE_API std::uint64_t plugin_position() { return position.get_id(); }
PROBE_API std::uint64_t plugin_mana() { return mana.get_id(); }
PROBE_API std::uint64_t plugin_private() { return local.get_id(); }
PROBE_API bool plugin_accepts_mana(std::uint64_t id)
{
    return R::Set<position, mana, local>::import_id(id) == mana;
}
#else
constexpr auto position = R::append<Engine::Position>();
constexpr auto velocity = R::append<Engine::Velocity>();

PROBE_API std::uint64_t engine_position() { return position.get_id(); }
PROBE_API bool engine_accepts(std::uint64_t id) { return R::Set<position, velocity>::import_id(id).is_valid(); }
#endif
