#pragma once

#include <cstdint>
#include <filesystem>

#include <flecs.h>

#include "building/cell.hpp"

// What the Server does with a Drive's `drive` Part state (building/drive.hpp): it writes the Drive's working copy of the
// named Disk, a VCD working copy of the raw program binary at `disks/<name>.bin`, and inserts it. A Client's apply does
// nothing.
namespace trillek::building {

// Server-local singleton: the directory the Drives' working copies live in. Without it a Drive's Disk isn't applied.
struct DriveFiles {
	std::filesystem::path directory;
};

// The file name of the working copy of the Drive anchored at `anchor` in the Structure keyed `key` (SaveKey): one file
// per Drive, never shared with another Drive that holds the same Disk.
[[nodiscard]] std::filesystem::path
WorkingCopyPath(const std::filesystem::path& directory, std::uint32_t key, const Cell& anchor);

// Registers DriveFiles and the Server's `drive` state kind, which replaces BuildingModule's, and the observer that
// deletes a Drive's working copy with the Drive. Called by BuildingServerModule.
void RegisterDriveServer(flecs::world& world);

} // namespace trillek::building
