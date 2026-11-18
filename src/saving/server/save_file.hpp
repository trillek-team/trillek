#pragma once

#include <expected>
#include <filesystem>
#include <string>

#include <flecs.h>

namespace trillek::netcode {
class PlayerRecords;
}

// The Server's save: one versioned Trillek JSON document holding every Structure's pose, Part list and Wire list, as
// the encoding seam writes them, and the Player Records. It names no level and no Network Ids.
namespace trillek::saving {

inline constexpr int kSaveVersion = 1;

// Loads the save at `path` into `world`, which has its level, Replication and Modules: every Structure is started
// through building::StartStructure, and `records` takes the Player Records. A missing file loads nothing and is no
// error. The error says why a file that exists can't be used (it doesn't parse, has no or an unknown `version`, or
// holds something that doesn't decode); the world is untouched then.
std::expected<void, std::string>
LoadSave(flecs::world& world, netcode::PlayerRecords& records, const std::filesystem::path& path);

// Writes `world`'s Structures and `records` to `path`, creating its directory. The file is written whole to
// `<path>.tmp` and renamed over the old one, so a failure leaves the old file. The error says what failed.
std::expected<void, std::string>
WriteSave(const flecs::world& world, const netcode::PlayerRecords& records, const std::filesystem::path& path);

} // namespace trillek::saving
