#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <flecs.h>

#include "netcode/client/client_flags.hpp"
#include "netcode/commands.hpp"
#include "netcode/encoding.hpp"
#include "netcode/messages.hpp"
#include "netcode/netcode_module.hpp"
#include "netcode/snapshot.hpp"

namespace trillek::netcode {

// Client-local singleton: the Replication messages (bindings, spawns, Snapshot and Stream updates) that arrived and
// wait for the next Tick to start. ServerConnection fills it once per Frame; ApplyReceivedReplication empties it.
struct ReceivedReplication {
	std::vector<Message> pending;
};

// Client-local singleton: what the Client knows of the Server's entities.
struct ReplicatedEntities {
	// The Client's entity for each Network Id the Server has bound or spawned.
	std::unordered_map<std::uint32_t, flecs::entity_t> byId;
	// This world's Replicated Components by their name on the wire. The wire never names anything else into being
	// written.
	std::unordered_map<std::string, flecs::id_t> components;
};

// Client-local singleton: Snapshot Replication as the Client has received it. It rebuilds the Server's state from
// each send, against the Baseline the send names, and keeps the recent ones so the next Delta Update finds its
// Baseline. Reset per connection.
struct SnapshotHistory {
	// The level's state as this Client loaded it, which a Full Sync is a Delta Update against. Taken when the level's
	// bindings arrive.
	EntityStates levelBaseline;
	// Whether the bindings have arrived. Until they have, a Snapshot message is dropped unacknowledged: without the
	// level's Baseline the Client would rebuild a state with no level in it, and the next send would destroy the level.
	bool levelBound{false};
	// Parts of sends not yet whole, by Server Tick.
	std::map<std::uint64_t, std::vector<SnapshotUpdate>> parts;
	// Whole sends rebuilt, by Server Tick, the newest `capacity` kept.
	std::map<std::uint64_t, EntityStates> received;
	std::size_t capacity{32};
	// What this world holds now, as written from the newest send: the state the next one is compared against to find
	// what to write. An entity the Client couldn't place yet is left out, so it is written once it can be.
	EntityStates applied;
	// The acknowledgement: the Server Tick of the newest send received whole and applied. An older one arriving late
	// is dropped.
	std::optional<std::uint64_t> newestServerTick;
	// From that send's header: the number of the last Input Command the Server applied for this Client's Player.
	std::optional<std::uint64_t> lastInputCommand;
};

// Client-local singleton, set once the Client has lost its Server: it was refused, the connection couldn't be made,
// or the connection was lost (the Server quit, the host closed, a timeout). ServerConnection sets it; the Disconnected
// overlay shows it.
struct ConnectionLost {
	std::string reason;
};

// Client-local singleton, set while a Session runs: how the Client plays it. StartSession sets it before the
// connection is made and EndSession removes it. Only an Offline Session sends Pause and Resume, and the Pause menu's
// contents follow it. Connecting, `address` is the Server being joined, which the Connecting overlay shows.
struct SessionPlayMode {
	PlayMode mode{PlayMode::Offline};
	std::string address;
};

// Client-local singleton: Commands waiting to go to the Server. ServerConnection::Flush sends them once per Frame
// after the Frame's Ticks. Reset per connection.
struct OutgoingCommands {
	// Input Commands the Server hasn't said it applied, oldest first. Each Frame's message carries the newest of them.
	std::deque<StampedCommand> inputs;
	// Action Commands not yet sent.
	std::vector<StampedCommand> actions;
};

// Client Module: the apply side of Replication, and the outbox for Commands. Its ApplyReceivedReplication system runs
// first in every Tick and applies what ReceivedReplication holds, in the order it arrived, so a Tick never sees half
// an update:
// - LevelBindings give level entities, found by their path under the level's root, their Network Ids, and their
//   state as loaded becomes the Baseline for Full Syncs.
// - Bindings give entities this Client built after the level loaded, found by their path from the world's root, their
//   Network Ids. A path it doesn't hold is logged as an error and skipped.
// - A Spawn instantiates this world's prefab of that name as `<prefab>_<id>`. The Avatar the Welcome named becomes
//   the Client's own (avatar::MakeOwnAvatar), and any other a remote one (avatar::MakeRemoteAvatar).
// - A Snapshot message is held until every part of its send has arrived. The whole send is applied to the Baseline it
//   names, which rebuilds the Server's state as of its Tick, and whatever differs from what the world holds is
//   written: components set or removed, entities destroyed. The own Avatar's state isn't written after its first
//   (own_avatar_state.hpp); Prediction reconciles against it. Another entity's interpolated components go to its
//   InterpolationBuffer rather than straight onto it (interpolation.hpp). State for a Network Id the Client can't
//   place yet waits until it can. A send whose Baseline the Client no longer holds, or older than one applied, is
//   dropped, as is any that arrives ahead of the level's bindings (an unreliable message can overtake a reliable one).
// - A Stream message writes each Stream component it carries, applying its own delta when it has one (StreamDelta),
//   and removes those it names as lost.
// Nothing else in a Client's world writes a Replicated Component from the wire.
class NetcodeClientModule {
public:
	explicit NetcodeClientModule(flecs::world& world);
};

// The Client's entity for `id`, or a null entity.
[[nodiscard]] flecs::entity FindReplicated(const flecs::world& world, NetworkId id);

// Queues the Input Command for Client Tick `tick`, for the next Flush to send.
template<typename Command>
void QueueInputCommand(const flecs::world& world, const std::uint64_t tick, const Command& command) {
	world.get_mut<OutgoingCommands>().inputs.push_back(Stamp(world, tick, command));
}

// Queues an Action Command issued at Client Tick `tick` (the Tick counter as it was issued, so the Server applies it
// before that Tick's Input Command), for the next Flush to send.
template<typename Command>
void QueueActionCommand(const flecs::world& world, const std::uint64_t tick, const Command& command) {
	world.get_mut<OutgoingCommands>().actions.push_back(Stamp(world, tick, command));
}

// `Component`'s value in `components`, the encoded state of one entity, or none when it isn't there or doesn't decode.
// `Component` must be a Replicated Component of this world.
template<typename Component>
[[nodiscard]] std::optional<Component>
ReadReplicatedState(const flecs::world& world, const std::vector<ComponentState>& components) {
	const flecs::entity component = world.component<Component>();
	const std::string name = WireName(component);
	for (const auto& state : components) {
		if (state.component != name) {
			continue;
		}
		Component value{};
		if (!DecodeValue(world, component.id(), &value, state.value)) {
			return std::nullopt;
		}
		return value;
	}
	return std::nullopt;
}

// Writes the Replicated Components `state` carries onto `entity`. A component this world doesn't replicate, or a
// value that doesn't decode, is skipped with a warning.
void WriteReplicatedState(flecs::world& world, flecs::entity entity, const EntityState& state);

} // namespace trillek::netcode
