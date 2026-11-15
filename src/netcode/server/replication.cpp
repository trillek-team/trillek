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

// Part numbers as wide as any send will have, so a message packed with them only shrinks when the real ones go in.
constexpr std::uint32_t kWidestPartNumber = 9999;

} // namespace

Replication::Replication(flecs::world& world) :
		world(world),
		snapshotComponents(FindReplicatedComponents<Snapshot>(world)),
		streamComponents(FindReplicatedComponents<Stream>(world)),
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

std::vector<std::vector<std::byte>> Replication::Pack(
	const SnapshotUpdate& header, std::vector<EntityState> delta, const std::size_t largestMessage
) const {
	std::vector<SnapshotUpdate> parts;
	SnapshotUpdate update = header;
	update.part = kWidestPartNumber;
	update.parts = kWidestPartNumber;
	update.entities.clear();
	const auto flush = [&] {
		parts.push_back(update);
		update.entities.clear();
	};

	for (auto& entity : delta) {
		// Whole entities, packed greedily: when this one doesn't fit, the message so far goes and it starts the next.
		update.entities.push_back(std::move(entity));
		std::size_t size = EncodeMessage(update).size();
		if (size > largestMessage && update.entities.size() > 1) {
			EntityState last = std::move(update.entities.back());
			update.entities.pop_back();
			flush();
			update.entities.push_back(std::move(last));
			size = EncodeMessage(update).size();
		}
		if (size > largestMessage) {
			engine::ecs::WorldLog(world).error(
				"[Replication] Entity {} needs {} bytes, more than the transport's largest unreliable message ({}); "
				"its state isn't sent",
				update.entities.back().id.value,
				size,
				largestMessage
			);
			update.entities.pop_back();
		}
	}
	if (!update.entities.empty() || parts.empty()) {
		flush();
	}

	std::vector<std::vector<std::byte>> messages;
	for (std::size_t i = 0; i < parts.size(); ++i) {
		parts[i].part = static_cast<std::uint32_t>(i);
		parts[i].parts = static_cast<std::uint32_t>(parts.size());
		messages.push_back(EncodeMessage(parts[i]));
	}
	return messages;
}

std::vector<EntityState> Replication::StreamChanges(StreamBaseline& baseline) const {
	std::vector<EntityState> changes;
	StreamBaseline now;
	replicated.each([&](const flecs::entity entity, const NetworkId& id) {
		EntityState change{.id = id, .components = {}, .removed = {}, .destroyed = false};
		auto& held = baseline[id];
		auto& kept = now[id];
		for (const auto& [component, name] : streamComponents) {
			const void* value = entity.try_get(component);
			if (value == nullptr) {
				if (held.contains(name)) {
					change.removed.push_back(name);
				}
				continue;
			}
			std::optional<StreamHeld> was;
			if (const auto found = held.find(name); found != held.end()) {
				was = std::move(found->second);
			}
			if (auto encoded = EncodeStreamChange(world, component, value, was)) {
				change.components.push_back({.component = name, .value = std::move(*encoded)});
			}
			kept[name] = std::move(*was);
		}
		if (kept.empty()) {
			now.erase(id);
		}
		if (!change.components.empty() || !change.removed.empty()) {
			changes.push_back(std::move(change));
		}
	});
	baseline = std::move(now);
	return changes;
}

NetworkId Replication::NextId() { return {++lastId}; }

EntityStates Replication::Capture() const {
	EntityStates states;
	replicated.each([&](const flecs::entity entity, const NetworkId& id) {
		// Held even with none, so an entity leaves the state only when it is destroyed.
		states.emplace(id, CaptureEntity(world, entity, snapshotComponents));
	});
	return states;
}

} // namespace trillek::netcode
