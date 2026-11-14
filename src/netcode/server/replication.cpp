#include "netcode/server/replication.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "netcode/encoding.hpp"

namespace trillek::netcode {

namespace {

struct LevelEntity {
	std::string path;
	flecs::entity entity;
};

// Every named entity below `parent`, with its path from the level's root. An unnamed entity has no place in the
// level a Client could find, so it and its children are left out.
void CollectLevelEntities(const flecs::entity parent, const std::string& parentPath, std::vector<LevelEntity>& found) {
	parent.children([&](const flecs::entity child) {
		const char* name = child.name().c_str();
		if (name == nullptr || *name == '\0') {
			return;
		}
		std::string path = parentPath.empty() ? std::string(name) : parentPath + "/" + name;
		found.push_back({.path = path, .entity = child});
		CollectLevelEntities(child, path, found);
	});
}

flecs::entity LevelRoot(const flecs::world& world) {
	flecs::entity root;
	world.query_builder().with<levels::LevelRoot>().build().each([&](const flecs::entity entity) { root = entity; });
	return root;
}

// The components of `current` that `baseline` doesn't hold with the same bytes.
std::vector<ComponentState>
ChangedComponents(const std::vector<ComponentState>& current, const std::vector<ComponentState>* baseline) {
	if (baseline == nullptr) {
		return current;
	}
	std::vector<ComponentState> changed;
	for (const auto& state : current) {
		if (std::ranges::find(*baseline, state) == baseline->end()) {
			changed.push_back(state);
		}
	}
	return changed;
}

} // namespace

Replication::Replication(flecs::world& world) :
		world(world),
		snapshotComponents(FindReplicatedComponents<Snapshot>(world)),
		replicated(world.query<const NetworkId>()) {}

void Replication::BindLevel() {
	const flecs::entity root = LevelRoot(world);
	if (!root) {
		return;
	}
	std::vector<LevelEntity> found;
	CollectLevelEntities(root, "", found);
	// By path, so a level's ids are the same from one run to the next.
	std::ranges::sort(found, {}, &LevelEntity::path);
	for (const auto& [path, entity] : found) {
		const NetworkId id = NextId();
		entity.set<NetworkId>(id);
		entities[id] = entity;
		levelBindings.push_back({.path = path, .id = id});
	}
	levelBaseline = Capture();
}

NetworkId Replication::Spawn(const flecs::entity entity, const std::string_view prefab) {
	const NetworkId id = NextId();
	entity.set<NetworkId>(id);
	entity.set_name(std::format("{}_{}", prefab, id.value).c_str());
	entities[id] = entity;
	spawned[id] = std::string(prefab);
	return id;
}

void Replication::Forget(const NetworkId id) {
	entities.erase(id);
	spawned.erase(id);
}

flecs::entity Replication::Find(const NetworkId id) const {
	const auto found = entities.find(id);
	return found == entities.end() ? flecs::entity{} : found->second;
}

std::vector<Message> Replication::Introduction() const {
	std::vector<Message> messages;
	messages.emplace_back(LevelBindings{levelBindings});
	for (const auto& [id, prefab] : spawned) {
		messages.emplace_back(netcode::Spawn{.id = id, .prefab = prefab});
	}
	return messages;
}

netcode::Spawn Replication::SpawnMessage(const NetworkId id) const { return {.id = id, .prefab = spawned.at(id)}; }

std::vector<std::vector<std::byte>>
Replication::FullSync(const std::uint64_t serverTick, const std::size_t largestMessage) const {
	std::vector<std::vector<std::byte>> messages;
	SnapshotUpdate update{.serverTick = serverTick, .entities = {}};
	std::vector<std::byte> encoded;
	const auto flush = [&] {
		if (!update.entities.empty()) {
			messages.push_back(std::move(encoded));
			update.entities.clear();
		}
	};

	for (const auto& [id, components] : Capture()) {
		const auto baseline = levelBaseline.find(id);
		auto changed = ChangedComponents(components, baseline == levelBaseline.end() ? nullptr : &baseline->second);
		if (changed.empty()) {
			continue;
		}
		// Whole entities, packed greedily: when this one doesn't fit, the message so far goes and it starts the next.
		update.entities.push_back({.id = id, .components = std::move(changed)});
		auto grown = EncodeMessage(update);
		if (grown.size() > largestMessage && update.entities.size() > 1) {
			EntityState entity = std::move(update.entities.back());
			update.entities.pop_back();
			flush();
			update.entities.push_back(std::move(entity));
			grown = EncodeMessage(update);
		}
		if (grown.size() > largestMessage) {
			engine::ecs::WorldLog(world).error(
				"[Replication] Entity {} needs {} bytes, more than the transport's largest unreliable message ({}); "
				"its state isn't sent",
				id.value,
				grown.size(),
				largestMessage
			);
			update.entities.pop_back();
			continue;
		}
		encoded = std::move(grown);
	}
	flush();
	return messages;
}

NetworkId Replication::NextId() { return {++lastId}; }

Replication::EntityStates Replication::Capture() const {
	EntityStates states;
	replicated.each([&](const flecs::entity entity, const NetworkId& id) {
		std::vector<ComponentState> components;
		for (const auto& [component, name] : snapshotComponents) {
			if (const void* value = entity.try_get(component)) {
				components.push_back({.component = name, .value = EncodeValue(world, component, value)});
			}
		}
		if (!components.empty()) {
			states.emplace(id, std::move(components));
		}
	});
	return states;
}

} // namespace trillek::netcode
