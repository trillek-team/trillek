#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include "netcode/netcode_module.hpp"

// The messages the netcode sends, as plain structs. encoding.hpp turns them into bytes and back.
namespace trillek::netcode {

// Bumped by hand whenever a message, a Replicated Component or the level changes in a way an older build can't
// follow. A Client and a Server must agree on it to play together.
inline constexpr std::uint32_t kProtocolVersion = 1;

// The Client's first message, on the reliable lane. An empty username asks the Server to assign one.
struct Hello {
	std::string username;
	std::uint32_t protocolVersion{kProtocolVersion};
};

// The Server's answer to a Hello it accepts, on the reliable lane. `username` is the one the Player holds, which the
// Server may have assigned, `avatar` names the Client's own Avatar, and `serverTick` is the Server's Tick as it
// answered.
struct Welcome {
	std::string username;
	NetworkId avatar;
	std::uint64_t serverTick{0};
};

// The Server's answer to a Hello it refuses, on the reliable lane, after which it closes the connection.
struct Reject {
	std::string reason;
};

// One level entity's Network Id. `path` is its place in the level: its names from the level's root, joined by '/'
// (`vidstand_a/computer`).
struct LevelBinding {
	std::string path;
	NetworkId id;
};

// Binds level entities, which both worlds loaded, to their Network Ids. On the reliable lane, after Welcome.
struct LevelBindings {
	std::vector<LevelBinding> bindings;
};

// Tells the Client to create an entity the Server spawned: its own instance of the prefab named `prefab`, known as
// `id`. On the reliable lane, so it arrives before any state the Client would have nowhere to put.
struct Spawn {
	NetworkId id;
	std::string prefab;
};

// One Replicated Component's value on an entity, as the encoding seam encoded it. A message carries the value, not
// its exact bytes: what arrives decodes to the same value but may be written differently.
struct ComponentState {
	std::string component;
	std::string value;

	[[nodiscard]] bool operator==(const ComponentState&) const = default;
};

// The Replicated Components of one entity that a message carries, whole.
struct EntityState {
	NetworkId id;
	std::vector<ComponentState> components;

	[[nodiscard]] bool operator==(const EntityState&) const = default;
};

// Snapshot Replication's message, on the unreliable lane: a Delta Update as of `serverTick`. One send may be split
// across several of these with the same Tick, each small enough for the transport and each carrying whole entities.
struct SnapshotUpdate {
	std::uint64_t serverTick{0};
	std::vector<EntityState> entities;
};

using Message = std::variant<Hello, Welcome, Reject, LevelBindings, Spawn, SnapshotUpdate>;

} // namespace trillek::netcode
