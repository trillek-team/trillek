#include "netcode/client/netcode_client_module.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "avatar/client/own_avatar.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "netcode/client/prediction.hpp"
#include "netcode/encoding.hpp"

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
			engine::ecs::WorldLog(world).warn(
				"[Replication] The Server bound level entity '{}', which this Client's level doesn't have",
				path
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
		engine::ecs::WorldLog(world).error(
			"[Replication] The Server spawned a '{}', a prefab this Client doesn't define",
			spawn.prefab
		);
		return;
	}
	const flecs::entity entity = world.entity().is_a(prefab);
	entity.set<NetworkId>(spawn.id);
	entity.set_name(std::format("{}_{}", spawn.prefab, spawn.id.value).c_str());
	world.get_mut<ReplicatedEntities>().byId[spawn.id.value] = entity.id();

	const auto* welcome = world.try_get<Welcome>();
	if (welcome != nullptr && welcome->avatar == spawn.id) {
		avatar::MakeOwnAvatar(world, entity);
	}
}

void Apply(flecs::world& world, const SnapshotUpdate& update) {
	auto& entities = world.get_mut<ReplicatedEntities>();
	// The unreliable lane can deliver out of order. Messages of one send share a Tick, so only older ones go.
	if (update.serverTick < entities.newestServerTick) {
		return;
	}
	entities.newestServerTick = update.serverTick;
	for (const auto& state : update.entities) {
		const flecs::entity entity = FindReplicated(world, state.id);
		if (!entity) {
			continue;
		}
		if (entity.has<movement::OwnAvatar>()) {
			ReceiveOwnAvatarState(world, entity, state);
		}
		else {
			WriteReplicatedState(world, entity, state);
		}
	}
}

// The handshake's messages never reach the buffer.
void Apply(flecs::world&, const Hello&) {}
void Apply(flecs::world&, const Welcome&) {}
void Apply(flecs::world&, const Reject&) {}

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
	world.set<ReceivedReplication>({});
	world.set<ReplicatedEntities>({});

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
			engine::ecs::WorldLog(world).warn("[Replication] '{}' isn't a Replicated Component here", name);
			continue;
		}
		void* target = entity.ensure(component->second);
		if (const auto decoded = DecodeValue(world, component->second, target, value); !decoded) {
			engine::ecs::WorldLog(world).warn("[Replication] {}", decoded.error());
			continue;
		}
		entity.modified(component->second);
	}
}

} // namespace trillek::netcode
