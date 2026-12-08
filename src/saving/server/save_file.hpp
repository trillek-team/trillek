#pragma once

#include <expected>
#include <filesystem>
#include <string>

#include <flecs.h>

namespace trillek::netcode {
class PlayerRecords;
}

// The Server's save: one versioned Trillek JSON document holding every Structure's pose, Part list and Wire list, as
// the encoding seam writes them, and the Player Records. Each Computer's record (computers/server/computer_record.hpp)
// is a file of its own under `<save>.d/computers/`, named `<Structure key>_<Part name>.json` and referenced from its
// Structure's `computers` by Part name with an `@file:` reference. It names no level and no Network Ids.
namespace trillek::saving {

inline constexpr int kSaveVersion = 1;

// Where the Drives' working copies of the Disks they hold go: `<save>.d/drives/`, beside the Computer records. The
// Server writes them (building/server/drive_server.hpp); the save never reads them back.
[[nodiscard]] std::filesystem::path DrivesDirectory(const std::filesystem::path& save);

// Loads the save at `path` into `world`, which has its level, Replication and Modules: every Structure is started
// through building::StartStructure, its Computers given their records to apply when they boot, and `records` takes
// the Player Records. A missing file loads nothing and is no error. The error says why a file that exists can't be used
// (it or a file it references doesn't parse, it has no or an unknown `version`, or holds something that doesn't
// decode); the world is untouched then. A Computer record that doesn't belong where it is referenced is skipped with a
// warning, and that Computer cold-boots.
std::expected<void, std::string>
LoadSave(flecs::world& world, netcode::PlayerRecords& records, const std::filesystem::path& path);

// Writes `world`'s Structures, their Computers and `records` to `path`, creating its directories. Each file is written
// whole to `<file>.tmp` and renamed over the old one, the Computer files first and the main file last, so a failure
// leaves the old main file; then the Computer files it no longer references are deleted. The error says what failed.
std::expected<void, std::string>
WriteSave(const flecs::world& world, const netcode::PlayerRecords& records, const std::filesystem::path& path);

} // namespace trillek::saving
