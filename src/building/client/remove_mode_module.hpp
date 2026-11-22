#pragma once

#include <optional>

#include <flecs.h>

#include "building/placing.hpp"

namespace trillek::building {

// Client-local singleton: the own Player's Remove mode. In it, left click removes the aimed Part. Remove mode, Build
// mode and Wire mode exclude one another.
struct RemoveMode {
	bool active{false};
};

// Client Module for Remove mode, imported by BuildModeModule ahead of Wire mode and its own systems. Its UpdateRemoveMode
// system (a FrameSample system in PostLoad) reads the own Player's keys, ignored while the Avatar is in Focus or the
// Input gate is closed (movement::GameplayInputClosed), and a focused UI text field withholds them from InputState:
// - Del enters and leaves Remove mode, leaving Build and Wire mode on the way in.
// - Left click removes the aimed Part, whatever type is selected, as a RemovePart Command once CheckRemovePart accepts
//   it, and sends nothing otherwise. Nothing is predicted: the Part goes when the Part list says so.
// - Escape leaves the mode, and consumes the key press so it doesn't also open the Pause menu.
// Its HighlightRemovable system tints the aimed Part red while a click would remove it and grey while it would be
// refused, in Remove mode outside Focus.
class RemoveModeModule {
public:
	explicit RemoveModeModule(flecs::world& world);
};

// Turns Remove mode on or off. Turning it on leaves Build mode and Wire mode, clearing a picked Wire end. The Del key
// and the HUD's Remove button come through here.
void SetRemoveMode(const flecs::world& world, bool active);

// The removal of the Part the Aim is on, or none when the Aim isn't on a Part.
[[nodiscard]] std::optional<RemovePart> AimedPartRemoval(const flecs::world& world);

// Sends `command` for the own Avatar `avatar` if CheckRemovePart accepts it, and says whether it did.
bool SendRemovePart(flecs::entity avatar, const RemovePart& command);

} // namespace trillek::building
