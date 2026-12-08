#include "computers/server/door_controller_device.hpp"

#include <memory>
#include <utility>

#include "computers/computer_module.hpp"
#include "computers/door_controller.hpp"
#include "computers/server/computer_server_module.hpp"

namespace trillek::computers {

DoorControllerDevice::DoorControllerDevice() {
	// The library's Device asks for this, and a bare VComputer sets it when it plugs the Device in.
	vcomp = nullptr;
}

std::optional<bool> DoorControllerDevice::TakeRequest() { return std::exchange(request_, std::nullopt); }

void DoorControllerDevice::Reset() { request_.reset(); }

void DoorControllerDevice::SendCMD(const Word cmd) {
	if (cmd == 1 || cmd == 2) {
		open_ = cmd == 1;
		request_ = open_;
	}
}

void DoorControllerDevice::GetState(void*, std::size_t& size) const { size = 0; }

bool DoorControllerDevice::SetState(const void*, std::size_t) { return true; }

void RegisterDoorControllerDevice(flecs::world& world) {
	world.observer("CreateDoorControllerLibraryDevice")
		.with<DoorController>()
		.event(flecs::OnAdd)
		.each([](const flecs::entity e) { e.set<DeviceRuntime>({std::make_shared<DoorControllerDevice>()}); });
}

} // namespace trillek::computers
