#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <flecs.h>

namespace trillek::netcode {

// The number the Server gives a replicated entity, which both worlds use to name it on the wire: a counter from 1,
// never reused within a Server's run. Only the netcode sets it, on the Server when it binds or spawns the entity and
// on the Client when that binding or spawn arrives. 0 names nothing.
struct NetworkId {
	std::uint32_t value{0};

	[[nodiscard]] auto operator<=>(const NetworkId&) const = default;
};

// The replication marker: a (Replicated, Snapshot) or (Replicated, Stream) pair on a component's own entity makes it
// a Replicated Component and says how it travels. A component without the pair is a Local Component and is never
// sent (ADR 0004). Add it where the component is registered, with MarkReplicated.
struct Replicated {};

// Snapshot Replication: unreliably, as Delta Updates against the state the Client last acknowledged.
struct Snapshot {};

// Stream Replication: reliably and in order, every change.
struct Stream {};

// The player_state trait: on a component's own entity, it says a Player Record keeps the component. When a named
// Player leaves, the Server writes each such component on their Avatar into their record, and puts it back on the
// fresh Avatar they get when they join again. Add it where the component is registered, with MarkPlayerState.
struct PlayerState {};

// A Replicated Component, or a component with the player_state trait, as the netcode found it in a world.
struct ReplicatedComponent {
	flecs::id_t id;
	// Its name on the wire (WireName).
	std::string name;
};

// A component's name on the wire: its path, which is the same in both worlds. Every name a message carries for a
// Replicated Component, or a Player Record for a player_state one, comes from here.
[[nodiscard]] std::string WireName(flecs::entity component);

// Flecs module for both worlds: registers the components and the trait above, the byte-buffer type the encoding seam sends as
// base64 (see encoding.hpp), and the Command registry with the session's Pause and Resume (see commands.hpp).
class NetcodeModule {
public:
	explicit NetcodeModule(flecs::world& world);
};

// Makes `Component` a Replicated Component that travels as `Mode` (Snapshot or Stream). The component must be
// reflected, since its values are encoded through Flecs reflection. Call it in a module constructor, after
// importing NetcodeModule.
template<typename Component, typename Mode>
void MarkReplicated(flecs::world& world) {
	world.component<Component>().template add<Replicated, Mode>();
}

// Gives `Component` the player_state trait. The component must be reflected, since a Player Record holds its value
// encoded through Flecs reflection. Call it in a module constructor, after importing NetcodeModule.
template<typename Component>
void MarkPlayerState(flecs::world& world) {
	world.component<Component>().template add<PlayerState>();
}

// Every component in `world` with the player_state trait, ordered by name.
[[nodiscard]] std::vector<ReplicatedComponent> FindPlayerStateComponents(const flecs::world& world);

// Every component in `world` marked (Replicated, mode), ordered by name.
[[nodiscard]] std::vector<ReplicatedComponent> FindReplicatedComponents(const flecs::world& world, flecs::id_t mode);

template<typename Mode>
[[nodiscard]] std::vector<ReplicatedComponent> FindReplicatedComponents(const flecs::world& world) {
	return FindReplicatedComponents(world, world.component<Mode>().id());
}

} // namespace trillek::netcode
