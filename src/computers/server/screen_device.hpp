#pragma once

#include <flecs.h>

namespace trillek::computers {

// Registers the Screen Device type's Server half: the observer that creates its library device and ScreenOutput, and
// the Device tick system that raises VSync and snapshots ScreenOutput. Called by ComputerServerModule.
void RegisterScreenDevice(flecs::world& world);

} // namespace trillek::computers
