#pragma once

#include <array>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "building/cell.hpp"

// Part types as both worlds define them: one prefab file per type, read by the level loaders like any entity, with a
// `part` component saying what makes it a Part.
namespace trillek::building {

// Where a Part can join another: a position and an outward unit direction in the Part's own frame, whose origin is the
// center of its footprint. Two Parts connect where Connection Points meet at one position facing opposite ways.
struct ConnectionPoint {
	glm::vec3 position{0.0F};
	glm::vec3 direction{0.0F, 1.0F, 0.0F};
};

// What makes a prefab a Part type: its footprint, a box of whole Cells, its Connection Points, and the state kind its
// Parts have, if any. Level data's "part", on a Part prefab:
//   {"footprint": [x, y, z], "connection_points": [...], "state": "door"}
// `footprint` defaults to [1, 1, 1]. Each Connection Point is a face name (`top` +Y, `bottom` -Y, `right` +X, `left`
// -X, `front` -Z, `back` +Z), shorthand for the center of that side of the footprint facing out, or an explicit
// {"position": [x, y, z], "direction": [x, y, z]}. No `connection_points` means all six faces. `state` names a kind
// registered with RegisterPartStateKind (part_state.hpp); none means the Part type has no state. Shared by every
// instance of the prefab rather than copied onto each, and found on each Part through it.
struct PartType {
	Cell footprint{1, 1, 1};
	std::vector<ConnectionPoint> connectionPoints;
	std::string state;
};

// The scope every Part prefab is defined under, so no Part type's name clashes with another root entity.
inline constexpr std::string_view kPartsScope = "parts";

// The Part types this build ships, in the order the hotbar and the wheel go through them. The number keys pick the
// first few, key 1 the first.
inline constexpr std::array<std::string_view, 29> kPartTypes{
	"root", "cube", "wedge", "computer", "screen", "keyboard", "vidstand",
	"hub_floor", "hub_floor_marked", "hub_wall", "hub_ceiling", "hub_ramp",
	"wide_screen", "small_screen", "tiny_screen", "computer_small", "console", "console_controls", "supercomputer",
	"lamp", "door_2x3", "door_4x3", "door_6x4", "railing_1", "railing_5", "railing_corner", "drive", "button",
	"door_3x3",
};

// The Part type a Structure grows out of.
inline constexpr std::string_view kRootPartType = "root";

// The Part prefab for the Part type named `type` (such as "root"), or a null entity when there's none.
[[nodiscard]] flecs::entity FindPartPrefab(const flecs::world& world, std::string_view type);

// Registers ConnectionPoint and PartType, and the "part" level loader. Called by BuildingModule.
void RegisterPartTypes(flecs::world& world);

// Defines a prefab under kPartsScope for each of kPartTypes, from `prefabs/parts/<type>.json`. Call it once, after
// every Module the world uses is imported and outside any module constructor (see levels::DefinePrefab). The error
// names every file that couldn't be read and every Part type naming a state kind that isn't registered.
std::expected<void, std::string> DefinePartPrefabs(flecs::world& world);

} // namespace trillek::building
