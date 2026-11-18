#pragma once

#include <optional>
#include <string>

#include <flecs.h>

#include "building/wiring.hpp"

namespace trillek::building {

// Client-local singleton: the own Player's Wire mode. `first` is the end picked so far, private to this Client. Wire
// mode and Build mode exclude each other.
struct WireMode {
	bool active{false};
	std::optional<WireEnd> first;
};

// Client Module for Wire mode, imported by BuildModeModule ahead of its own systems, so UpdateWireMode sees each key
// press first. Its UpdateWireMode system (a FrameSample system in PostLoad) reads the own Player's keys, ignored while
// the Avatar is in Focus or a UI element has keyboard focus:
// - V enters and leaves Wire mode, leaving Build mode on the way in; B leaves it too.
// - Left click on an aimed Part: with no end picked, a wireable Part becomes the first end; with one picked, the same
//   Part does nothing, and another Part sends RemoveWire when the two are wired and CheckRemoveWire accepts, otherwise
//   PlaceWire when CheckPlaceWire accepts. The picked end clears after a send.
// - Esc clears the picked end, or leaves the mode when there is none, and consumes the key press so it doesn't also
//   release the cursor lock.
// Its HighlightWiring system tints the first end yellow, and the aimed second end green when a click would wire or
// unwire it and red when not.
class WireModeModule {
public:
	explicit WireModeModule(flecs::world& world);
};

// The end of the Wire the Aim is on: the aimed Part and its Structure, or none when the Aim isn't on a Part.
[[nodiscard]] std::optional<WireEnd> AimedWireEnd(const flecs::world& world);

// Sends `command` for the own Avatar `avatar` if CheckPlaceWire accepts it, and says whether it did.
bool SendPlaceWire(flecs::entity avatar, const PlaceWire& command);

// Sends `command` for the own Avatar `avatar` if CheckRemoveWire accepts it, and says whether it did.
bool SendRemoveWire(flecs::entity avatar, const RemoveWire& command);

// The text of Wire mode's label, or an empty string outside the mode.
[[nodiscard]] std::string WireHintText(const WireMode& mode);

} // namespace trillek::building
