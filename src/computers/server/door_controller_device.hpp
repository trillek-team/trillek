#pragma once

#include <cstdint>
#include <optional>

#include <device.hpp>
#include <flecs.h>

namespace trillek::computers {

// The Door controller's library device: Trillek's own Device (type 0x12, subtype 0, device 1, vendor 0x7E11E600), free
// of the ECS so a bare VComputer can plug it in. Register A reads 0 closed or 1 open; a write to it is ignored. Command
// 1 asks for the Door open and command 2 closed, and sets A at once; no other command does anything. The ask waits in
// the device for TakeRequest, which the Server's per-Tick system calls to change the Door's Part state; the same system
// calls SetOpen each Tick to refresh A from that state. No interrupt, no moving state. The device has no state of its
// own to save.
class DoorControllerDevice : public computer::Device {
public:
	static constexpr std::uint8_t kType = 0x12;
	static constexpr std::uint8_t kSubType = 0x00;
	static constexpr std::uint8_t kId = 0x01;
	static constexpr std::uint32_t kVendor = 0x7E11E600;

	DoorControllerDevice();

	// Sets A from the Door's state. Also how a test starts the Door open.
	void SetOpen(bool open) { open_ = open; }

	// The open (true) or close (false) the program last asked for since the previous call, or none. Takes it.
	[[nodiscard]] std::optional<bool> TakeRequest();

	void Reset() override;
	void SendCMD(Word cmd) override;
	Word A() override { return open_ ? 1 : 0; }
	Byte DevType() const override { return kType; }
	Byte DevSubType() const override { return kSubType; }
	Byte DevID() const override { return kId; }
	DWord DevVendorID() const override { return kVendor; }
	void GetState(void* ptr, std::size_t& size) const override;
	bool SetState(const void* ptr, std::size_t size) override;

private:
	bool open_{false};
	std::optional<bool> request_;
};

// Registers the Door controller Device type's Server half: the observer that creates its library device. Called by
// ComputerServerModule.
void RegisterDoorControllerDevice(flecs::world& world);

} // namespace trillek::computers
