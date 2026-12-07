#pragma once

#include <optional>
#include <string>
#include <vector>

#include <flecs.h>

#include "building/wiring.hpp"
#include "engine/engine.hpp"

namespace trillek::building {

// Client-local singleton: the own Player's Wire mode. `first` is the end picked so far, private to this Client. Wire
// mode, Build mode and Remove mode exclude one another.
struct WireMode {
	bool active{false};
	std::optional<WireEnd> first;
};

// Client Module for Wire mode, imported by BuildModeModule ahead of its own systems, so UpdateWireMode sees each key
// press first. Its UpdateWireMode system (a FrameSample system in PostLoad) reads the own Player's keys, ignored while
// the Avatar is in Focus or the Input gate is closed (movement::GameplayInputClosed), and a focused UI text field
// withholds them from InputState:
// - V enters and leaves Wire mode, leaving Build mode on the way in; B leaves it too.
// - Left click on an aimed Part: with no end picked, a wireable Part becomes the first end; with one picked, the same
//   Part does nothing, and another Part sends RemoveWire when the two are wired and CheckRemoveWire accepts, otherwise
//   PlaceWire when CheckPlaceWire accepts. The picked end clears after a send.
// - A number key 0 to 9 (outside Focus; Build mode's hotbar has them otherwise): with an end picked and the aim on the other
//   end of a Computer–Device pair, sends PlaceWire with that Slot; with nothing picked and the aim on a wired Device, sends
//   MoveDeviceSlot. Each is sent only when its check accepts.
// - Esc clears the picked end, or leaves the mode when there is none, and consumes the key press so it doesn't also
//   open the Pause menu.
// Its DrawWireLines system draws the Wires (WireLines).
// Its HighlightWiring system tints the first end yellow, and the aimed second end green when a click would wire or
// unwire it and red when not.
class WireModeModule {
public:
	explicit WireModeModule(flecs::world& world);
};

// Turns Wire mode on or off, clearing a picked end. Turning it on leaves Build mode and Remove mode, which Wire mode excludes. The V
// key and the HUD's Wire button come through here.
void SetWireMode(const flecs::world& world, bool active);

// The end of the Wire the Aim is on: the aimed Part and its Structure, or none when the Aim isn't on a Part.
[[nodiscard]] std::optional<WireEnd> AimedWireEnd(const flecs::world& world);

// Sends `command` for the own Avatar `avatar` if CheckPlaceWire accepts it, and says whether it did.
bool SendPlaceWire(flecs::entity avatar, const PlaceWire& command);

// Sends `command` for the own Avatar `avatar` if CheckMoveDeviceSlot accepts it, and says whether it did.
bool SendMoveDeviceSlot(flecs::entity avatar, const MoveDeviceSlot& command);

// Sends `command` for the own Avatar `avatar` if CheckRemoveWire accepts it, and says whether it did.
bool SendRemoveWire(flecs::entity avatar, const RemoveWire& command);

// The lines Wire mode draws this Frame, none outside the mode: every Wire of every Structure from the center of one
// Part to the other's, brighter when the aimed Part is at either end, and a yellow line from just ahead of the eye to
// the picked first end. DrawWireLines pushes them onto the Framework's LineQueue each Frame.
[[nodiscard]] std::vector<engine::render::Line3D> WireLines(const flecs::world& world);

} // namespace trillek::building
