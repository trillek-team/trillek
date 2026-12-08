#include "building/part_state.hpp"
#include "engine/ecs/opaque_containers.hpp"

#include <algorithm>
#include <map>
#include <utility>

#include "building/part.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "netcode/encoding.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::building {

namespace {

// The world's state kinds by name. A Local singleton, not reflected: its kinds are functions.
struct PartStateKinds {
	std::map<std::string, PartStateKind, std::less<>> kinds;
};

// A Part child whose state changed, with what to apply to it.
struct Changed {
	flecs::entity_t part{0};
	std::string payload;
};

} // namespace

void RegisterPartStateKind(flecs::world& world, std::string name, PartStateKind kind) {
	world.get_mut<PartStateKinds>().kinds.insert_or_assign(std::move(name), std::move(kind));
}

const PartStateKind* FindPartStateKind(const flecs::world& world, const std::string_view name) {
	const auto* registry = world.try_get<PartStateKinds>();
	if (registry == nullptr) {
		return nullptr;
	}
	const auto found = registry->kinds.find(name);
	return found != registry->kinds.end() ? &found->second : nullptr;
}

const PartStateKind* StateKindOf(const flecs::world& world, const std::string_view type) {
	const flecs::entity prefab = FindPartPrefab(world, type);
	return prefab ? FindPartStateKind(world, prefab.get<PartType>().state) : nullptr;
}

PartStateEntry* FindStateEntry(std::vector<PartStateEntry>& entries, const Cell& anchor) {
	const auto found = std::ranges::find(entries, anchor, &PartStateEntry::anchor);
	return found != entries.end() ? &*found : nullptr;
}

const PartStateEntry* FindStateEntry(const std::vector<PartStateEntry>& entries, const Cell& anchor) {
	const auto found = std::ranges::find(entries, anchor, &PartStateEntry::anchor);
	return found != entries.end() ? &*found : nullptr;
}

std::optional<PartStateEntry> FindPartState(const flecs::entity structure, const Cell& anchor) {
	const auto* states = structure ? structure.try_get<PartStates>() : nullptr;
	const auto* found = states != nullptr ? FindStateEntry(states->entries, anchor) : nullptr;
	return found != nullptr ? std::optional{*found} : std::nullopt;
}

void ApplyPartStates(const flecs::entity structure) {
	const auto* states = structure.try_get<PartStates>();
	auto* cells = structure.try_get_mut<CellMap>();
	if (states == nullptr || cells == nullptr) {
		return;
	}
	// Recorded first and applied after: apply sets components on the Part children, which runs observers, so no
	// pointer into the Structure's storage is held across it. Only entries are looked up, so a state change costs its
	// entries, not the Structure's Parts.
	std::vector<Changed> changed;
	for (const PartStateEntry& entry : states->entries) {
		const auto built = cells->built.find(entry.anchor);
		if (built == cells->built.end() || built->second.state == entry.payload) {
			continue;
		}
		built->second.state = entry.payload;
		changed.push_back({.part = built->second.entity, .payload = entry.payload});
	}
	if (changed.empty()) {
		return;
	}

	flecs::world world = structure.world();
	const bool deferred = world.is_deferred();
	if (deferred) {
		world.defer_suspend();
	}
	for (const auto& [id, payload] : changed) {
		if (!world.is_alive(id)) {
			continue;
		}
		const flecs::entity part = world.entity(id);
		const std::string& kindName = part.get<PartType>().state;
		const PartStateKind* kind = FindPartStateKind(world, kindName);
		if (kind == nullptr) {
			engine::ecs::Log(world).error(
				"[Building] {} has state {} but its Part type's kind '{}' isn't registered; it isn't applied",
				part.path().c_str(),
				payload,
				kindName
			);
			continue;
		}
		kind->apply(part, payload);
	}
	if (deferred) {
		world.defer_resume();
	}
}

void RegisterPartStates(flecs::world& world) {
	world.component<PartStateKinds>();
	world.set<PartStateKinds>({});
	world.component<PartStateEntry>()
		.member("anchor", &PartStateEntry::anchor)
		.member("payload", &PartStateEntry::payload);
	engine::ecs::RegisterVector<PartStateEntry>(world);
	world.component<PartStates>().member("entries", &PartStates::entries);
	netcode::MarkReplicated<PartStates, netcode::Stream>(world);
	netcode::MarkStreamList<PartStates, PartStateEntry, &PartStates::entries>(world);

	world.observer<const PartStates>("ApplyPartStates")
		.event(flecs::OnSet)
		.each([](const flecs::entity structure, const PartStates&) { ApplyPartStates(structure); });
}

} // namespace trillek::building
