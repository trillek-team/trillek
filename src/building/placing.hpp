#pragma once

#include <expected>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>

#include "aim/aim.hpp"

// Placing as both worlds check it: the Commands a Client sends, and the one validation function the Client's pre-check
// and the Server share, so the two never drift.
namespace trillek::building {

// The Action Command that starts a Structure: a Root Part standing upright at `position`, the middle of its bottom
// face (the aimed ground point raised by the Height Offset), turned `yaw` radians about +Y. Registered as
// "place_root".
struct PlaceRoot {
	glm::vec3 position{0.0F};
	float yaw{0.0F};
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

// Registers PlaceRoot as a Command. Called by BuildingModule.
void RegisterPlacing(flecs::world& world);

} // namespace trillek::building
