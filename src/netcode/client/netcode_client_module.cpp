#include "netcode/client/netcode_client_module.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "avatar/avatar_module.hpp"
#include "avatar/client/own_avatar.hpp"
#include "avatar/client/remote_avatar.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "netcode/client/interpolation.hpp"
#include "netcode/client/own_avatar_state.hpp"
#include "netcode/encoding.hpp"
#include "netcode/stream.hpp"

namespace trillek::netcode {

namespace {

flecs::entity LevelRoot(const flecs::world& world) {
	flecs::entity root;
	world.query_builder().with<levels::LevelRoot>().build().each([&](const flecs::entity entity) { root = entity; });
	return root;
}

// The level entity at `path`, its names from the level's root joined by '/', or a null entity.
flecs::entity LookUpInLevel(const flecs::world& world, const flecs::entity root, const std::string& path) {
	flecs::entity entity = root;
	std::size_t start = 0;
	while (entity && start <= path.size()) {
		const std::size_t end = std::min(path.find('/', start), path.size());
		entity = entity.lookup(path.substr(start, end - start).c_str());
		start = end + 1;
	}
	return entity;
}

void Apply(flecs::world& world, const LevelBindings& message) {
	const flecs::entity root = LevelRoot(world);
	auto& entities = world.get_mut<ReplicatedEntities>();
	for (const auto& [path, id] : message.bindings) {
		const flecs::entity entity = root ? LookUpInLevel(world, root, path) : flecs::entity{};
		if (!entity) {
			engine::ecs::Log(world).warn(
				"[Replication] The Server bound level entity '{}', which this Client's level doesn't have",
				path
			);
			continue;
		}
		entity.set<NetworkId>(id);
		entities.byId[id.value] = entity.id();
	}

	// The level as this Client loaded it is what a Full Sync's level entities are compared against on the Server.
	auto& history = world.get_mut<SnapshotHistory>();
	const auto snapshotComponents = FindReplicatedComponents<Snapshot>(world);
	for (const auto& [path, id] : message.bindings) {
		if (const flecs::entity entity = FindReplicated(world, id)) {
			history.levelBaseline[id] = CaptureEntity(world, entity, snapshotComponents);
		}
	}
	history.applied = history.levelBaseline;
	history.levelBound = true;
}

void Apply(flecs::world& world, const Bindings& message) {
	auto& entities = world.get_mut<ReplicatedEntities>();
	for (const auto& [path, id] : message.bindings) {
		const flecs::entity entity = world.lookup(path.c_str(), "/", "", false);
		if (!entity) {
			engine::ecs::Log(world).error(
				"[Replication] The Server bound '{}' as Network Id {}, an entity this Client doesn't hold",
				path,
				id.value
			);
			continue;
		}
		entity.set<NetworkId>(id);
		entities.byId[id.value] = entity.id();
	}
}

void Apply(flecs::world& world, const Spawn& spawn) {
	if (world.get<ReplicatedEntities>().byId.contains(spawn.id.value)) {
		return;
	}
	const flecs::entity prefab = world.lookup(spawn.prefab.c_str());
	if (!prefab || !prefab.has(flecs::Prefab)) {
		engine::ecs::Log(world).error(
			"[Replication] The Server spawned a '{}', a prefab this Client doesn't define",
			spawn.prefab
		);
		return;
	}
	const flecs::entity entity = world.entity().is_a(prefab);
	entity.set<NetworkId>(spawn.id);
	entity.set_name(std::format("{}_{}", spawn.prefab, spawn.id.value).c_str());
	world.get_mut<ReplicatedEntities>().byId[spawn.id.value] = entity.id();

	// The Welcome comes first on the reliable lane, and ServerConnection keeps it as it arrives, so it is here before
	// any Spawn: an Avatar spawned without one would be taken for a remote one and lose its character for good.
	const auto* welcome = world.try_get<Welcome>();
	if (welcome != nullptr && welcome->avatar == spawn.id) {
		avatar::MakeOwnAvatar(world, entity);
	}
	else if (entity.has<avatar::Avatar>()) {
		avatar::MakeRemoteAvatar(entity);
	}
}

const ComponentState* FindState(const std::vector<ComponentState>& components, const std::string& name) {
	const auto found = std::ranges::find(components, name, &ComponentState::component);
	return found == components.end() ? nullptr : &*found;
}

// Makes the world hold `state`, the Server's as of a whole send, writing only what differs from `applied`, and
// returns what it now holds.
EntityStates WriteSnapshot(
	flecs::world& world, const std::uint64_t serverTick, const EntityStates& state, const EntityStates& applied
) {
	auto& entities = world.get_mut<ReplicatedEntities>();
	EntityStates written;
	for (const auto& [id, components] : state) {
		const flecs::entity entity = FindReplicated(world, id);
		if (!entity) {
			continue;
		}
		written[id] = components;
		if (entity.has<movement::OwnAvatar>()) {
			ReceiveOwnAvatarState(
				world, entity, {.id = id, .components = components, .removed = {}, .destroyed = false}
			);
			continue;
		}
		const auto before = applied.find(id);
		EntityState changed{.id = id, .components = {}, .removed = {}, .destroyed = false};
		for (const auto& component : BufferInterpolatedState(world, entity, serverTick, components)) {
			const ComponentState* old = before == applied.end() ? nullptr : FindState(before->second, component.component);
			if (old == nullptr || old->value != component.value) {
				changed.components.push_back(component);
			}
		}
		WriteReplicatedState(world, entity, changed);
		if (before == applied.end()) {
			continue;
		}
		for (const auto& old : before->second) {
			const auto component = entities.components.find(old.component);
			if (FindState(components, old.component) == nullptr && component != entities.components.end()) {
				entity.remove(component->second);
			}
		}
	}
	for (const auto& [id, components] : applied) {
		if (state.contains(id)) {
			continue;
		}
		if (const flecs::entity entity = FindReplicated(world, id)) {
			entity.destruct();
		}
		entities.byId.erase(id.value);
	}
	return written;
}

void Apply(flecs::world& world, const SnapshotUpdate& update) {
	auto& history = world.get_mut<SnapshotHistory>();
	if (!history.levelBound) {
		return;
	}
	// The unreliable lane can deliver out of order: a send older than the newest applied is stale.
	if (history.newestServerTick && update.serverTick <= *history.newestServerTick) {
		return;
	}
	auto& parts = history.parts[update.serverTick];
	if (std::ranges::none_of(parts, [&](const SnapshotUpdate& held) { return held.part == update.part; })) {
		parts.push_back(update);
	}
	if (parts.size() < update.parts) {
		return;
	}

	std::vector<EntityState> delta;
	for (const auto& part : parts) {
		delta.insert(delta.end(), part.entities.begin(), part.entities.end());
	}
	history.parts.erase(history.parts.begin(), history.parts.upper_bound(update.serverTick));
	const EntityStates* baseline = &history.levelBaseline;
	if (update.baselineTick) {
		const auto found = history.received.find(*update.baselineTick);
		if (found == history.received.end()) {
			engine::ecs::Log(world).debug(
				"[Replication] Dropping the send of Server Tick {}: its Baseline, Tick {}, is gone",
				update.serverTick,
				*update.baselineTick
			);
			return;
		}
		baseline = &found->second;
	}

	EntityStates state = ApplyDelta(*baseline, delta);
	history.applied = WriteSnapshot(world, update.serverTick, state, history.applied);
	history.received[update.serverTick] = std::move(state);
	while (history.received.size() > history.capacity) {
		history.received.erase(history.received.begin());
	}
	history.newestServerTick = update.serverTick;
	history.lastInputCommand = update.lastInputCommand;
}

// Stream components are written as they arrive, every one in order. An entity the Client doesn't hold has been
// destroyed here already (Snapshot Replication can run ahead of the reliable lane), so what it carries is dropped.
void Apply(flecs::world& world, const StreamUpdate& update) {
	const engine::profiling::Zone zone{"Apply StreamUpdate"};
	const auto& components = world.get<ReplicatedEntities>().components;
	for (const auto& state : update.entities) {
		const flecs::entity entity = FindReplicated(world, state.id);
		if (!entity) {
			continue;
		}
		for (const auto& [name, value] : state.components) {
			const auto component = components.find(name);
			if (component == components.end()) {
				engine::ecs::Log(world).warn("[Replication] '{}' isn't a Replicated Component here", name);
				continue;
			}
			void* target = entity.ensure(component->second);
			if (const auto applied = ApplyStreamChange(world, component->second, target, value); !applied) {
				engine::ecs::Log(world).warn("[Replication] {}: {}", name, applied.error());
			}
			entity.modified(component->second);
		}
		for (const auto& name : state.removed) {
			if (const auto component = components.find(name); component != components.end()) {
				entity.remove(component->second);
			}
		}
	}
}

// The handshake's messages never reach the buffer.
void Apply(flecs::world&, const Hello&) {}
void Apply(flecs::world&, const Welcome&) {}
void Apply(flecs::world&, const Reject&) {}
// Nor do the Client's own.
void Apply(flecs::world&, const InputCommands&) {}
void Apply(flecs::world&, const ActionCommand&) {}

} // namespace

NetcodeClientModule::NetcodeClientModule(flecs::world& world) {
	world.import<NetcodeModule>();
	world.module<NetcodeClientModule>();

	world.component<ReceivedReplication>();
	world.component<ReplicatedEntities>();
	world.component<Welcome>()
		.member("username", &Welcome::username)
		.member("avatar", &Welcome::avatar)
		.member("serverTick", &Welcome::serverTick);
	world.component<OwnAvatarStateTaken>();
	world.component<SnapshotHistory>();
	world.component<OutgoingCommands>();
	world.component<ConnectionLost>().member("reason", &ConnectionLost::reason);
	// Not reflected: PlayMode is a uint8_t enum, which Flecs would serialize as 4 bytes.
	world.component<SessionPlayMode>();
	world.set<ReceivedReplication>({});
	world.set<ReplicatedEntities>({});
	world.set<SnapshotHistory>({});
	world.set<OutgoingCommands>({});

	// Immediate, with deferral suspended: a spawn must exist before the state behind it in the same batch is
	// written, so each message is applied to the world as it is read.
	world.system("ApplyReceivedReplication")
		.kind(flecs::OnLoad)
		.immediate()
		.run([](flecs::iter& it) {
			while (it.next()) {
			}
			flecs::world world = it.world();
			auto& received = world.get_mut<ReceivedReplication>();
			if (received.pending.empty()) {
				return;
			}
			const std::vector<Message> messages = std::exchange(received.pending, {});
			world.defer_suspend();
			for (const auto& message : messages) {
				std::visit([&world](const auto& body) { Apply(world, body); }, message);
			}
			world.defer_resume();
		})
		.add<engine::ecs::FixedStep>();
}

flecs::entity FindReplicated(const flecs::world& world, const NetworkId id) {
	const auto& entities = world.get<ReplicatedEntities>().byId;
	const auto found = entities.find(id.value);
	if (found == entities.end() || !world.is_alive(found->second)) {
		return {};
	}
	return world.entity(found->second);
}

void WriteReplicatedState(flecs::world& world, const flecs::entity entity, const EntityState& state) {
	const auto& components = world.get<ReplicatedEntities>().components;
	for (const auto& [name, value] : state.components) {
		const auto component = components.find(name);
		if (component == components.end()) {
			engine::ecs::Log(world).warn("[Replication] '{}' isn't a Replicated Component here", name);
			continue;
		}
		void* target = entity.ensure(component->second);
		if (const auto decoded = DecodeValue(world, component->second, target, value); !decoded) {
			engine::ecs::Log(world).warn("[Replication] {}", decoded.error());
			continue;
		}
		entity.modified(component->second);
	}
}

} // namespace trillek::netcode
