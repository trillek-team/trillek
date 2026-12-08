#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "aim/aim.hpp"
#include "building/cell.hpp"
#include "building/connectivity.hpp"
#include "building/orientation.hpp"
#include "building/structure.hpp"
#include "netcode/netcode_module.hpp"

// Placing as both worlds check it: the Commands a Client sends, and the one validation function the Client's pre-check
// and the Server share, so the two never drift.
namespace trillek::building {

// The Action Command that starts a Structure: a Root Part standing upright at `position`, the middle of its bottom
// face (the aimed ground point raised by the Height Offset), turned `yaw` radians about +Y. Registered as
// "place_root".
struct PlaceRoot {
	glm::vec3 position{0.0F};
	float yaw{0.0F};

	[[nodiscard]] bool operator==(const PlaceRoot&) const = default;
};

// The world-space box the Root Part `command` asks for would fill.
[[nodiscard]] aim::Box RootBox(const PlaceRoot& command);

// The pose of the Structure `command` would start: its grid's origin is the center of the Root Part's Cell.
[[nodiscard]] glm::vec3 RootCellCenter(const PlaceRoot& command);

// Whether the Avatar `placer` may place the Root Part `command` asks for, or why not, checked in order:
// 1. range: the new Root Part's box is within `placer`'s Interaction Range of its eye, so a Height Offset past reach is
//    refused;
// 2. the `root` Part type has a Part prefab;
// 3. the box overlaps no Part of any Structure and no Avatar's capsule, `placer`'s own included. There's no check
//    against the level: the Framework has no overlap query.
// That the ground under it faces up is the Client's to check, from the Aim; the Server never recomputes the ray.
[[nodiscard]] std::expected<void, std::string> CheckPlaceRoot(flecs::entity placer, const PlaceRoot& command);

// The most Cells a Nudge moves a Part along each of its Structure's axes, either way.
inline constexpr std::int32_t kMaxNudge = 10;

// The Action Command that grows a Structure by one Part: the aimed Part, by its Structure's Network Id and its anchor
// Cell, and its aimed face, along the Structure's grid; then what to place there: a Part type's name (as in
// kPartTypes), its orientation (0 to 23) and which of the type's Connection Points, by index in its Part type, attaches
// to the aimed face; and the Nudge, `offset`, in Cells along the grid, moving the Part from where it attaches. Where
// the new Part goes follows from these (see CheckPlacePart). Registered as "place_part".
struct PlacePart {
	netcode::NetworkId structure;
	Cell anchor;
	Face face{Face::Top};
	std::string type;
	std::uint32_t orientation{0};
	std::uint32_t connectionPoint{0};
	Cell offset;

	[[nodiscard]] bool operator==(const PlacePart&) const = default;
};

// Whether every axis of the Nudge `offset` is within kMaxNudge.
[[nodiscard]] bool WithinNudgeLimit(const Cell& offset);

// Where the Part `command` asks for would go, with no placer: checks 1, 3 and 4 of CheckPlacePart (the Structure and
// aimed Part exist, the type and Connection Point are valid, the Connection Points meet, the Nudge is within its
// limit), or none when one fails. For posing a Ghost, which has no range, free-Cell or join check, so a nudged Ghost
// shows wherever it is moved, even over a gap.
[[nodiscard]] std::optional<PartEntry> SnapPlacement(const flecs::world& world, const PlacePart& command);

// Whether the Avatar `placer` may place the Part `command` asks for and, if so, the Part list entry it adds, or why
// not, checked in order:
// 1. the Structure and the aimed Part exist;
// 2. range: the aimed Part's box is within `placer`'s Interaction Range of its eye;
// 3. the type names a Part prefab, and the orientation and Connection Point are ones it has;
// 4. the aimed face has a Connection Point, and the chosen one, turned by the orientation, faces it head on. The new
//    Part is posed so the two meet and its footprint lands on whole Cells: snapping is fully determined, with no
//    search for a free Cell. Then the Nudge moves it, and must be within kMaxNudge;
// 5. the new Part's Cells are free in this Structure;
// 6. when nudged: its box is within `placer`'s Interaction Range, and a Connection Point of it meets one of a Part of
//    this Structure, so it still joins the Structure, if not where it was aimed;
// 7. its box overlaps no other Structure's Part and no Avatar's capsule, `placer`'s own included. There's no check
//    against the level: the Framework has no overlap query.
[[nodiscard]] std::expected<PartEntry, std::string> CheckPlacePart(flecs::entity placer, const PlacePart& command);

// The Action Command that removes a Part: the Structure's Network Id and the Part's anchor Cell. Registered as
// "remove_part".
struct RemovePart {
	netcode::NetworkId structure;
	Cell anchor;
};

// Whether the Avatar `placer` may remove the Part `command` names, or why not, checked in order:
// 1. the Structure and the Part exist;
// 2. range: the Part's box is within `placer`'s Interaction Range of its eye;
// 3. the Structure stays whole (StaysConnected): no other Part is cut off from the Root Part, and the Root Part goes
//    only as the last Part.
// `memo`, when given, keeps check 3's answer for every Part of the last Structure asked about and reuses it while that
// Structure still has as many Parts, since working it out walks every Part. Only a caller that asks every frame and can
// bear a stale answer for a tick, like a highlight, passes one; the Server never does.
struct RemoveMemo {
	flecs::entity_t structure{0};
	std::size_t partCount{0};
	std::shared_ptr<const RemovalCheck> check;
};
[[nodiscard]] std::expected<void, std::string> CheckRemovePart(
	flecs::entity placer, const RemovePart& command, RemoveMemo* memo = nullptr
);

// Whether `box` is within `placer`'s Interaction Range of its eye, or why not.
[[nodiscard]] std::expected<void, std::string> CheckRange(flecs::entity placer, const aim::Box& box);

// The checks every Command on one Part shares, in this order: the Structure the Command names exists, it has a Part at
// `anchor`, `kindCheck` accepts the two (the Part is the right kind, and anything else about it the Command needs), the
// Part has a box, and that box is within `user`'s Interaction Range (CheckRange). `kindCheck` gets the Structure and the
// Part, and may be empty.
[[nodiscard]] std::expected<void, std::string> CheckPartInRange(
	flecs::entity user,
	netcode::NetworkId structure,
	const Cell& anchor,
	const std::function<std::expected<void, std::string>(flecs::entity structure, flecs::entity part)>& kindCheck
);

// The face of the Part `entry`, in the Structure posed at `pose`, that the world-space point `hit` is on: the dominant
// axis of `hit` in the Part's box along the grid, so a point on a wedge's slope gives the box face nearest it.
// `orientedFootprint` is the Part type's footprint turned by the Part's orientation.
[[nodiscard]] Face AimedFace(const StructurePose& pose, const PartEntry& entry, const Cell& orientedFootprint, glm::vec3 hit);

// Registers PlaceRoot, PlacePart and RemovePart as Commands. Called by BuildingModule.
void RegisterPlacing(flecs::world& world);

} // namespace trillek::building
