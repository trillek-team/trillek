#include "computers/server/drive_device.hpp"

#include <memory>

#include "computers/computer_module.hpp"
#include "computers/drive.hpp"
#include "computers/server/computer_server_module.hpp"

namespace trillek::computers {

DriveDevice::DriveDevice() {
	// The library's Device asks for this, and a Computer sets it when it plugs the Device in.
	vcomp = nullptr;
}

void DriveDevice::SetMessage(const Word message) {
	A(message);
	SendCMD(0);
}

void DriveDevice::Reset() {
	M5FDD::Reset();
	message_ = 0;
}

void DriveDevice::SendCMD(const Word cmd) {
	M5FDD::SendCMD(cmd);
	// The library does nothing with a command until it is plugged in.
	if (cmd == 0 && vcomp != nullptr) {
		message_ = A();
	}
}

void DriveDevice::GetState(void* ptr, std::size_t& size) const {
	if (ptr != nullptr && size >= sizeof(State)) {
		static_cast<State*>(ptr)->message = message_;
		size = sizeof(State);
	}
}

bool DriveDevice::SetState(const void* ptr, const std::size_t size) {
	if (ptr == nullptr || size < sizeof(State)) {
		return false;
	}
	SetMessage(static_cast<const State*>(ptr)->message);
	return true;
}

void RegisterDriveDevice(flecs::world& world) {
	world.observer("CreateDriveLibraryDevice")
		.with<Drive>()
		.event(flecs::OnAdd)
		.each([](const flecs::entity e) { e.set<DeviceRuntime>({std::make_shared<DriveDevice>()}); });
}

} // namespace trillek::computers
