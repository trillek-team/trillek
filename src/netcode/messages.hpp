#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "netcode/netcode_module.hpp"

// The messages the netcode sends, as plain structs. encoding.hpp turns them into bytes and back.
namespace trillek::netcode {

// Bumped by hand whenever a message, a Replicated Component or the level changes in a way an older build can't
// follow. A Client and a Server must agree on it to play together.
inline constexpr std::uint32_t kProtocolVersion = 10;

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

// One entity's Network Id, by its path: its names joined by '/', from the root its message says.
struct Binding {
	std::string path;
	NetworkId id;
};

// Binds level entities, which both worlds loaded, to their Network Ids, by their paths from the level's root
// (`bob/camera`). On the reliable lane, after Welcome.
struct LevelBindings {
	std::vector<Binding> bindings;
};

// Binds entities both worlds build at the same path after the level loaded, such as a Device inside a placed Part, by
// their paths from the world's root (`structure_12/p_3_0_-1/screen`). On the reliable lane, at any time: after the
// state that makes the Client build the entities, and before any Stream state of their own.
struct Bindings {
	std::vector<Binding> bindings;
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

// One entity's part of a Delta Update: the Replicated Components it gained or that changed, whole, and the names of
// those it lost. A destroyed entity carries nothing else. An entity the Baseline doesn't hold is created by its first
// one.
struct EntityState {
	NetworkId id;
	std::vector<ComponentState> components;
	std::vector<std::string> removed;
	bool destroyed{false};

	[[nodiscard]] bool operator==(const EntityState&) const = default;
};

// Snapshot Replication's message, on the unreliable lane: a Delta Update as of `serverTick` against the state the
// Client acknowledged at `baselineTick`, or a Full Sync when it names none. One send may be split across several of
// these, `part` 0 to `parts` - 1, sharing the Tick and the header, each small enough for the transport and each
// carrying whole entities. The Client acknowledges a Tick only once every part has arrived.
struct SnapshotUpdate {
	std::uint64_t serverTick{0};
	std::optional<std::uint64_t> baselineTick;
	std::uint32_t part{0};
	std::uint32_t parts{1};
	// For the recipient only: the number of the last Input Command the Server applied for its Player, if any.
	std::optional<std::uint64_t> lastInputCommand;
	std::vector<EntityState> entities;
};

// Stream Replication's message, on the reliable lane: what changed in the Stream components since the last one this
// Client was sent, or a Full Sync, the full value of every one, when it joins. Each component value is what its own
// delta says (StreamDelta), or the whole value for one with none. A Client applies every one in order, so none is
// skipped. Entities are created and destroyed by Snapshot Replication and spawns, never here.
struct StreamUpdate {
	std::vector<EntityState> entities;
};

// One Command as the encoding seam encoded it, stamped with the Client Tick it belongs to. `command` is its name in
// the Command registry (commands.hpp). A Command never names a Player: the Server knows whose it is from the
// connection it arrived on.
struct StampedCommand {
	std::uint64_t tick{0};
	std::string command;
	std::string value;

	[[nodiscard]] bool operator==(const StampedCommand&) const = default;
};

// The Client's unreliable message, once per Frame: every Input Command the Server hasn't yet said it applied, up to
// CommandConfig::redundancy of the newest and as many as fit the transport's largest unreliable message, and the
// acknowledgement, the Server Tick of the newest Snapshot send the Client received whole.
struct InputCommands {
	std::optional<std::uint64_t> acknowledged;
	std::vector<StampedCommand> commands;
};

// One Action Command, on the reliable lane, so it arrives exactly once and in order.
struct ActionCommand {
	StampedCommand command;
};

using Message =
	std::variant<
		Hello,
		Welcome,
		Reject,
		LevelBindings,
		Bindings,
		Spawn,
		SnapshotUpdate,
		StreamUpdate,
		InputCommands,
		ActionCommand>;

} // namespace trillek::netcode
