#include "building/structure.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <set>
#include <utility>

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include "building/orientation.hpp"
#include "building/part.hpp"
#include "building/wiring.hpp"
#include "engine/engine.hpp"
#include "netcode/encoding.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::building {

namespace {

using engine::spatial::Transform;

glm::quat YawRotation(const float yaw) { return glm::angleAxis(yaw, glm::vec3{0.0F, 1.0F, 0.0F}); }

// Puts `structure` where its pose says. Before any Part child is placed: a static body's place is fixed from its
// parent's when its own Transform is set.
void Pose(const flecs::entity structure, const StructurePose& pose) {
	const Transform wanted{.position = pose.origin, .rotation = {0.0F, pose.yaw, 0.0F}};
	const auto* current = structure.try_get<Transform>();
	if (current == nullptr || current->position != wanted.position || current->rotation != wanted.rotation
		|| current->scale != wanted.scale) {
		structure.set<Transform>(wanted);
	}
}

// The Part child for `entry`, spawned from its prefab, or a null entity when its Part type has none.
flecs::entity SpawnPart(const flecs::entity structure, const PartEntry& entry, const flecs::entity prefab) {
	const auto& type = prefab.get<PartType>();
	// Created, parented, then named, so the name is scoped under the Structure. Placed before the prefab's body comes
	// with `is_a`, so the body is built where it belongs.
	return structure.world()
		.entity()
		.child_of(structure)
		.set_name(PartName(entry.anchor).c_str())
		.set<Transform>({
			.position = PartCenter(entry.anchor, OrientedFootprint(type.footprint, entry.orientation)),
			.rotation = OrientationEuler(entry.orientation),
		})
		.is_a(prefab);
}

void Build(const flecs::entity structure, const StructurePose& pose, const PartList& list) {
	const flecs::world world = structure.world();
	Pose(structure, pose);

	std::map<std::string, flecs::entity> children;
	structure.children([&](const flecs::entity child) {
		if (child.has<PartType>()) {
			children.emplace(child.name().c_str(), child);
		}
	});

	CellMap cells;
	std::set<std::string> kept;
	for (const auto& entry : list.parts) {
		const flecs::entity prefab = FindPartPrefab(world, entry.type);
		if (!prefab) {
			engine::ecs::Log(world).error(
				"[Building] {} has a Part of type '{}', which has no Part prefab here; it isn't built",
				structure.path().c_str(),
				entry.type
			);
			continue;
		}
		std::string name = PartName(entry.anchor);
		flecs::entity part;
		const auto found = children.find(name);
		if (found != children.end() && found->second.has(flecs::IsA, prefab)
			&& found->second.get<Transform>().rotation == OrientationEuler(entry.orientation)) {
			part = found->second;
		}
		else {
			if (found != children.end()) {
				found->second.destruct();
				children.erase(found);
			}
			part = SpawnPart(structure, entry, prefab);
		}
		kept.insert(std::move(name));
		const Cell footprint = OrientedFootprint(prefab.get<PartType>().footprint, entry.orientation);
		ForEachCell(entry.anchor, footprint, [&](const Cell& cell) { cells.parts[cell] = part.id(); });
	}
	for (const auto& [name, child] : children) {
		if (!kept.contains(name)) {
			child.destruct();
		}
	}
	// In place where the prefab gave it one: adding a component would move the Structure out of a locked table.
	if (auto* map = structure.try_get_mut<CellMap>()) {
		*map = std::move(cells);
	}
	else {
		structure.set<CellMap>(std::move(cells));
	}
}

// The first entry of `structure`'s Part list that `match` accepts, or none.
// The anchor Cell a Part child is named by (PartName), or none when `name` is no such name.
std::optional<Cell> AnchorNamed(const std::string_view name) {
	Cell anchor;
	std::string_view rest = name;
	for (auto [prefix, value] : {std::pair{"p_", &anchor.x}, {"_", &anchor.y}, {"_", &anchor.z}}) {
		if (!rest.starts_with(prefix)) {
			return std::nullopt;
		}
		rest.remove_prefix(std::string_view(prefix).size());
		const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), *value);
		if (error != std::errc{}) {
			return std::nullopt;
		}
		rest.remove_prefix(static_cast<std::size_t>(end - rest.data()));
	}
	return rest.empty() ? std::optional{anchor} : std::nullopt;
}

} // namespace

glm::vec3 PartCenter(const Cell& anchor, const Cell& orientedFootprint) {
	return CellCenter(anchor) + (CellCenter(orientedFootprint) - glm::vec3{1.0F}) * 0.5F;
}

glm::vec3 GridToWorld(const StructurePose& pose, const glm::vec3 inGrid) {
	return pose.origin + YawRotation(pose.yaw) * inGrid;
}

