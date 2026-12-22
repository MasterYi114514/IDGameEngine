#include "registries.hpp"

extern "C" std::uint64_t engine_position();
extern "C" bool engine_accepts(std::uint64_t);
extern "C" std::uint64_t plugin_position();
extern "C" std::uint64_t plugin_mana();
extern "C" std::uint64_t plugin_private();
extern "C" bool plugin_accepts_mana(std::uint64_t);

namespace Game
{
    struct Health {};
    struct EventTag {};
}

using R = ID::GameWorldECS::ComponentRegistry;
using Events = ID::Common::TypeRegistry<Game::EventTag>;

static_assert(std::same_as<decltype(R::append<Game::Health>()), ID::GameWorldECS::ComponentHandle>);
static_assert(sizeof(R::TypeHandle) == sizeof(std::uint64_t));
static_assert(std::is_trivially_copyable_v<R::TypeHandle>);
static_assert(!std::same_as<R::TypeHandle, Events::TypeHandle>);
static_assert(Events::Set<>::type_count == 0 && !Events::Set<>::contains({}));

template <std::size_t> struct Entry;
template <std::size_t... I>
auto wide_registry(std::index_sequence<I...>) -> Events::Append<Entry<I>...>;
using Wide = decltype(wide_registry(std::make_index_sequence<130>{}));
using Boundary = Wide::Set<Events::append<Entry<63>>(), Events::id<Entry<64>>, Events::append<Entry<129>>()>;
static_assert(Boundary::signature == Wide::Mask{1ULL << 63, 1, 2});
static_assert(Wide::id<Entry<64>> == Events::id<Entry<64>>);

int main()
{
    // 都是局部值，调用顺序与两个 DLL 均不同。
    constexpr auto health = R::append<Game::Health>();
    constexpr ID::GameWorldECS::ComponentHandle position = R::append<Engine::Position>();
    constexpr auto mana = R::append<Plugin::Mana>();
    auto velocity = R::append<Engine::Velocity>();
    using Player = R::Set<health, position>;
    using Shared = Player::With<Plugin::Mana>;
    static_assert(std::same_as<R::TypeOf<position>, Engine::Position>);
    static_assert(std::same_as<R::TypeOf<health>, Game::Health>);
    static_assert(std::same_as<Player, R::SetOf<Engine::Position, Game::Health>>);
    static_assert(std::same_as<Player::Without<Game::Health>::With<Game::Health>, Player>);
    static_assert(std::same_as<Shared::Without<Plugin::Mana>, Player>);
    static_assert(std::same_as<Player::TypeAt<0>, R::TypeOf<Player::handles[0]>>);
    static_assert(Player::type_count == 2 && Player::has<Game::Health> && !Player::has<Plugin::Mana>);
    static_assert(position == R::append<Engine::Position>() && position != health && position.is_valid());
    static_assert(!Shared::import_id(R::TypeHandle{}.get_id()).is_valid());

    if (engine_position() != position.get_id() || plugin_position() != position.get_id()) return 1;
    if (!engine_accepts(velocity.get_id()) || engine_accepts(health.get_id())) return 2;
    if (Shared::import_id(plugin_mana()) != mana || !plugin_accepts_mana(mana.get_id())) return 3;
    if (Shared::import_id(plugin_private()).is_valid()) return 4;
    return 0;
}
