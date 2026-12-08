#pragma once

#include <flecs.h>

namespace trillek::computers {

// A Drive, vcomputer's M5FDD floppy drive. Authored on a Drive Part's `drive` child, a Device wired to a Computer like a
// Screen. Which Disk it holds is its Part's `drive` Part state (building/drive.hpp), applied on the Server.
struct Drive {};

// Registers the Drive Device type's component and its level tag. Called by ComputerModule; the library device is
// RegisterDriveDevice's.
void RegisterDrive(flecs::world& world);

} // namespace trillek::computers
