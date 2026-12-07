#include "computers/server/drive_device.hpp"

#include <memory>

#include <devices/m5fdd.hpp>

#include "computers/computer_module.hpp"
#include "computers/drive.hpp"
#include "computers/server/computer_server_module.hpp"

namespace trillek::computers {

void RegisterDriveDevice(flecs::world& world) {
	world.observer("CreateDriveLibraryDevice")
		.with<Drive>()
		.event(flecs::OnAdd)
		.each([](const flecs::entity e) { e.set<DeviceRuntime>({std::make_shared<computer::m5fdd::M5FDD>()}); });
}

} // namespace trillek::computers
