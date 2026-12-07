#include "building/server/drive_server.hpp"

#include <format>
#include <memory>
#include <string>
#include <string_view>

#include <devices/m5fdd.hpp>
#include <devices/media.hpp>

#include "building/drive.hpp"
#include "building/server/building_server_module.hpp"
#include "building/structure.hpp"
#include "computers/computer_module.hpp"
#include "computers/drive.hpp"
#include "computers/server/computer_server_module.hpp"
#include "computers/server/working_copy.hpp"
#include "engine/engine.hpp"

namespace trillek::building {

namespace {

using computer::m5fdd::M5FDD;

// Server-local component on a Drive's Device: the Disk its Part state asks it to hold, until ApplyDriveDisks inserts
// it. The `drive` kind's apply can't do that itself: a Part's Devices get their library devices after the Part spawns.
struct DriveRequest {
	std::string disk;
};

// Server-local component on a Drive's Device: the file its Disk is a working copy in, and the library device holding
// it, so the file goes when the Drive does.
struct DriveWorkingCopy {
	std::filesystem::path path;
	std::weak_ptr<M5FDD> drive;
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
	device.set<DriveRequest>({*disk});
}

// Ejects what the Drive `device` holds, writes its working copy of the Disk `request` names and inserts it. A Disk that
// doesn't ship, or won't wrap, leaves the Drive ejected, with a warning, and its name in the Part state.
void InsertDisk(const flecs::entity device, const DriveRequest& request, const computers::DeviceRuntime& runtime) {
	const flecs::world world = device.world();
	const flecs::entity part = device.parent();
	const auto entry = EntryOf(part);
	const auto* key = part.parent().try_get<SaveKey>();
	const auto drive = std::dynamic_pointer_cast<M5FDD>(runtime.device);
	if (!entry || key == nullptr || !drive) {
		engine::ecs::Log(world).error("[Building] {} is no Drive that can hold a Disk", part.path().c_str());
		return;
	}

	const std::filesystem::path path = WorkingCopyPath(world.get<DriveFiles>().directory, key->key, entry->anchor);
	// Out before the file is rewritten, which the library holds open while it is in.
	drive->ejectFloppy();
	device.set<DriveWorkingCopy>({.path = path, .drive = drive});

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
	drive->insertFloppy(std::move(media));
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
	world.system<const DriveRequest, const computers::DeviceRuntime>("ApplyDriveDisks")
		.kind(flecs::OnUpdate)
		.each([](const flecs::entity device, const DriveRequest& request, const computers::DeviceRuntime& runtime) {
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
