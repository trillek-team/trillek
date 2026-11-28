#include "netcode/server/replication.hpp"

#include <algorithm>
#include <format>
#include <ranges>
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
	newSpawns.push_back(id);
	return id;
}

std::vector<netcode::Spawn> Replication::TakeNewSpawns() {
	std::vector<netcode::Spawn> spawns;
	for (const NetworkId id : std::exchange(newSpawns, {})) {
		spawns.push_back(SpawnMessage(id));
	}
	return spawns;
}

NetworkId Replication::Bind(const flecs::entity entity) {
	const NetworkId id = NextId();
	entity.set<NetworkId>(id);
	entities[id] = entity;
	std::string path(entity.path("/", "").c_str());
	newBindings.push_back({.path = path, .id = id});
	anyTimeBindings[id] = std::move(path);
	return id;
}

std::vector<Binding> Replication::TakeNewBindings() { return std::exchange(newBindings, {}); }

std::vector<Binding> Replication::AnyTimeBindings() const {
	std::vector<Binding> bindings;
	for (const auto& [id, path] : anyTimeBindings) {
		bindings.push_back({.path = path, .id = id});
	}
	return bindings;
}

void Replication::Forget(const NetworkId id) {
	entities.erase(id);
	spawned.erase(id);
	std::erase(newSpawns, id);
	anyTimeBindings.erase(id);
	std::erase_if(newBindings, [&](const Binding& binding) { return binding.id == id; });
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
			engine::ecs::Log(world).error(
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

std::vector<std::vector<std::byte>>
Replication::PackStream(std::vector<EntityState> changes, const std::size_t largestMessage) const {
	const engine::profiling::Zone zone{"Replication::PackStream"};
	// A Stream message is its empty form plus each entity's part and the comma before it, so each part is measured
	// once, alone, rather than the message re-encoded as it grows.
	const std::size_t empty = EncodeMessage(StreamUpdate{}).size();
	const auto measure = [&](const EntityState& entity) {
		return EncodeMessage(StreamUpdate{{entity}}).size() - empty + 1;
	};
	const auto tooLarge = [&](const EntityState& entity, const std::size_t size) {
		engine::ecs::Log(world).error(
			"[Replication] Entity {} needs {} bytes of Stream state that can't be split, more than the largest Stream "
			"message ({}); it isn't sent",
			entity.id.value,
			size,
			largestMessage
		);
	};

	// Whole entities where they fit, else pieces of them, each with its size in a message.
	std::vector<std::pair<EntityState, std::size_t>> pieces;
	const auto addSized = [&](EntityState piece, const std::size_t size) {
		if (empty + size > largestMessage) {
			tooLarge(piece, size);
			return;
		}
		pieces.emplace_back(std::move(piece), size);
	};
	const auto add = [&](EntityState piece) {
		const std::size_t size = measure(piece);
		addSized(std::move(piece), size);
	};
	// A value whose text alone is past the cap is split without first being measured whole, since measuring encodes it
	// in full. The text and the message can differ a little in how they write a number, so one that would have fit
	// whole may still come out as a single piece, which says the same.
	const auto oversized = [&](const ComponentState& component) { return component.value.size() > largestMessage; };
	for (auto& change : changes) {
		if (std::ranges::none_of(change.components, oversized)) {
			if (const std::size_t size = measure(change); empty + size <= largestMessage) {
				pieces.emplace_back(std::move(change), size);
				continue;
			}
		}
		if (!change.removed.empty()) {
			add({.id = change.id, .components = {}, .removed = std::move(change.removed), .destroyed = false});
		}
		for (auto& [name, value] : change.components) {
			EntityState whole{.id = change.id, .components = {{.component = name, .value = value}}, .removed = {}};
			if (!oversized(whole.components.front()) && empty + measure(whole) <= largestMessage) {
				add(std::move(whole));
				continue;
			}
			const auto component = std::ranges::find(streamComponents, name, &ReplicatedComponent::name);
			if (component == streamComponents.end()) {
				tooLarge(whole, measure(whole));
				continue;
			}
			// What the message around the value costs, so the pieces are cut to what is left.
			const EntityState bare{.id = change.id, .components = {{.component = name, .value = "{}"}}, .removed = {}};
			const std::size_t wrapping = measure(bare) - 2;
			const std::size_t around = empty + wrapping;
			const std::size_t room = largestMessage > around ? largestMessage - around : 0;
			for (auto& [text, size] : SplitStreamChange(world, component->id, value, room)) {
				EntityState piece{.id = change.id, .components = {{.component = name, .value = std::move(text)}}, .removed = {}};
				// A piece that knows its size isn't encoded again to measure it.
				if (size) {
					addSized(std::move(piece), wrapping + *size);
				}
				else {
					add(std::move(piece));
				}
			}
		}
	}

	// Packed greedily, in order.
	std::vector<std::vector<std::byte>> messages;
	StreamUpdate update;
	std::size_t size = empty;
	for (auto& [piece, pieceSize] : pieces) {
		if (size + pieceSize > largestMessage && !update.entities.empty()) {
			messages.push_back(EncodeMessage(std::exchange(update, {})));
			size = empty;
		}
		update.entities.push_back(std::move(piece));
		size += pieceSize;
	}
	if (!update.entities.empty()) {
		messages.push_back(EncodeMessage(update));
	}
	return messages;
}

std::vector<std::vector<std::byte>>
Replication::PackBindings(const std::vector<Binding>& bindings, const std::size_t largestMessage) {
	// As PackStream: the empty message plus each binding and the comma before it, packed greedily. A binding is a path
	// and a number, so one always fits.
	const std::size_t empty = EncodeMessage(Bindings{}).size();
	std::vector<std::vector<std::byte>> messages;
	Bindings message;
	std::size_t size = empty;
	for (const auto& binding : bindings) {
		const std::size_t bindingSize = EncodeMessage(Bindings{{binding}}).size() - empty + 1;
		if (size + bindingSize > largestMessage && !message.bindings.empty()) {
			messages.push_back(EncodeMessage(std::exchange(message, {})));
			size = empty;
		}
		message.bindings.push_back(binding);
		size += bindingSize;
	}
	if (!message.bindings.empty()) {
		messages.push_back(EncodeMessage(message));
	}
	return messages;
}

std::vector<EntityState> Replication::StreamChanges(StreamBaseline& baseline) const {
	const engine::profiling::Zone zone{"Replication::StreamChanges"};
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
