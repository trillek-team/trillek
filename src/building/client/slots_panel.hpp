#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include <flecs.h>

#include "building/cell.hpp"

namespace trillek::building {

// How many Slots the panel lists, and so how many number keys reach: Slots 0 to kPanelSlots - 1.
inline constexpr std::uint32_t kPanelSlots = 10;

// The Slots panel's content: what a Computer's Slots 0 to 9 hold, for the Player to pick a Wire up from or plug into. Both
// functions read the world alone and send nothing.
struct SlotsPanel {
	// One line per Slot 0 to 9: "N: <Part type>" for a Device on a Wire, "N: free", or "N: <type> (fixed)" for a Device the
	// Computer's own Part bundles, which no Wire can take or give.
	std::array<std::string, kPanelSlots> lines;
	// The Slot of the aimed Device, when it is in one of Slots 0 to 9.
	std::optional<std::uint8_t> aimed;
	// How many Devices sit in Slots 10 and up, which no key reaches.
	std::uint32_t beyond{0};

	[[nodiscard]] bool operator==(const SlotsPanel&) const = default;
};

// The panel of the Computer Part anchored at `computer` in `structure`, with the line of the Device at `aimedDevice`
// marked when that Device is wired to it.
[[nodiscard]] SlotsPanel SlotsPanelOf(flecs::entity structure, const Cell& computer, const std::optional<Cell>& aimedDevice);

// The panel as a Label's text: its ten lines joined by "\n", the aimed one led by "> " (the Label has one color), and a last
// line counting the Devices in Slots 10 and up unless there are none.
[[nodiscard]] std::string SlotsPanelText(const SlotsPanel& panel);

// The Computer a panel is for, and the Device it marks.
struct SlotsPanelTarget {
	flecs::entity structure;
	Cell computer;
	std::optional<Cell> device;
};

// Which Computer the own Avatar `avatar`'s panel is for, or none outside Wire mode; in it: the Aim is on a Device wired to a Computer (that
// Computer, the Device marked), on a Computer (itself), or, with Wire mode's first end picked, on the other end of a pair
// CheckPlaceWire accepts that is a Computer and a Device. Anything else has no panel.
[[nodiscard]] std::optional<SlotsPanelTarget> SlotsPanelTargetFor(flecs::entity avatar);

// Tag for the UI Label that shows the panel; it needs a UIRect and a UIElement. Level data's "slots_panel" ({}).
struct SlotsPanelLabel {};

} // namespace trillek::building
