#pragma once

#include <cstdint>

#include <device.hpp>
#include <flecs.h>

namespace trillek::computers {

// The Button's library device: Trillek's own Device (type 0x10, subtype 0, device 1, vendor 0x7E11E600), free of the
// ECS so a bare VComputer can plug it in. Register A counts presses since it was cleared, saturating at 0xFFFF; writing
// 0 to A clears it and any other write leaves the count alone. Command 0 sets the interrupt message to the value last
// written to A (0 means none, and a 0 write clears the count too); no other command does anything. A press with a message set raises that interrupt, which stays pending until the CPU
// takes it (IACK). A reset, the Computer booting, clears the count and the message.
class ButtonDevice : public computer::Device {
public:
	static constexpr std::uint8_t kType = 0x10;
	static constexpr std::uint8_t kSubType = 0x00;
	static constexpr std::uint8_t kId = 0x01;
	static constexpr std::uint32_t kVendor = 0x7E11E600;

	// The state a save keeps.
	struct State {
		std::uint16_t count{0};
		std::uint16_t message{0};
		bool pending{false};
	};

	ButtonDevice();

	// One press: adds one to the count, and raises the interrupt when a message is set.
	void Press();

	[[nodiscard]] const State& Snapshot() const { return state_; }

	void Reset() override;
	void SendCMD(Word cmd) override;
	void A(Word value) override;
	Word A() override { return state_.count; }
	Byte DevType() const override { return kType; }
	Byte DevSubType() const override { return kSubType; }
	Byte DevID() const override { return kId; }
	DWord DevVendorID() const override { return kVendor; }
	bool DoesInterrupt(Word& msg) override;
	void IACK() override;
	void GetState(void* ptr, std::size_t& size) const override;
	bool SetState(const void* ptr, std::size_t size) override;

private:
	State state_;
	// The value last written to A, which command 0 takes as the message. Not saved: a Program writes it just before.
	Word written_{0};
};

// Presses the Button Device `device` (an entity with computers::Button), when its library device is plugged into a
// running Computer; a Button no Computer has wired, or whose Computer is off, ignores the press. Returns whether it
// reached the library device.
bool PressButtonDevice(flecs::entity device);

// Registers the Button Device type's Server half: the observer that creates its library device. Called by
// ComputerServerModule.
void RegisterButtonDevice(flecs::world& world);

} // namespace trillek::computers
