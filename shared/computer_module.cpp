#include "shared/computer_module.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <expected>
#include <format>
#include <fstream>
#include <optional>

#include <dcpu16n/dcpu16n.hpp>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <tr3200/tr3200.hpp>
#include <vcomputer.hpp>

#include "engine/assets/assets_module.hpp"
#include "engine/core/core_module.hpp"
#include "engine/level/level_module.hpp"
#include "shared/keyboard.hpp"
#include "shared/screen.hpp"

namespace trillek::shared {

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

using json = nlohmann::json;

// An entity's path for a log line, without the leading separator: "HangarSceneRoot::vidstand_a::screen".
std::string EntityPath(const flecs::entity e) {
	return e.path("::", "").c_str();
}

std::optional<Cpu> ParseCpu(const std::string_view name) {
	if (name == "tr3200") {
		return Cpu::tr3200;
	}
	if (name == "dcpu16n") {
		return Cpu::dcpu16n;
	}
	return std::nullopt;
}

void RegisterLevelLoaders(const flecs::world& world) {
	engine::level::RegisterComponentLoader(world, "computer", [](const flecs::entity e, const json& j) {
		Computer computer{};
		const auto cpuName = j.value("cpu", std::string{"tr3200"});
		const auto cpu = ParseCpu(cpuName);
		if (!cpu) {
			spdlog::error("[Computer] '{}' names an unknown cpu '{}' — skipping its computer", e.name().c_str(), cpuName);
			return;
		}
		computer.cpu = *cpu;
		computer.rom = j.value("rom", computer.rom);
		computer.ramSize = j.value("ram_size", computer.ramSize);
		e.set<Computer>(computer);
	});
	engine::level::RegisterComponentLoader(world, "device_slot", [](const flecs::entity e, const json& j) {
		e.set<DeviceSlot>({j.get<std::uint32_t>()});
	});
	engine::level::RegisterComponentLoader(world, "wired_to", [](const flecs::entity e, const json& j) {
		e.set<WiredToSibling>({j.get<std::string>()});
	});
}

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

// Turns each Device's level-data sibling name into the WiredTo pair.
void WireToSibling(const flecs::world& world, const flecs::entity device, const WiredToSibling& wired) {
	device.remove<WiredToSibling>();
	const flecs::entity parent = device.parent();
	const flecs::entity target = parent ? parent.lookup(wired.name.c_str()) : world.lookup(wired.name.c_str());
	if (!target) {
		spdlog::error(
			"[Computer] Device '{}' is wired to '{}', which isn't its sibling — it stays unplugged",
			EntityPath(device),
			wired.name
		);
		return;
	}
	// Wired either way, so the pair shows in the Explorer; a target with no Computer never boots to plug it in.
	device.add<WiredTo>(target);
	if (!target.has<Computer>()) {
		spdlog::error(
			"[Computer] Device '{}' is wired to '{}', which has no Computer — it stays unplugged",
			EntityPath(device),
			EntityPath(target)
		);
	}
}

} // namespace

ComputerModule::ComputerModule(flecs::world& world) {
	world.import<engine::core::CoreModule>();
	world.module<ComputerModule>();

	world.component<Cpu>().constant("tr3200", Cpu::tr3200).constant("dcpu16n", Cpu::dcpu16n);
	world.component<Computer>()
		.member("cpu", &Computer::cpu)
		.member("rom", &Computer::rom)
		.member("ram_size", &Computer::ramSize);
	world.component<ComputerRuntime>();
	world.component<ComputerFault>().member("reason", &ComputerFault::reason);
	world.component<DeviceSlot>().member("slot", &DeviceSlot::slot);
	world.component<WiredTo>().add(flecs::Relationship).add(flecs::Exclusive);
	world.component<WiredToSibling>().member("name", &WiredToSibling::name);
	world.component<DeviceRuntime>();
	world.component<DeviceTickSystem>();
	world.component<ComputerClock>()
		.member("rate", &ComputerClock::rate)
		.member("pending", &ComputerClock::pending)
		.member("ticks", &ComputerClock::ticks);
	world.set<ComputerClock>({});

	// A no-op in a world without the Framework's LevelModule, so tests need no level setup.
	RegisterLevelLoaders(world);

	// Runs once the level's entities exist, so a Device's sibling can come before or after it in the file.
	world.system<const WiredToSibling>("WireDevicesToSiblings")
		.kind(flecs::OnLoad)
		.write<WiredTo>(flecs::Wildcard)
		.each([](flecs::iter& it, const size_t i, const WiredToSibling& wired) {
			WireToSibling(it.world(), it.entity(i), wired);
		});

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

	// Device types. A new one is its own file and one line here; the Computer above never changes for it.
	RegisterScreen(world);
	RegisterKeyboard(world);
}

} // namespace trillek::shared
