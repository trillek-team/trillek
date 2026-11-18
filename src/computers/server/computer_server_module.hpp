#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <flecs.h>

// The vcomputer library's types, declared here so its headers stay out of Trillek's public headers.
namespace trillek::computer {
class VComputer;
class Device;
} // namespace trillek::computer

namespace trillek::computers {

// A booted Computer's running state. A Local Component, never replicated, and registered without members, so the
// Explorer shows only that it exists. The library keeps a pointer into the ROM bytes, so `rom` must outlive
// `libraryComputer` (it is declared first) and never reallocate (a move keeps its buffer). The destructor powers the
// Computer off before releasing it.
struct ComputerRuntime {
	std::vector<std::uint8_t> rom;
	std::unique_ptr<computer::VComputer> libraryComputer;
	// The fraction of a base-clock cycle carried to the next Tick, in 1/rate units (see CyclesForTick).
	std::uint32_t cycleCarry{0};
	// Every base-clock cycle run since boot.
	std::uint64_t baseCycles{0};

	ComputerRuntime();
	ComputerRuntime(ComputerRuntime&&) noexcept;
	ComputerRuntime& operator=(ComputerRuntime&&) noexcept;
	ComputerRuntime(const ComputerRuntime&) = delete;
	ComputerRuntime& operator=(const ComputerRuntime&) = delete;
	~ComputerRuntime();
};

// Why a Computer failed to boot. It stays unbooted, and the rest of the scene runs on.
struct ComputerFault {
	std::string reason;
};

// A Device's library device, created by its Device type's observer. Shared ownership: the library's computer holds it
// too once plugged in, so a Computer and its Devices can be torn down in either order.
struct DeviceRuntime {
	std::shared_ptr<computer::Device> device;
};

// Tags a Device type's per-tick system. Register it with `.kind(0)` so it stays out of the pipeline; StepComputers
// runs it once after every Tick's Computer step instead.
struct DeviceTickSystem {};

struct TickCycles {
	std::uint32_t cycles;
	std::uint32_t carry;
};

// The base-clock cycles (1 MHz) one Tick at `rate` Hz runs, given the carry from the previous Tick. The cycles
// are whole and the remainder carries, so `rate` ticks always run exactly 1,000,000 cycles.
[[nodiscard]] TickCycles CyclesForTick(std::uint32_t rate, std::uint32_t carry);

// Server Module that boots each Computer's ROM, plugs in the Devices wired to it and, on each Tick of the Framework's
// fixed step, steps it by one Tick's worth of its CPU's cycles and then runs each Device type's per-tick system. A
// Computer with a PendingComputerRecord (computer_record.hpp) boots into the saved state instead of a cold boot. Its
// systems are FixedStep, so pausing the world freezes the Computers too. It creates each Device's library device. It
// reads and writes only the Computer and Device components, never Transform, render, input or Player components, so it
// runs headless. Imports ComputerModule and the Framework's FixedStepModule.
class ComputerServerModule {
public:
	explicit ComputerServerModule(flecs::world& world);
};

} // namespace trillek::computers
