#include "computers/server/computer_server_module.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <expected>
#include <format>
#include <fstream>

#include <dcpu16n/dcpu16n.hpp>
#include <spdlog/spdlog.h>
#include <tr3200/tr3200.hpp>
#include <vcomputer.hpp>

#include "computers/computer_module.hpp"
#include "computers/server/keyboard_device.hpp"
#include "computers/server/screen_device.hpp"
#include "engine/assets/assets_module.hpp"

namespace trillek::computers {

ComputerRuntime::ComputerRuntime() = default;
ComputerRuntime::ComputerRuntime(ComputerRuntime&&) noexcept = default;
// Not defaulted: the old library computer must power off and go before the ROM it points into is freed.
ComputerRuntime& ComputerRuntime::operator=(ComputerRuntime&& other) noexcept {
	if (this != &other) {
		if (libraryComputer) {
			libraryComputer->Off();
		}
		libraryComputer.reset();
		rom = std::move(other.rom);
		libraryComputer = std::move(other.libraryComputer);
		cycleCarry = other.cycleCarry;
		baseCycles = other.baseCycles;
	}
	return *this;
}

ComputerRuntime::~ComputerRuntime() {
	if (libraryComputer) {
		libraryComputer->Off();
	}
}

TickCycles CyclesForTick(const std::uint32_t rate, const std::uint32_t carry) {
	assert(rate > 0 && rate <= computer::BaseClock);
	const std::uint32_t total = computer::BaseClock + carry;
	return {.cycles = total / rate, .carry = total % rate};
}

namespace {

// Reads a ROM image through the Framework's asset resolution.
std::expected<std::vector<std::uint8_t>, std::string> ReadRom(const flecs::world& world, const std::string& rom) {
	if (!world.has<engine::platform::PlatformRef>()) {
		return std::unexpected("no Platform to resolve the asset directory");
	}
	const std::string path = engine::assets::ResolveAsset(world, rom);
	std::ifstream file(path, std::ios::binary | std::ios::ate);
	if (!file) {
		return std::unexpected(std::format("can't read ROM '{}'", path));
	}
	const auto size = static_cast<std::size_t>(file.tellg());
	if (size == 0 || size > computer::MAX_ROM_SIZE) {
		return std::unexpected(
			std::format("ROM '{}' is {} bytes; it must be 1 to {}", path, size, computer::MAX_ROM_SIZE)
		);
	}
	std::vector<std::uint8_t> bytes(size);
	file.seekg(0);
	file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
	if (!file) {
		return std::unexpected(std::format("can't read ROM '{}'", path));
	}
	return bytes;
}

std::unique_ptr<computer::ICPU> MakeCpu(const Cpu cpu) {
	// Each CPU at the library's default (nominal) clock, 100 kHz.
	switch (cpu) {
	case Cpu::tr3200: return std::make_unique<computer::TR3200>();
	case Cpu::dcpu16n: return std::make_unique<computer::DCPU16N>();
	}
	return nullptr;
}

using DeviceQuery = flecs::query<const DeviceSlot, const DeviceRuntime>;

// Plugs every Device wired to `computerEntity` that has its library device into its slot. A slot clash or an
// out-of-range slot skips that Device and logs both entities.
void PlugInDevices(
	const flecs::world& world, const DeviceQuery& devices, const flecs::entity computerEntity, computer::VComputer& vc
) {
	std::array<flecs::entity, computer::MAX_N_DEVICES> occupant{};
	devices.iter(world).set_var("computer", computerEntity).each(
		[&](const flecs::entity device, const DeviceSlot& slot, const DeviceRuntime& runtime) {
			if (slot.slot >= computer::MAX_N_DEVICES) {
				spdlog::error(
					"[Computer] Device '{}' wants slot {} of '{}', which has slots 0 to {} — skipping it",
					EntityPath(device),
					slot.slot,
					EntityPath(computerEntity),
					computer::MAX_N_DEVICES - 1
				);
				return;
			}
			if (occupant[slot.slot]) {
				spdlog::error(
					"[Computer] Device '{}' wants slot {} of '{}', which '{}' already has — skipping it",
					EntityPath(device),
					slot.slot,
					EntityPath(computerEntity),
					EntityPath(occupant[slot.slot])
				);
				return;
			}
			if (runtime.device && vc.AddDevice(slot.slot, runtime.device)) {
				occupant[slot.slot] = device;
			}
		}
	);
}

void Boot(const flecs::world& world, const DeviceQuery& devices, const flecs::entity e, const Computer& computer) {
	auto rom = ReadRom(world, computer.rom);
	if (!rom) {
		spdlog::error("[Computer] '{}' failed to boot: {}", EntityPath(e), rom.error());
		e.set<ComputerFault>({rom.error()});
		return;
	}

	ComputerRuntime runtime;
	runtime.rom = std::move(*rom);
	runtime.libraryComputer = std::make_unique<computer::VComputer>(computer.ramSize);
	runtime.libraryComputer->SetCPU(MakeCpu(computer.cpu));
	PlugInDevices(world, devices, e, *runtime.libraryComputer);
	runtime.libraryComputer->SetROM(runtime.rom.data(), runtime.rom.size());
	runtime.libraryComputer->On();
	e.set<ComputerRuntime>(std::move(runtime));
}

} // namespace

ComputerServerModule::ComputerServerModule(flecs::world& world) {
	world.import<ComputerModule>();
	world.module<ComputerServerModule>();

	world.component<ComputerRuntime>();
	world.component<ComputerFault>().member("reason", &ComputerFault::reason);
	world.component<DeviceRuntime>();
	world.component<DeviceTickSystem>();
	world.component<ComputerClock>()
		.member("rate", &ComputerClock::rate)
		.member("pending", &ComputerClock::pending)
		.member("ticks", &ComputerClock::ticks);
	world.set<ComputerClock>({});

	world.system("AdvanceComputerClock").kind(flecs::OnUpdate).run([](flecs::iter& it) {
		auto& clock = it.world().get_mut<ComputerClock>();
		clock.pending += static_cast<double>(it.delta_time()) * clock.rate;
		const double whole = std::floor(clock.pending);
		clock.pending -= whole;
		// Time beyond kMaxTicksPerFrame is dropped, so a long stall doesn't spiral.
		clock.ticks = static_cast<std::uint32_t>(std::min(whole, static_cast<double>(kMaxTicksPerFrame)));
	});

	// Matches a Computer once: booting adds ComputerRuntime or ComputerFault. Devices are found by the WiredTo pair.
	const DeviceQuery devices =
		world.query_builder<const DeviceSlot, const DeviceRuntime>().with<WiredTo>("$computer").build();
	world.system<const Computer>("BootComputers")
		.kind(flecs::OnUpdate)
		.without<ComputerRuntime>()
		.without<ComputerFault>()
		.read<WiredTo>(flecs::Wildcard)
		.each([devices](flecs::iter& it, const size_t i, const Computer& computer) {
			Boot(it.world(), devices, it.entity(i), computer);
		});

	// Each whole tick steps every Computer, then runs every Device type's per-tick system, so a Device sees each tick
	// (a Screen raises VSync 60 times a simulated second whatever the frame rate).
	const auto computers = world.query<ComputerRuntime>();
	const auto deviceTickSystems = world.query_builder().with(flecs::System).with<DeviceTickSystem>().build();
	world.system("StepComputers")
		.kind(flecs::OnUpdate)
		.write<ComputerRuntime>()
		.run([computers, deviceTickSystems](flecs::iter& it) {
			const flecs::world stage = it.world();
			const auto& clock = stage.get<ComputerClock>();
			for (std::uint32_t tick = 0; tick < clock.ticks; ++tick) {
				computers.iter(stage).each([&clock](ComputerRuntime& runtime) {
					if (!runtime.libraryComputer->isOn()) {
						return;
					}
					const auto [cycles, carry] = CyclesForTick(clock.rate, runtime.cycleCarry);
					runtime.libraryComputer->Tick(cycles);
					runtime.cycleCarry = carry;
					runtime.baseCycles += cycles;
				});
				deviceTickSystems.iter(stage).each([&stage](const flecs::entity system) {
					flecs::system{stage, system.id()}.run();
				});
			}
		});

	// Device types' library devices and per-tick systems. The Computer above never changes for a new one.
	RegisterScreenDevice(world);
	RegisterKeyboardDevice(world);
}

} // namespace trillek::computers