glm::vec3 WorldToGrid(const StructurePose& pose, const glm::vec3 inWorld) {
	return glm::inverse(YawRotation(pose.yaw)) * (inWorld - pose.origin);
}

aim::Box PartBox(const StructurePose& pose, const Cell& anchor, const Cell& orientedFootprint) {
	return {
		.center = GridToWorld(pose, PartCenter(anchor, orientedFootprint)),
		.halfExtents = CellCenter(orientedFootprint) * 0.5F,
		.rotation = YawRotation(pose.yaw),
	};
}

std::string PartName(const Cell& anchor) { return std::format("p_{}_{}_{}", anchor.x, anchor.y, anchor.z); }

void BuildStructure(const flecs::entity structure) {
	const auto* pose = structure.try_get<StructurePose>();
	const auto* list = structure.try_get<PartList>();
	if (pose == nullptr || list == nullptr) {
		return;
	}
	// Each step in place, in order: a Part child's body is placed from the Structure's WorldTransform as the child's
	// Transform is set, and a Client looks a Device's binding up by path straight after the Part list is applied.
	flecs::world world = structure.world();
	const bool deferred = world.is_deferred();
	if (deferred) {
		world.defer_suspend();
	}
	Build(structure, *pose, *list);
	if (deferred) {
		world.defer_resume();
	}
}

flecs::entity FindPart(const flecs::entity structure, const Cell& anchor) {
	const flecs::entity part = structure.lookup(PartName(anchor).c_str());
	return part && part.has<PartType>() ? part : flecs::entity{};
}

flecs::world WorldOf(const flecs::world& stage) {
	return flecs::world(const_cast<ecs_world_t*>(ecs_get_world(stage.c_ptr())));
}

flecs::entity FindStructure(const flecs::world& stage, const netcode::NetworkId id) {
	const flecs::world world = WorldOf(stage);
	flecs::entity found;
	world.each(world.id<Structure>(), [&](const flecs::entity structure) {
		const auto* carried = structure.try_get<netcode::NetworkId>();
		if (!found && carried != nullptr && *carried == id && !structure.has(flecs::Prefab)) {
			found = structure;
		}
	});
	return found;
}

std::optional<PartEntry> FindEntry(const flecs::entity structure, const Cell& anchor) {
	const auto* list = structure ? structure.try_get<PartList>() : nullptr;
	if (list == nullptr) {
		return std::nullopt;
	}
	const auto found = std::ranges::find(list->parts, anchor, &PartEntry::anchor);
	return found != list->parts.end() ? std::optional{*found} : std::nullopt;
}

std::optional<PartEntry> EntryOf(const flecs::entity part) {
	if (!part || !part.has<PartType>()) {
		return std::nullopt;
	}
	// The name is read once rather than one built for every entry: a Structure can hold thousands of Parts.
	const auto anchor = AnchorNamed(part.name().c_str());
	return anchor ? FindEntry(part.parent(), *anchor) : std::nullopt;
}

std::optional<aim::Box> PartBoxOf(const flecs::entity part) {
	const auto entry = EntryOf(part);
	const flecs::entity structure = entry ? part.parent() : flecs::entity{};
	const auto* pose = structure ? structure.try_get<StructurePose>() : nullptr;
	const flecs::entity prefab = entry ? FindPartPrefab(WorldOf(part.world()), entry->type) : flecs::entity{};
	if (pose == nullptr || !prefab) {
		return std::nullopt;
	}
	return PartBox(*pose, entry->anchor, OrientedFootprint(prefab.get<PartType>().footprint, entry->orientation));
}

void RegisterStructures(flecs::world& world) {
	world.component<Structure>();
	world.component<StructurePose>().member("origin", &StructurePose::origin).member("yaw", &StructurePose::yaw);
	world.component<PartEntry>()
		.member("type", &PartEntry::type)
		.member("anchor", &PartEntry::anchor)
		.member("orientation", &PartEntry::orientation);
	netcode::RegisterVector<PartEntry>(world);
	world.component<PartList>().member("parts", &PartList::parts);
	world.component<CellMap>();
	netcode::MarkReplicated<StructurePose, netcode::Stream>(world);
	netcode::MarkReplicated<PartList, netcode::Stream>(world);
	netcode::MarkStreamList<PartList, PartEntry, &PartList::parts>(world);
	// A no-op in a world without the Framework's LevelModule. The `structure` prefab carries an empty CellMap, so
	// BuildStructure, which runs in an observer while the Structure's table is locked, only writes it in place.
	engine::level::RegisterComponentLoader(world, "structure", [](const flecs::entity e, const nlohmann::json&) {
		e.add<Structure>().set<CellMap>({}).set<WireList>({});
	});

	world.observer<const StructurePose, const PartList>("BuildStructure")
		.event(flecs::OnSet)
		.each([](const flecs::entity structure, const StructurePose&, const PartList&) { BuildStructure(structure); });
}

} // namespace trillek::building
