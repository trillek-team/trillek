#pragma once

#include <flecs.h>

namespace trillek::computers {

// Registers the Keyboard Device type's Server half: the observer that creates its library device and KeyboardInput,
// and the Device tick system that drains KeyboardInput. Called by ComputerServerModule.
void RegisterKeyboardDevice(flecs::world& world);

} // namespace trillek::computers
