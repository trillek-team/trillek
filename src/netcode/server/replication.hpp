#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "netcode/messages.hpp"
#include "netcode/netcode_module.hpp"
#include "netcode/snapshot.hpp"
#include "netcode/stream.hpp"

namespace trillek::netcode {

// Server-local singleton: how the Server sends replicated state. Configuration.
struct ReplicationConfig {
	// A Snapshot send goes out every this many Ticks: 2 is 30 Hz at the 60 Hz Tick.
	std::uint32_t sendIntervalTicks{2};
	// How many sent states the Server keeps per Client. An acknowledgement older than the ring gets a Full Sync.
	std::uint32_t ringSize{32};
	// A Full Sync goes to each Client at least every this many Ticks whatever it acknowledged. 0 is off.
	std::uint32_t fullSyncIntervalTicks{0};
	// No Stream message is larger than this many bytes, nor than the transport's largest reliable message: a send
	// that would be is split across several.
	std::size_t streamMessageCap{64 * 1024};
};

// The Server's send side of Replication: it hands out Network Ids and turns the world's Replicated Components into
// the messages that carry them. It decides what to say, never to whom: the Server sends what this returns.
//
// An entity replicates once it has a Network Id, which it gets one of two ways. A level entity is bound: both worlds
// loaded it, so the Client only needs its id. Any other entity is spawned: the Client builds its own from a prefab.
class Replication {
public:
	// `world` needs NetcodeModule imported, and every Module that marks a Replicated Component imported before this
	// is built. It must outlive this.
	explicit Replication(flecs::world& world);

	// Gives a Network Id to every named entity under the world's level root, and takes their Replicated Components
	// as they stand for the level's Baseline. Call it once, straight after the level loads and before any Tick: a
	// Client that loads the same level already holds that state, so only what changes since ever travels.
	void BindLevel();

	// Gives `entity` a Network Id as a spawned instance of the prefab named `prefab`, and names it `<prefab>_<id>`.
	// Callable at any time: the Spawn goes to every Client already playing with the next send (TakeNewSpawns), and to
	// each that joins later in its Introduction.
	NetworkId Spawn(flecs::entity entity, std::string_view prefab);

	// The Spawn messages for the entities spawned since the last call, for every Client on the reliable lane ahead of
	// the next Stream send. A Client that already holds one, having just joined, ignores it.
	[[nodiscard]] std::vector<netcode::Spawn> TakeNewSpawns();

	// Gives `entity` a Network Id, bound by its path from the world's root, for an entity the Client builds at the same
	// path from state it is sent, such as a Device inside a placed Part. Callable at any time. The binding goes to
	// every Client after the Stream state that makes it build the entity, and before the entity's own
	// (TakeNewBindings).
	NetworkId Bind(flecs::entity entity);

	// The bindings made since the last call, for every Client on the reliable lane with the next Stream send.
	[[nodiscard]] std::vector<Binding> TakeNewBindings();

	// Every binding Bind made that is still live, for a joining Client's Stream Full Sync.
	[[nodiscard]] std::vector<Binding> AnyTimeBindings() const;

	// Stops replicating a spawned or Bind-bound entity that is about to be destroyed. Its Network Id is never used
	// again, and no Client joining later is sent it. Snapshot Replication tells each Client an entity with Snapshot
	// state is gone; a bound one without is destroyed on the Client by whatever state built it.
	void Forget(NetworkId id);

	// The entity `id` names, or a null entity.
	[[nodiscard]] flecs::entity Find(NetworkId id) const;

	// What a Client needs before any state makes sense, for the reliable lane right after its Welcome: the level's
	// bindings, then a Spawn for every spawned entity alive now.
	[[nodiscard]] std::vector<Message> Introduction() const;

	// The Spawn message for one spawned entity, for the Clients already playing when it appears.
	[[nodiscard]] netcode::Spawn SpawnMessage(NetworkId id) const;

	// Every replicated entity's Snapshot components as they stand, encoded once for every Client this send goes to.
	[[nodiscard]] EntityStates Capture() const;

	// The Baseline a Full Sync is computed against: empty for spawned entities and the level's state as it loaded
	// for level entities, which a Client holds already because it loaded the same level.
	[[nodiscard]] const EntityStates& LevelBaseline() const { return levelBaseline; }

	// Stream Replication for one Client: every change to a replicated entity's Stream components since `baseline`,
	// which this advances to the state now, with the components an entity has lost. Against an empty Baseline it is
	// that Client's Full Sync, every Stream component's full value. Entities that are gone leave the Baseline unsaid:
	// Snapshot Replication tells the Client they were destroyed.
	[[nodiscard]] std::vector<EntityState> StreamChanges(StreamBaseline& baseline) const;

	// The Delta Update `delta` as Snapshot messages under `header`, encoded for the unreliable lane and split so no
	// message is larger than `largestMessage` bytes, each carrying whole entities and numbered as parts of one send.
	// There is always at least one, so a send with nothing to say is still acknowledged. An entity too large to fit
	// a message alone is left out, with an error logged.
	[[nodiscard]] std::vector<std::vector<std::byte>>
	Pack(const SnapshotUpdate& header, std::vector<EntityState> delta, std::size_t largestMessage) const;

	// Stream changes as Stream messages for the reliable lane, in order, none larger than `largestMessage` bytes. An
	// entity's changes that don't fit one message are split by component, and a List Delta that doesn't fit alone at
	// entry boundaries (SplitStreamChange); applying the messages in order does what the changes say. A piece too large
	// to fit a message alone (one entry, or a value with no List Delta) is left out, with an error logged. Nothing to
	// say is no message.
	[[nodiscard]] std::vector<std::vector<std::byte>>
	PackStream(std::vector<EntityState> changes, std::size_t largestMessage) const;

	// `bindings` as Bindings messages for the reliable lane, none larger than `largestMessage` bytes. Nothing to say is
	// no message.
	[[nodiscard]] static std::vector<std::vector<std::byte>>
	PackBindings(const std::vector<Binding>& bindings, std::size_t largestMessage);

private:
	[[nodiscard]] NetworkId NextId();

	flecs::world& world;
	std::vector<ReplicatedComponent> snapshotComponents;
	std::vector<ReplicatedComponent> streamComponents;
	flecs::query<const NetworkId> replicated;
	std::uint32_t lastId = 0;
	std::vector<Binding> levelBindings;
	// Bind's live bindings' paths, and those no Client has been sent yet.
	std::map<NetworkId, std::string> anyTimeBindings;
	std::vector<Binding> newBindings;
	EntityStates levelBaseline;
	std::map<NetworkId, flecs::entity> entities;
	// Spawned entities' prefab names, and the spawns no Client has been sent yet.
	std::map<NetworkId, std::string> spawned;
	std::vector<NetworkId> newSpawns;
};

// Server-local singleton: the Server's Replication, for a Server Module that spawns or binds entities as it handles a
// Command, such as a placed Structure. Set by the Server once Replication is built; it outlives the world's Ticks.
struct ReplicationRef {
	Replication* replication{nullptr};
};

} // namespace trillek::netcode
