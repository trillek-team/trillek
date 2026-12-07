#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <flecs.h>

#include "building/part_state.hpp"

// Drives as both worlds hold them: the `drive` Part state kind, whose payload names the Disk a Drive holds. What the
// Drive does with it (writing its working copy and inserting it) is the Server's, in building/server/drive_server.hpp.
namespace trillek::building {

// The state kind a Drive's Part type names (`"state": "drive"`).
inline constexpr std::string_view kDriveState = "drive";

// The Disk a newly placed Drive holds.
inline constexpr std::string_view kDefaultDisk = "airlock";

// A Drive's payload: `{"disk":"airlock"}`. It names a Disk rather than standing for one.
[[nodiscard]] std::string DrivePayload(std::string_view disk);

// The Disk the Drive payload `payload` names, or none when it isn't a Drive payload: a JSON object whose one member,
// `disk`, is a non-empty string of letters, digits, `_` and `-`, so a name is always a safe file name.
[[nodiscard]] std::optional<std::string> ParseDrive(std::string_view payload);

// The `drive` state kind with `apply`, which runs in the world that registers it on the Tick a Drive's Disk changes
// and once a Drive spawns. BuildingModule registers it with an apply that does nothing; the Server's replaces it.
[[nodiscard]] PartStateKind DriveStateKind(std::function<void(flecs::entity part, std::string_view payload)> apply);

// Registers the `drive` state kind. Called by BuildingModule, before any Part prefab is defined.
void RegisterDrives(flecs::world& world);

} // namespace trillek::building
