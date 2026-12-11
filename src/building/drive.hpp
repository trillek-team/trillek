#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "building/cell.hpp"
#include "building/part_state.hpp"
#include "netcode/netcode_module.hpp"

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

// The stems of the `.bin` files in `directory` (the Disks that ship), sorted by name. Empty when there is no such directory.
[[nodiscard]] std::vector<std::string> ShippedDisks(const std::filesystem::path& directory);

// The Disk after `current` in `shipped`, wrapping from the last to the first, or the first when `current` isn't in it.
// Empty when `shipped` is.
[[nodiscard]] std::string NextDisk(std::span<const std::string> shipped, std::string_view current);

// The Disks the asset directory's `disks/` ships, listed once per world, on first use. Empty without an AssetRoot.
[[nodiscard]] const std::vector<std::string>& ShippedDisksOf(const flecs::world& world);

// The Action Command that sets the Disk a Drive holds: the Drive, by its Structure's Network Id and its anchor Cell, and
// the Disk wanted by name, not a "next", so two Players asking at once agree. Registered as "set_drive_disk".
struct SetDriveDisk {
	netcode::NetworkId structure;
	Cell anchor;
	std::string disk;
};

// Whether the Avatar `user` may set the Drive `command` names to the Disk it names, or why not, checked in order: the
// Structure and the Part exist, the Part is a Drive, the Disk ships, and the Drive's box is within `user`'s Interaction
// Range (CheckRange).
[[nodiscard]] std::expected<void, std::string> CheckSetDriveDisk(flecs::entity user, const SetDriveDisk& command);

// What E does to an aimed Drive: the command that swaps in the next Disk, and what the hint says about the Drive.
struct DriveUse {
	SetDriveDisk command;
	std::string current;
	std::string next;
	bool missing{false}; // `current` doesn't ship
};

// The DriveUse for the aimed Part `aimedPart` (a null entity for none) and `user`: when it is a Drive Part whose state has
// arrived, with a next Disk and CheckSetDriveDisk passing for it. None otherwise.
[[nodiscard]] std::optional<DriveUse> DriveUseFor(flecs::entity aimedPart, flecs::entity user);

// The hint for `use`: two lines, `(<current>)` then `E: next (<next>)`; `(<current>, missing)` when it doesn't ship.
[[nodiscard]] std::string DriveHint(const DriveUse& use);

// The `drive` state kind with `apply`, which runs in the world that registers it on the Tick a Drive's Disk changes
// and once a Drive spawns. BuildingModule registers it with an apply that does nothing; the Server's replaces it.
[[nodiscard]] PartStateKind DriveStateKind(std::function<void(flecs::entity part, std::string_view payload)> apply);

// Registers the `drive` state kind and SetDriveDisk. Called by BuildingModule, before any Part prefab is defined.
void RegisterDrives(flecs::world& world);

} // namespace trillek::building
