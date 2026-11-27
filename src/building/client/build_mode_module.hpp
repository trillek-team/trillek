#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <flecs.h>

#include "building/part.hpp"
#include "building/placing.hpp"

namespace trillek::building {

// Client-local singleton: the own Player's Build mode and what they have chosen in it, which is the Client's alone.
// `selected` indexes kPartTypes. The Height Offset and the Root Part's extra turn (`yawSteps` 15° steps) are kept
// between Root placements. Every other Part's attach-relative orientation is kept between placements: which of its
// Connection Points attaches (`attach`, taken modulo the selected type's count) and how many quarter turns about the
// aimed face it is spun (`spin`).
struct BuildMode {
	bool active{false};
	std::uint32_t selected{0};
	float heightOffset{0.0F};
	int yawSteps{0};
	std::uint32_t attach{0};
	std::uint32_t spin{0};
};

// How many number keys pick a Part type: 1 to 7, which is also how many slots a hotbar page holds. The hotbar pages are
// kPartTypes in slices of this many, so a type's page is its index over it and a later type lands on a page without a
// new rule.
inline constexpr std::size_t kPartTypeKeyCount = 7;

// How many hotbar pages kPartTypes fills; the last may have empty slots.
[[nodiscard]] constexpr std::uint32_t HotbarPageCount() {
	return static_cast<std::uint32_t>((kPartTypes.size() + kPartTypeKeyCount - 1) / kPartTypeKeyCount);
}

// The first Part type's index on hotbar page `page` (from 0).
[[nodiscard]] constexpr std::uint32_t HotbarFirstIndex(const std::uint32_t page) {
	return page * static_cast<std::uint32_t>(kPartTypeKeyCount);
}

// The hotbar page (from 0) the Part type at `index` is on.
[[nodiscard]] constexpr std::uint32_t HotbarPageOf(const std::uint32_t index) {
	return index / static_cast<std::uint32_t>(kPartTypeKeyCount);
}

// How far = and - move the Height Offset, in meters.
inline constexpr float kHeightOffsetStep = 0.25F;

// The steps a Root Part's yaw snaps to and R spins it by: 15°, 24 to a full turn.
inline constexpr int kRootYawStepsPerTurn = 24;
inline constexpr float kRootYawStep = 6.2831853F / kRootYawStepsPerTurn;

// The steepest ground a Root Part stands on: the Aim's normal within about 30° of up.
inline constexpr float kSteepestRootGround = 0.866F;

// Client Module for Build mode. Its UpdateBuildMode system (a FrameSample system in PostLoad) reads the own Player's
// building keys, ignored while the Avatar is in Focus or the Input gate is closed (movement::GameplayInputClosed, so
// the Pause menu has them), and a focused UI text field withholds them from InputState:
// - B enters and leaves Build mode. In it:
// - Escape leaves Build mode and consumes the key press, so the Pause menu opens only on the next one.
// - Tab turns the hotbar page, wrapping (TurnHotbarPage). 1 to 7 pick the Part type in that slot of the current page;
//   a key for an empty slot does nothing.
// - With the Root Part selected, = and - step the Height Offset by kHeightOffsetStep, never below 0, and R spins it
//   one kRootYawStep. With any other type, R spins the Part a quarter turn about the aimed face, and T picks the next
//   of its Connection Points to attach (nothing for a type with one).
// - Left click places: with the Root Part selected, where AimedRootPlacement says, once CheckPlaceRoot accepts it, as
//   a PlaceRoot Command; with any other type, on the aimed Part as AimedPartPlacement says, once CheckPlacePart
//   accepts it, as a PlacePart Command. Nothing is predicted: a Part shows when the Part list brings it.
// A PlaceRoot, PlacePart or RemovePart set on the own Avatar is sent as the own Player's Command and taken off again, in
// any mode and with no check but the Server's: how a tool builds over the REST API (tools/hub/build_hub.js).
// Its FlyInBuildMode system, after it, has the own Avatar Flying exactly while in Build mode (MoveIntent's `fly`).
// It imports RemoveModeModule and WireModeModule ahead of its own systems, so they read their keys first.
class BuildModeModule {
public:
	explicit BuildModeModule(flecs::world& world);
};

// Turns Build mode on or off. Turning it on leaves Wire mode and Remove mode, which Build mode excludes. The B key, the HUD's Build
// button and choosing a Part all come through here, so a click and a key can't disagree.
void SetBuildMode(const flecs::world& world, bool active);

// Picks the Part type at `index` in kPartTypes and enters Build mode, leaving Wire and Remove mode and clearing a picked
// end. Does
// nothing for an index past the types shipped.
void SelectPart(const flecs::world& world, std::uint32_t index);

// Turns the hotbar to the next page, wrapping. The selected Part type keeps its slot on the new page, or becomes that
// page's last filled slot when its own is empty. Tab and the HUD's page indicator both come through here.
void TurnHotbarPage(const flecs::world& world);

// The Root Part placement the Aim and `mode` give for the own Avatar looking along `viewYaw`: upright on the aimed
// point raised by the Height Offset, turned to the view yaw snapped to kRootYawStep plus `mode`'s steps. None unless
// the Aim is on the level (not a Part or an Avatar) on ground no steeper than kSteepestRootGround.
[[nodiscard]] std::optional<PlaceRoot> AimedRootPlacement(const flecs::world& world, const BuildMode& mode, float viewYaw);

// Sends `command` for the own Avatar `avatar` if CheckPlaceRoot accepts it, and says whether it did.
bool SendPlaceRoot(flecs::entity avatar, const PlaceRoot& command);

// The Part placement the Aim and `mode` give: the selected Part type on the aimed face of the aimed Part, attached by
// its `mode.attach` Connection Point turned to face it and spun `mode.spin` quarter turns about it. None unless the
// Aim is on a Part, or when that Connection Point is off the grid's axes, so it can face no face.
[[nodiscard]] std::optional<PlacePart> AimedPartPlacement(const flecs::world& world, const BuildMode& mode);

// Sends `command` for the own Avatar `avatar` if CheckPlacePart accepts it, and says whether it did.
bool SendPlacePart(flecs::entity avatar, const PlacePart& command);

// Where a Part child's mesh is, for a tint: the Part child itself when it has one, otherwise its children that do (a
// Screen or Keyboard Part's mesh is on its Device child).
[[nodiscard]] std::vector<flecs::entity> PartMeshes(flecs::entity part);

} // namespace trillek::building
