#include "building/server/drive_server.hpp"

#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <devices/media.hpp>

#include "building/drive.hpp"
#include "building/server/building_server_module.hpp"
#include "building/structure.hpp"
#include "computers/computer_module.hpp"
#include "computers/drive.hpp"
#include "computers/server/computer_server_module.hpp"
#include "computers/server/drive_device.hpp"
#include "computers/server/working_copy.hpp"
#include "engine/engine.hpp"

namespace trillek::building {

namespace {

using computers::DriveDevice;

// How long a Drive stays empty between a Disk and the next, so a program polling the Drive's status every 50 ms sees
// NO_MEDIA at least once. The library raises no event a polling program could count on.
constexpr double kEjectedSeconds = 0.1;

// Server-local component on a Drive's Device: the Disk its Part state asks it to hold, until ApplyDriveDisks inserts
// it. The `drive` kind's apply can't do that itself: a Part's Devices get their library devices after the Part spawns.
// `ejectedTicks` is empty until the Drive has been emptied, then the Ticks it has stayed so.
struct DriveRequest {
	std::string disk;
	std::optional<std::uint32_t> ejectedTicks;
};

// Server-local component on a Drive's Device: the file its Disk is a working copy in, and the library device holding
// it, so the file goes when the Drive does.
struct DriveWorkingCopy {
	std::filesystem::path path;
	std::weak_ptr<DriveDevice> drive;
};

flecs::entity DeviceOf(const flecs::entity part) {
	flecs::entity found;
	part.children([&](const flecs::entity child) {
		if (!found && child.has<computers::Drive>()) {
			found = child;
		}
	});
	return found;
}

// The `drive` kind's apply: asks the Part's Drive for the Disk the payload names.
void RequestDisk(const flecs::entity part, const std::string_view payload) {
	if (!part.world().has<DriveFiles>()) {
		return;
	}
	const auto disk = ParseDrive(payload);
	const flecs::entity device = DeviceOf(part);
	if (!disk || !device) {
		engine::ecs::Log(part.world()).error("[Building] {} is no Drive that can hold a Disk", part.path().c_str());
		return;
	}
	device.set<DriveRequest>({.disk = *disk});
}

// The Drive `device`'s library device and the Part's Structure key, or none (logged) for something that is no Drive.
struct DriveParts {
	std::shared_ptr<DriveDevice> drive;
	SaveKey key;
	Cell anchor;
};

std::optional<DriveParts> PartsOf(const flecs::entity device, const computers::DeviceRuntime& runtime) {
	const flecs::entity part = device.parent();
	const auto entry = EntryOf(part);
	const auto* key = part.parent().try_get<SaveKey>();
	auto drive = std::dynamic_pointer_cast<DriveDevice>(runtime.device);
	if (!entry || key == nullptr || !drive) {
		engine::ecs::Log(device.world()).error("[Building] {} is no Drive that can hold a Disk", part.path().c_str());
		return std::nullopt;
	}
	return DriveParts{.drive = std::move(drive), .key = *key, .anchor = entry->anchor};
}

// Empties the Drive `device`, before its working copy is rewritten, which the library holds open while it is in.
void EjectDisk(const flecs::entity device, const computers::DeviceRuntime& runtime) {
	const auto parts = PartsOf(device, runtime);
	if (!parts) {
		return;
	}
	const std::filesystem::path path =
		WorkingCopyPath(device.world().get<DriveFiles>().directory, parts->key.key, parts->anchor);
	parts->drive->ejectFloppy();
	device.set<DriveWorkingCopy>({.path = path, .drive = parts->drive});
}

// Writes the Drive `device`'s working copy of the Disk `request` names and inserts it. A Disk that doesn't ship, or won't
// wrap, leaves the Drive empty, with a warning, and its name in the Part state.
void InsertDisk(const flecs::entity device, const DriveRequest& request, const computers::DeviceRuntime& runtime) {
	const flecs::world world = device.world();
	const flecs::entity part = device.parent();
	const auto parts = PartsOf(device, runtime);
	if (!parts) {
		return;
	}

	const std::filesystem::path path = WorkingCopyPath(world.get<DriveFiles>().directory, parts->key.key, parts->anchor);
	const std::filesystem::path binary =
		engine::assets::ResolveAsset(world, std::format("disks/{}.bin", request.disk));
	if (!std::filesystem::exists(binary)) {
		engine::ecs::Log(world).warn(
			"[Building] {} names the Disk '{}', which doesn't ship; the Drive is empty",
			part.path().c_str(),
			request.disk
		);
		return;
	}
	if (const auto written = computers::WriteWorkingCopy(binary, path); !written) {
		engine::ecs::Log(world).warn(
			"[Building] {} can't hold the Disk '{}': {}", part.path().c_str(), request.disk, written.error()
		);
		return;
	}
	auto media = std::make_shared<computer::Media>(path.string());
	if (!media->isValid()) {
		engine::ecs::Log(world).warn(
			"[Building] {} can't open its working copy {}", part.path().c_str(), path.string()
		);
		return;
	}
	parts->drive->insertFloppy(std::move(media));
}

} // namespace

std::filesystem::path
WorkingCopyPath(const std::filesystem::path& directory, const std::uint32_t key, const Cell& anchor) {
	return directory / std::format("{}_{}_{}_{}.vcd", key, anchor.x, anchor.y, anchor.z);
}

void RegisterDriveServer(flecs::world& world) {
	world.component<DriveFiles>();
	world.component<DriveRequest>();
	world.component<DriveWorkingCopy>();
	RegisterPartStateKind(world, std::string(kDriveState), DriveStateKind(RequestDisk));

	// Once the Drive's library device exists, which is after its Part spawns.
	// A Drive is emptied at its first Tick with a request, stays empty for kEjectedSeconds of Ticks, then gets the Disk.
	world.system<DriveRequest, const computers::DeviceRuntime>("ApplyDriveDisks")
		.kind(flecs::OnUpdate)
		.each([](flecs::iter& it, const size_t row, DriveRequest& request, const computers::DeviceRuntime& runtime) {
			const flecs::entity device = it.entity(row);
			if (!request.ejectedTicks) {
				EjectDisk(device, runtime);
				request.ejectedTicks = 0;
				return;
			}
			const double rate = it.world().get<engine::fixed_step::FixedStepConfig>().tick_rate;
			// A little under, so six Ticks at 60 Hz count as 0.1 s despite rounding.
			if (static_cast<double>(++*request.ejectedTicks) < rate * kEjectedSeconds - 1e-6) {
				return;
			}
			InsertDisk(device, request, runtime);
			device.remove<DriveRequest>();
		})
		.add<engine::ecs::FixedStep>();

	world.observer<const DriveWorkingCopy>("DeleteDriveWorkingCopy")
		.event(flecs::OnRemove)
		.each([](const DriveWorkingCopy& copy) {
			if (const auto drive = copy.drive.lock()) {
				drive->ejectFloppy();
			}
			std::error_code ignored;
			std::filesystem::remove(copy.path, ignored);
		});
}

} // namespace trillek::building
