#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "aim/aim.hpp"
#include "building/cell.hpp"
#include "netcode/netcode_module.hpp"

// A Structure as both worlds hold it: one entity whose Transform is its grid, carrying its pose, Part list and Part
// states (part_state.hpp), which replicate by Stream Replication, and a child entity with a static body for each Part,
// which each world builds from the Part list (BuildStructure). Nothing on a Part child is replicated.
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

// One Part of a Structure: its Part type's name (as in kPartTypes), its anchor Cell, the lowest corner of its
// footprint in the Structure's grid, and its orientation (0 to 23, see orientation.hpp), which turns the Part about
// its footprint's center. A Structure has at most one Part per anchor Cell, which addresses it.
struct PartEntry {
	std::string type;
	Cell anchor;
	std::uint32_t orientation{0};

	[[nodiscard]] bool operator==(const PartEntry&) const = default;
};

// Every Part of a Structure. A Stream Replicated Component with the stream_list trait, so placing or removing a Part
// sends one entry; the order isn't replicated.
struct PartList {
	std::vector<PartEntry> parts;
};

// A Part child as BuildStructure last built it: its entity, what it was built as, its footprint turned by its
// orientation, and the Part state payload last applied to it (ApplyPartStates), empty until one is.
struct BuiltPart {
	flecs::entity_t entity{0};
	std::string type;
	std::uint32_t orientation{0};
	Cell footprint{1, 1, 1};
	std::string state;
};

// Which Part fills each Cell of a Structure, derived from its Part list by BuildStructure, and each Part child it
// built by anchor Cell, so a rebuild spawns and destroys only the Parts that changed. A Local Component.
struct CellMap {
	std::map<Cell, flecs::entity_t> parts;
	std::map<Cell, BuiltPart> built;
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
// and left out. A kept Part (same type, anchor and orientation) is never respawned, and its Part state is applied in
// place (ApplyPartStates), as is a newly spawned stateful Part's. Both worlds run it whenever either component is set,
// as the Part list arrives on a Client, so a binding sent after it finds the Part's children. A no-op until the
// Structure has both.
void BuildStructure(flecs::entity structure);

// The Part child of `structure` anchored at `anchor`, or a null entity.
[[nodiscard]] flecs::entity FindPart(flecs::entity structure, const Cell& anchor);

// The world `stage` belongs to, never a stage of it: iterating a component's tables reads world storage, so code that
// may run inside a system iterates this instead.
[[nodiscard]] flecs::world WorldOf(const flecs::world& stage);

// The Structure carrying Network Id `id` in this world, Server or Client, or a null entity.
[[nodiscard]] flecs::entity FindStructure(const flecs::world& world, netcode::NetworkId id);

// The Part list entry of `structure` anchored at `anchor`, or none.
[[nodiscard]] std::optional<PartEntry> FindEntry(flecs::entity structure, const Cell& anchor);

// The Part list entry of the Part child `part`, from its Structure's Part list, or none when `part` is no Part child.
[[nodiscard]] std::optional<PartEntry> EntryOf(flecs::entity part);

// The world-space box of the Part child `part`, its whole Cells (PartBox) from its Structure's pose and its Part list
// entry, or none when `part` is no Part child. Reads no WorldTransform, which the Server doesn't reliably have for a
// child of a Structure.
[[nodiscard]] std::optional<aim::Box> PartBoxOf(flecs::entity part);

// Where the center of a Part anchored at `anchor` sits in its Structure's grid: the center of its footprint, `footprint`
// already turned by the Part's orientation.
[[nodiscard]] glm::vec3 PartCenter(const Cell& anchor, const Cell& orientedFootprint);

// Where the point `inGrid`, in a Structure's grid, is in the world, for the Structure posed at `pose`.
[[nodiscard]] glm::vec3 GridToWorld(const StructurePose& pose, glm::vec3 inGrid);

// Where the world-space point `inWorld` is in the grid of the Structure posed at `pose`.
[[nodiscard]] glm::vec3 WorldToGrid(const StructurePose& pose, glm::vec3 inWorld);

// The world-space box a Part anchored at `anchor`, with `orientedFootprint` its footprint turned by its orientation,
// fills in the Structure posed at `pose`: its whole Cells, whatever its collider, so a wedge's box is its Cell.
[[nodiscard]] aim::Box PartBox(const StructurePose& pose, const Cell& anchor, const Cell& orientedFootprint);

// Registers the Structure components, marks the pose and Part list for Stream Replication, and adds the observer that
// runs BuildStructure. Called by BuildingModule.
void RegisterStructures(flecs::world& world);

} // namespace trillek::building
