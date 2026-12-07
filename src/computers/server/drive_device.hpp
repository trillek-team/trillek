#pragma once

#include <flecs.h>

namespace trillek::computers {

// Registers the Drive Device type's Server half: the observer that creates its library device, vcomputer's M5FDD
// unchanged. Called by ComputerServerModule. Which Disk it holds is the Disk's (building/server/drive_server.hpp).
void RegisterDriveDevice(flecs::world& world);

} // namespace trillek::computers
