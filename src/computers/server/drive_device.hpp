#pragma once

#include <cstdint>

#include <devices/m5fdd.hpp>
#include <flecs.h>

namespace trillek::computers {

// A Drive Device's library device: vcomputer's M5FDD, plus the interrupt message a program set with command 0, which
// the library keeps private and a save has to carry. Which Disk it holds is the Disk's (building/server/drive_server.hpp).
class DriveDevice : public computer::m5fdd::M5FDD {
public:
	// The state a save keeps.
	struct State {
		std::uint16_t message{0};
	};

	DriveDevice();

	[[nodiscard]] Word Message() const { return message_; }

	// What a program does to set the message: A = `message`, then command 0. Does nothing until a Computer has plugged
	// the Drive in, which the library's SendCMD requires.
	void SetMessage(Word message);

	void Reset() override;
	void SendCMD(Word cmd) override;
	void GetState(void* ptr, std::size_t& size) const override;
	bool SetState(const void* ptr, std::size_t size) override;

private:
	Word message_{0};
};

// Registers the Drive Device type's Server half: the observer that creates its library device, a DriveDevice. Called by
// ComputerServerModule.
void RegisterDriveDevice(flecs::world& world);

} // namespace trillek::computers
