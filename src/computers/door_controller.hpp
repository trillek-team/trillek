#pragma once

#include <flecs.h>

namespace trillek::computers {

// A Door controller, a Trillek Device (type 0x12) every Door holds. Authored on a Door Part's `door_controller` child, a
// Device wired to a Computer like a Screen. Wired, the Door is Run by a Computer: its program opens and closes it with
// commands, and no Player can Use it (building/wiring.hpp). Its register and request are the library device's, on the
// Server (computers/server/door_controller_device.hpp).
struct DoorController {};

// Registers the Door controller Device type's component and its level tag. Called by ComputerModule; the library device
// is RegisterDoorControllerDevice's.
void RegisterDoorController(flecs::world& world);

} // namespace trillek::computers
