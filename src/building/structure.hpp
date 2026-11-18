#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "building/cell.hpp"

// A Structure as both worlds hold it: one entity whose Transform is its grid, carrying its pose and Part list, which
// replicate by Stream Replication, and a child entity with a static body for each Part, which each world builds from
// the Part list (BuildStructure). Nothing per Part is replicated.
namespace trillek::building {

// Tag on a Structure. The `structure` prefab carries it (its definition's "structure": {}).
struct Structure {};

// A Structure's pose: the origin of its grid, the center of its Root Part's Cell, in world space, and the grid's yaw
// about +Y in radians. Structures stand upright and still, so it is set once, when the Structure starts. A Stream
// Replicated Component; the Structure's Transform follows it.
struct StructurePose {
	glm::vec3 origin{0.0F};
	float yaw{0.0F};
};

// One Part of a Structure: its Part type's name (as in kPartTypes) and its anchor Cell, the lowest corner of its
// footprint in the Structure's grid. A Structure has at most one Part per anchor Cell, which addresses it.
struct PartEntry {
	std::string type;
	Cell anchor;
};

// Every Part of a Structure. A Stream Replicated Component with the stream_list trait, so placing or removing a Part
// sends one entry; the order isn't replicated.
struct PartList {
	std::vector<PartEntry> parts;
};

// Which Part fills each Cell of a Structure, derived from its Part list by BuildStructure. A Local Component.
struct CellMap {
	std::map<Cell, flecs::entity_t> parts;
};

// The prefab every Structure is an instance of, defined in both worlds from one file: the Server spawns one for each
// Structure started, and a Client builds its own when the spawn arrives.
inline constexpr std::string_view kStructurePrefab = "structure";

// The name of the Part child anchored at `anchor` in both worlds, such as `p_3_0_-1`, so a Device inside it has the
// same path in each.
[[nodiscard]] std::string PartName(const Cell& anchor);

// Makes `structure`'s Transform, Part children and CellMap match its StructurePose and PartList: a missing Part child
// is spawned from its Part prefab with `is_a`, named by PartName, and placed by its anchor Cell, which gives it its
// prefab's static body there; a Part child no longer in the list is destroyed. A Part type with no prefab is logged
// and left out. Both worlds run it whenever either component is set, as the Part list arrives on a Client, so a
// binding sent after it finds the Part's children. A no-op until the Structure has both.
void BuildStructure(flecs::entity structure);

// The Part child of `structure` anchored at `anchor`, or a null entity.
[[nodiscard]] flecs::entity FindPart(flecs::entity structure, const Cell& anchor);

// Registers the Structure components, marks the pose and Part list for Stream Replication, and adds the observer that
// runs BuildStructure. Called by BuildingModule.
void RegisterStructures(flecs::world& world);

} // namespace trillek::building
