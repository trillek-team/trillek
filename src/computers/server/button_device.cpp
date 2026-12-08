#include "computers/server/button_device.hpp"

#include <limits>
#include <memory>

#include <vcomputer.hpp>

#include "computers/button.hpp"
#include "computers/computer_module.hpp"
#include "computers/server/computer_server_module.hpp"

namespace trillek::computers {

ButtonDevice::ButtonDevice() {
	// The library's Device asks for this, and a bare VComputer sets it when it plugs the Device in.
	vcomp = nullptr;
}

void ButtonDevice::Press() {
	if (state_.count < std::numeric_limits<std::uint16_t>::max()) {
		++state_.count;
	}
	if (state_.message != 0) {
		state_.pending = true;
	}
}

void ButtonDevice::Reset() {
	state_ = {};
	written_ = 0;
}

void ButtonDevice::SendCMD(const Word cmd) {
	if (cmd == 0) {
		state_.message = written_;
		if (state_.message == 0) {
			state_.pending = false;
		}
	}
}

void ButtonDevice::A(const Word value) {
	// The count only ever clears; what else is written is kept for command 0 to take as the message.
	written_ = value;
	if (value == 0) {
		state_.count = 0;
	}
}

bool ButtonDevice::DoesInterrupt(Word& msg) {
	if (state_.pending && state_.message != 0) {
		msg = state_.message;
		return true;
	}
	return false;
}

void ButtonDevice::IACK() { state_.pending = false; }

void ButtonDevice::GetState(void* ptr, std::size_t& size) const {
	if (ptr != nullptr && size >= sizeof(State)) {
		*static_cast<State*>(ptr) = state_;
		size = sizeof(State);
	}
}

bool ButtonDevice::SetState(const void* ptr, const std::size_t size) {
	if (ptr == nullptr || size < sizeof(State)) {
		return false;
	}
	state_ = *static_cast<const State*>(ptr);
	return true;
}

bool PressButtonDevice(const flecs::entity device) {
	const auto* runtime = device.try_get<DeviceRuntime>();
	const auto* slot = device.try_get<DeviceSlot>();
	const flecs::entity computer = device.target<WiredTo>();
	const auto* running = computer ? computer.try_get<ComputerRuntime>() : nullptr;
	if (runtime == nullptr || slot == nullptr || running == nullptr || !running->libraryComputer ||
		running->libraryComputer->GetDevice(slot->slot) != runtime->device) {
		return false;
	}
	const auto button = std::dynamic_pointer_cast<ButtonDevice>(runtime->device);
	if (!button) {
		return false;
	}
	button->Press();
	return true;
}

void RegisterButtonDevice(flecs::world& world) {
	world.observer("CreateButtonLibraryDevice")
		.with<Button>()
		.event(flecs::OnAdd)
		.each([](const flecs::entity e) { e.set<DeviceRuntime>({std::make_shared<ButtonDevice>()}); });
}

} // namespace trillek::computers
