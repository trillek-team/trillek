#include "computers/server/computer_server_module.hpp"

#include <array>
#include <cassert>
#include <expected>
#include <format>
#include <fstream>

#include <dcpu16n/dcpu16n.hpp>
#include <tr3200/tr3200.hpp>
#include <vcomputer.hpp>

#include "building/wiring.hpp"
#include "computers/computer_module.hpp"
#include "computers/server/computer_record.hpp"
#include "computers/server/button_device.hpp"
#include "computers/server/door_controller_device.hpp"
#include "computers/server/drive_device.hpp"
#include "computers/server/keyboard_device.hpp"
#include "computers/server/screen_device.hpp"
#include "engine/ecs/registration.hpp"
#include "engine/engine.hpp"

namespace trillek::computers {

// Where the library maps each slot's enumeration block: base | slot << 8 (enum_and_ctrl_blk.cpp).
constexpr std::uint32_t kDeviceBlocksBase = 0x110000;

// The library's slots are the Wire plugging's slots (building/wiring.hpp).
static_assert(building::kComputerSlots == computer::MAX_N_DEVICES);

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
	if (!engine::ecs::HasSingleton<engine::platform::PlatformRef>(world)) {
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
	const flecs::world& world,
	const DeviceQuery& devices,
	const flecs::entity computerEntity,
	computer::VComputer& vc
) {
	std::array<flecs::entity, computer::MAX_N_DEVICES> occupant{};
	devices.iter(world)
		.set_var("computer", computerEntity)
		.each([&](const flecs::entity device, const DeviceSlot& slot, const DeviceRuntime& runtime) {
			if (slot.slot >= computer::MAX_N_DEVICES) {
				engine::ecs::Log(world).error(
					"[Computer] Device '{}' wants slot {} of '{}', which has slots 0 to {} — skipping it",
					EntityPath(device),
					slot.slot,
					EntityPath(computerEntity),
					computer::MAX_N_DEVICES - 1
				);
				return;
			}
			if (occupant[slot.slot]) {
				engine::ecs::Log(world).error(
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
		});
}

// Whether a sibling of `computer` is still waiting for WireDevicesToSiblings to wire it, so the Computer would boot
// without it. A Part placed in a Tick appears after that system has run, and gets wired in the next.
bool SiblingsStillUnwired(const flecs::entity computer) {
	bool waiting = false;
	if (const flecs::entity parent = computer.parent()) {
		parent.children([&](const flecs::entity sibling) { waiting = waiting || sibling.has<WiredToSibling>(); });
	}
	return waiting;
}

void Boot(const flecs::world& world, const DeviceQuery& devices, const flecs::entity e, const Computer& computer) {
	if (SiblingsStillUnwired(e)) {
		return;
	}
	auto rom = ReadRom(world, computer.rom);
	if (!rom) {
		engine::ecs::Log(world).error("[Computer] '{}' failed to boot: {}", EntityPath(e), rom.error());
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
	// After the Devices plug in and On() resets everything, so neither wipes what the record puts back.
	if (const auto* pending = e.try_get<PendingComputerRecord>()) {
		RestoreComputer(e, computer, runtime, pending->record);
		e.remove<PendingComputerRecord>();
	}
	e.set<ComputerRuntime>(std::move(runtime));
}

} // namespace

ComputerServerModule::ComputerServerModule(flecs::world& world) {
	world.import<ComputerModule>();
	world.import<engine::fixed_step::FixedStepModule>();
	world.module<ComputerServerModule>();

	world.component<ComputerRuntime>();
	world.component<ComputerFault>().member("reason", &ComputerFault::reason);
	world.component<DeviceRuntime>();
	world.component<DeviceTickSystem>();
	world.component<PendingComputerRecord>();
	world.component<CarriedComputerRecord>();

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
		})
		.add<engine::ecs::FixedStep>();

	// A Device that leaves its Computer (unwired, removed, or its Computer removed) comes out of the running Computer's
	// slot, if the slot is still its own, without a reboot. Flecs removes the pair when either end is destroyed, and
	// during a Computer's own destruction its runtime may already be gone, so every lookup is guarded.
	world.observer("UnplugDevice")
		.with<WiredTo>(flecs::Wildcard)
		.event(flecs::OnRemove)
		.each([](flecs::iter& it, const size_t i) {
			const flecs::entity device = it.entity(i);
			const flecs::entity computer = it.pair(0).second();
			const auto* slot = device.try_get<DeviceSlot>();
			const auto* deviceRuntime = device.try_get<DeviceRuntime>();
			const auto* runtime = computer.is_alive() ? computer.try_get<ComputerRuntime>() : nullptr;
			if (slot != nullptr && deviceRuntime != nullptr && runtime != nullptr && runtime->libraryComputer
				&& slot->slot < computer::MAX_N_DEVICES
				&& runtime->libraryComputer->GetDevice(slot->slot) == deviceRuntime->device) {
				// The library's RmDevice frees the slot's enumeration block but leaves its address listener registered
				// (its own TODO), so the program's next read of the slot would hit freed memory. Take the listener out
				// first; its id is the block's start address.
				runtime->libraryComputer->RmAddrListener(kDeviceBlocksBase | (slot->slot << 8));
				runtime->libraryComputer->RmDevice(slot->slot);
			}
		});

	// Each Tick steps every Computer by one Tick's cycles, then runs every Device type's per-tick system, so a Device
	// sees each Tick (a Screen raises VSync once per Tick whatever the Frame rate).
	const auto computers = world.query<ComputerRuntime>();
	const auto deviceTickSystems = world.query_builder().with(flecs::System).with<DeviceTickSystem>().build();
	world.system("StepComputers")
		.kind(flecs::OnUpdate)
		.write<ComputerRuntime>()
		.run([computers, deviceTickSystems](flecs::iter& it) {
			const flecs::world stage = it.world();
			// The Tick rate rather than it.delta_time(): CyclesForTick carries whole cycles exactly in 1/rate units.
			const auto rate = static_cast<std::uint32_t>(stage.get<engine::fixed_step::FixedStepConfig>().tick_rate);
			computers.iter(stage).each([rate](ComputerRuntime& runtime) {
				if (!runtime.libraryComputer->isOn()) {
					return;
				}
				const auto [cycles, carry] = CyclesForTick(rate, runtime.cycleCarry);
				runtime.libraryComputer->Tick(cycles);
				runtime.cycleCarry = carry;
				runtime.baseCycles += cycles;
			});
			deviceTickSystems.iter(stage).each([&stage](const flecs::entity system) {
				flecs::system{stage, system.id()}.run();
			});
		})
		.add<engine::ecs::FixedStep>();

	// Device types' library devices and per-tick systems. The Computer above never changes for a new one.
	RegisterScreenDevice(world);
	RegisterKeyboardDevice(world);
	RegisterDriveDevice(world);
	RegisterButtonDevice(world);
	RegisterDoorControllerDevice(world);
}

} // namespace trillek::computers
