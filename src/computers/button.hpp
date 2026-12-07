#pragma once

#include <flecs.h>

namespace trillek::computers {

// A Button, a Trillek Device (type 0x10) a Player presses with E. Authored on a Button Part's `button` child, a Device
// wired to a Computer like a Screen. Its count and interrupt message are the library device's, on the Server
// (computers/server/button_device.hpp); a press reaches it through the `press_button` Command (building/button.hpp).
struct Button {};

// Registers the Button Device type's component and its level tag. Called by ComputerModule; the library device is
// RegisterButtonDevice's.
void RegisterButton(flecs::world& world);

} // namespace trillek::computers
