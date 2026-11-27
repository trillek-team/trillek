#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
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

// The interpolated trait: on a Snapshot component's own entity, it says a Client shows the component on a remote
// entity by Interpolation between the states it received, at the Playback Clock's time, rather than taking each state
// as it arrives (netcode/client/interpolation.hpp). Add it where the component is registered, with MarkInterpolated.
// A trait holding a function rather than plain data, because only the Module that owns a component knows how to blend
// it (an angle turns the short way round), while the Client blends any interpolated component without knowing its
// type. Not reflected, since a function can't be.
struct Interpolated {
	// Writes the value `t` (0 to 1) of the way from the value at `from` to the one at `to` into `out`. All three are
	// the component's type.
	void (*blend)(const void* from, const void* to, float t, void* out){nullptr};
};

// The stream_delta trait: on a Stream component's own entity, it says the component travels as its own delta, which
// the Module that owns it writes, rather than whole. For a component whose whole value is wasteful to send on every
// change, such as a Screen's buffers. A trait holding functions, like Interpolated, so the netcode sends and applies
// the delta without knowing the type. Not reflected, since a function can't be.
struct StreamDelta {
	// Writes what turns the value at `baseline` into the one at `current` as JSON text, or the full value when
	// `baseline` is null (a Full Sync). None when nothing changed that a Client needs, so nothing is sent.
	std::optional<std::string> (*encode)(const void* baseline, const void* current){nullptr};
	// Applies what `encode` wrote to the value at `value`. An error for text it can't read; the value may then be
	// partly written.
	std::expected<void, std::string> (*apply)(void* value, std::string_view delta){nullptr};
};

// The stream_list trait: on a Stream component's own entity, it says the component is a list of entries and travels
// as a List Delta, the entries removed and added since the Client's Baseline, so an edit costs one entry on the wire
// and a send of any size splits at entry boundaries. A Full Sync is the delta from empty. Entries are compared by `==`,
// which must agree with their encoding, so a list holds no two equal entries, and its order isn't replicated: a Client
// holds the same entries, added ones last. Add it where the component is registered, with MarkStreamList; a component has this trait or
// stream_delta, never both. Not reflected, since a function can't be.
struct StreamList {
	// The entries' type, which must be reflected.
	flecs::id_t entry{0};
	std::size_t (*size)(const void* list){nullptr};
	const void* (*at)(const void* list, std::size_t index){nullptr};
	// Appends a copy of the entry at `entry`.
	void (*append)(void* list, const void* entry){nullptr};
	void (*erase)(void* list, std::size_t index){nullptr};
	// Whether two entries are equal: the Server compares a list against the copy it last sent with it, and a Client
	// finds a removed entry with it, rather than encoding every entry.
	bool (*equal)(const void* a, const void* b){nullptr};
	// A copy of the list, which the Server keeps as what a Client holds.
	std::shared_ptr<const void> (*copy)(const void* list){nullptr};
};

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

// Gives `Component`, a Snapshot Replicated Component, the interpolated trait, blending two of its values with
// `blend`. A Client buffers its states as bytes, so it must be trivially copyable. Call it in a module constructor,
// after importing NetcodeModule.
template<typename Component, auto blend>
void MarkInterpolated(flecs::world& world) {
	static_assert(std::is_trivially_copyable_v<Component>, "a Client buffers interpolated states as bytes");
	static_assert(std::is_invocable_r_v<Component, decltype(blend), const Component&, const Component&, float>);
	world.component<Component>().template set<Interpolated>({
		.blend =
			[](const void* from, const void* to, const float t, void* out) {
				*static_cast<Component*>(out) =
					blend(*static_cast<const Component*>(from), *static_cast<const Component*>(to), t);
			},
	});
}

// Gives `Component`, a Stream Replicated Component, the stream_delta trait: `encode` writes its delta and `apply`
// applies one (see StreamDelta). The Server holds what it last sent each Client as bytes, so it must be trivially
// copyable. Call it in a module constructor, after importing NetcodeModule.
template<typename Component, auto encode, auto apply>
void MarkStreamDelta(flecs::world& world) {
	static_assert(std::is_trivially_copyable_v<Component>, "the Server holds each Client's Baseline as bytes");
	static_assert(std::is_invocable_r_v<
				  std::optional<std::string>,
				  decltype(encode),
				  const Component*,
				  const Component&>);
	static_assert(std::is_invocable_r_v<std::expected<void, std::string>, decltype(apply), Component&, std::string_view>);
	world.component<Component>().template set<StreamDelta>({
		.encode = [](const void* baseline, const void* current
				  ) { return encode(static_cast<const Component*>(baseline), *static_cast<const Component*>(current)); },
		.apply = [](void* value, const std::string_view delta) { return apply(*static_cast<Component*>(value), delta); },
	});
}

// Gives `Component`, a Stream Replicated Component, the stream_list trait for its list `entries` of `Entry`, a
// reflected type whose `==` agrees with its encoding. Call it in a module constructor, after importing NetcodeModule.
template<typename Component, typename Entry, std::vector<Entry> Component::*entries>
	requires std::equality_comparable<Entry> && std::copy_constructible<Component>
void MarkStreamList(flecs::world& world) {
	world.component<Component>().template set<StreamList>({
		.entry = world.component<Entry>().id(),
		.size = [](const void* list) { return (static_cast<const Component*>(list)->*entries).size(); },
		.at = [](const void* list, const std::size_t index
			  ) -> const void* { return &(static_cast<const Component*>(list)->*entries)[index]; },
		.append =
			[](void* list, const void* entry) {
				(static_cast<Component*>(list)->*entries).push_back(*static_cast<const Entry*>(entry));
			},
		.erase =
			[](void* list, const std::size_t index) {
				auto& vector = static_cast<Component*>(list)->*entries;
				vector.erase(vector.begin() + static_cast<std::ptrdiff_t>(index));
			},
		.equal = [](const void* a,
					const void* b) { return *static_cast<const Entry*>(a) == *static_cast<const Entry*>(b); },
		.copy = [](const void* list) -> std::shared_ptr<const void> {
			return std::make_shared<const Component>(*static_cast<const Component*>(list));
		},
	});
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
