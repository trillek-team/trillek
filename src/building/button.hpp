#pragma once

#include <expected>
#include <optional>
#include <string>

#include <flecs.h>

#include "building/cell.hpp"
#include "netcode/netcode_module.hpp"

// Buttons as both worlds run them: the Command that presses one. A Button is a Part whose Device child carries
// computers::Button; it has no Part state.
namespace trillek::building {

// The Action Command that presses a Button: the Button, by its Structure's Network Id and its anchor Cell. Registered as
// "press_button".
struct PressButton {
	netcode::NetworkId structure;
	Cell anchor;
};

// Whether the Avatar `user` may press the Button `command` names, or why not, checked in order: the Structure and the
// Part exist, the Part is a Button, and its box is within `user`'s Interaction Range (CheckRange). A Button no Computer
// has wired passes: pressing it does nothing.
[[nodiscard]] std::expected<void, std::string> CheckPressButton(flecs::entity user, const PressButton& command);

// The PressButton `user` would send for the aimed Part `aimedPart` (a null entity for none): when it is a Button Part
// and CheckPressButton passes, the command. None otherwise.
[[nodiscard]] std::optional<PressButton> ButtonUseFor(flecs::entity aimedPart, flecs::entity user);

// Registers PressButton. Called by BuildingModule.
void RegisterButtons(flecs::world& world);

} // namespace trillek::building
