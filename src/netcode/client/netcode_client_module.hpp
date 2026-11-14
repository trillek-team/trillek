#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <flecs.h>

#include "netcode/messages.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::netcode {

// Client-local singleton: the Replication messages (bindings, spawns and Snapshot updates) that arrived and wait for
// the next Tick to start. ServerConnection fills it once per Frame; ApplyReceivedReplication empties it.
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
	// The Server Tick of the newest Snapshot update applied. An older one arriving late is dropped.
	std::uint64_t newestServerTick{0};
};

// Client Module: the apply side of Replication. Its ApplyReceivedReplication system runs first in every Tick and
// applies what ReceivedReplication holds, in the order it arrived, so a Tick never sees half an update:
// - LevelBindings give level entities, found by their path under the level's root, their Network Ids.
// - A Spawn instantiates this world's prefab of that name as `<prefab>_<id>`. The one the Welcome named becomes the
//   Client's own Avatar (avatar::MakeOwnAvatar).
// - A Snapshot update writes each entity's Replicated Components, except the own Avatar's, which go to Prediction
//   (prediction.hpp). State for a Network Id the Client can't place yet is skipped; the Server sends it again.
// Nothing else in a Client's world writes a Replicated Component from the wire.
class NetcodeClientModule {
public:
	explicit NetcodeClientModule(flecs::world& world);
};

// The Client's entity for `id`, or a null entity.
[[nodiscard]] flecs::entity FindReplicated(const flecs::world& world, NetworkId id);

// Writes the Replicated Components `state` carries onto `entity`. A component this world doesn't replicate, or a
// value that doesn't decode, is skipped with a warning.
void WriteReplicatedState(flecs::world& world, flecs::entity entity, const EntityState& state);

} // namespace trillek::netcode
