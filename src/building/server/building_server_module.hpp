#pragma once

#include <cstdint>
#include <optional>

#include <flecs.h>

#include "building/part_state.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"

namespace trillek::building {

// Server Module for building: handles PlaceRoot. A Command CheckPlaceRoot accepts starts a Structure: an instance of
// the `structure` prefab, spawned through Replication (ReplicationRef) so every Client builds its own, with its pose
// and a Part list holding the Root Part at Cell (0, 0, 0). It also handles PlacePart and RemovePart, which add and drop
// a stateful Part's PartStates entry with the Part, and SetDoor. A refused Command is logged and changes nothing.
class BuildingServerModule {
public:
	explicit BuildingServerModule(flecs::world& world);
};

// Server-local component on each Structure: the key its save knows it by. Network Ids change every run; this doesn't.
struct SaveKey {
	std::uint32_t key{0};
};

// Server-local singleton: the key the next Structure started gets.
struct SaveKeyCounter {
	std::uint32_t next{1};
};

// Removes the mesh and texture from each Part prefab and every prefab under it, leaving the entities. The Server never
// draws, and on its headless platform each Part spawned would otherwise try to load them again, fail and log a warning:
// thousands of times for a large Structure. Call it once, after DefineBuildingPrefabs.
void DropPartRenderAssets(const flecs::world& world);

// Starts a Structure: an instance of the `structure` prefab, spawned through Replication, with `pose`, `parts` and
// `wires`, which Part children, Device bindings and plugged-in Wires follow from by the same path as placing. It keeps
// `key` as its SaveKey, or takes the next from SaveKeyCounter, which a given key moves past. Placing and loading
// both start Structures here. `states` are the Part states a load brings; every stateful Part it has no entry for gets
// its kind's default. Returns a null entity, logging why, when the world has no `structure` prefab or no
// Replication.
flecs::entity StartStructure(
	const flecs::world& world,
	const StructurePose& pose,
	PartList parts,
	WireList wires,
	std::optional<std::uint32_t> key = std::nullopt,
	PartStates states = {}
);

} // namespace trillek::building
