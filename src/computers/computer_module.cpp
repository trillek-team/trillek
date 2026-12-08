#include "computers/computer_module.hpp"

#include <optional>

#include <nlohmann/json.hpp>

#include "aim/aim.hpp"
#include "computers/button.hpp"
#include "computers/door_controller.hpp"
#include "computers/drive.hpp"
#include "computers/focus.hpp"
#include "computers/keyboard.hpp"
#include "computers/screen.hpp"
#include "engine/engine.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::computers {

std::string EntityPath(const flecs::entity e) { return e.path("::", "").c_str(); }

namespace {

using json = nlohmann::json;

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
			engine::ecs::Log(e.world()).error(
				"[Computer] '{}' names an unknown cpu '{}' — skipping its computer",
				e.name().c_str(),
				cpuName
			);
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

// Turns each Device's level-data sibling name into the WiredTo pair.
void WireToSibling(const flecs::world& world, const flecs::entity device, const WiredToSibling& wired) {
	device.remove<WiredToSibling>();
	const flecs::entity parent = device.parent();
	const flecs::entity target = parent ? parent.lookup(wired.name.c_str()) : world.lookup(wired.name.c_str());
	if (!target) {
		engine::ecs::Log(world).error(
			"[Computer] Device '{}' is wired to '{}', which isn't its sibling — it stays unplugged",
			EntityPath(device),
			wired.name
		);
		return;
	}
	// Wired either way, so the pair shows in the Explorer; a target with no Computer never boots to plug it in.
	device.add<WiredTo>(target);
	if (!target.has<Computer>()) {
		engine::ecs::Log(world).error(
			"[Computer] Device '{}' is wired to '{}', which has no Computer — it stays unplugged",
			EntityPath(device),
			EntityPath(target)
		);
	}
}

} // namespace

ComputerModule::ComputerModule(flecs::world& world) {
	world.import<engine::core::CoreModule>();
	// Before this module's scope: ScreenOutput and ServerFocus are Replicated Components, and Focus has Commands.
	world.import<netcode::NetcodeModule>();
	// The Computer code logs through ecs::Log from systems and observers; a bare world (a test) has no EngineContext to
	// register the singleton first.
	world.component<engine::ecs::WorldLogger>();
	// Focus is entered on what the Avatar aims at, within its Interaction Range.
	world.import<aim::AimModule>();
	world.module<ComputerModule>();

	world.component<Cpu>().constant("tr3200", Cpu::tr3200).constant("dcpu16n", Cpu::dcpu16n);
	world.component<Computer>()
		.member("cpu", &Computer::cpu)
		.member("rom", &Computer::rom)
		.member("ram_size", &Computer::ramSize);
	world.component<DeviceSlot>().member("slot", &DeviceSlot::slot);
	world.component<WiredTo>().add(flecs::Relationship).add(flecs::Exclusive);
	world.component<WiredToSibling>().member("name", &WiredToSibling::name);

	// A no-op in a world without the Framework's LevelModule, so tests need no level setup.
	RegisterLevelLoaders(world);

	// Runs once the level's entities exist, so a Device's sibling can come before or after it in the file. On the Tick,
	// in OnLoad, because the wiring is simulation state: the ComputerServerModule's BootComputers reads it later in the
	// same Tick.
	world.system<const WiredToSibling>("WireDevicesToSiblings")
		.kind(flecs::OnLoad)
		.write<WiredTo>(flecs::Wildcard)
		.each([](flecs::iter& it, const size_t i, const WiredToSibling& wired) {
			WireToSibling(it.world(), it.entity(i), wired);
		})
		.add<engine::ecs::FixedStep>();

	// Device types. A new one is its own file and one line here, and one in ComputerServerModule for its library device.
	RegisterScreen(world);
	RegisterKeyboard(world);
	RegisterDrive(world);
	RegisterButton(world);
	RegisterDoorController(world);
	// After the Keyboard, whose keystrokes the Type Command carries.
	RegisterFocus(world);
}

} // namespace trillek::computers
