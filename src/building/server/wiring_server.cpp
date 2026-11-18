#include "building/server/wiring_server.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/computer_module.hpp"
#include "computers/keyboard.hpp"
#include "computers/screen.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"

namespace trillek::building {

namespace {

std::vector<flecs::entity> DevicesOf(const flecs::entity part) {
	std::vector<flecs::entity> devices;
	part.children([&](const flecs::entity child) {
		if (IsDeviceEntity(child)) {
			devices.push_back(child);
		}
	});
	return devices;
}


// Whether the Wire list of the Structure `device`'s Part is on still joins it to the Part of `computer`.
bool StillWired(const flecs::entity device, const flecs::entity computer) {
	if (!computer || !computer.is_alive()) {
		return false;
	}
	const flecs::entity devicePart = device.parent();
	const flecs::entity computerPart = computer.parent();
	const flecs::entity structure = devicePart ? devicePart.parent() : flecs::entity{};
	const auto* list = structure ? structure.try_get<WireList>() : nullptr;
	const auto deviceEntry = EntryOf(devicePart);
	const auto computerEntry = EntryOf(computerPart);
	return list != nullptr && deviceEntry && computerEntry && computerPart.parent() == structure
		&& HasWire(*list, MakeWire(deviceEntry->anchor, computerEntry->anchor));
}

void Unplug(const flecs::entity device) {
	const flecs::entity computer = device.target<computers::WiredTo>();
	// The OnRemove observer on the pair takes the library device out of a running Computer.
	if (computer) {
		device.remove<computers::WiredTo>(computer);
	}
	device.remove<computers::DeviceSlot>();
	device.remove<PluggedByWire>();
	if (const auto* output = device.try_get<computers::ScreenOutput>()) {
		computers::ScreenOutput blank;
		blank.revision = output->revision + 1;
		device.set<computers::ScreenOutput>(blank);
	}
}

std::set<std::uint32_t> SlotsTaken(const flecs::world& world, const flecs::entity computer) {
	std::set<std::uint32_t> taken;
	world.query_builder<const computers::DeviceSlot>()
		.with<computers::WiredTo>(computer)
		.build()
		.each([&](const computers::DeviceSlot& slot) { taken.insert(slot.slot); });
	return taken;
}

// The slots handed out in one reconcile pass, by Computer. A Device just given a slot may not show in SlotsTaken until the
// pass ends, so a pass that plugs several (a loaded save) would otherwise hand them all the same one.
using ClaimedSlots = std::map<flecs::entity_t, std::set<std::uint32_t>>;

void PlugWire(
	const flecs::world& world,
	const flecs::entity computerPart,
	const flecs::entity devicePart,
	ClaimedSlots& claimed
) {
	const flecs::entity computer = ComputerOf(computerPart);
	if (!computer) {
		return;
	}
	for (const flecs::entity device : DevicesOf(devicePart)) {
		if (device.target<computers::WiredTo>()) {
			continue;
		}
		std::set<std::uint32_t> taken = SlotsTaken(world, computer);
		taken.insert(claimed[computer.id()].begin(), claimed[computer.id()].end());
		const auto slot = LowestFreeSlot(taken);
		if (!slot) {
			engine::ecs::WorldLog(world).error(
				"[Building] '{}' has no free slot for '{}'", computers::EntityPath(computer), computers::EntityPath(device)
			);
			continue;
		}
		claimed[computer.id()].insert(*slot);
		device.set<computers::DeviceSlot>({*slot});
		device.add<computers::WiredTo>(computer);
		device.add<PluggedByWire>();
		// A Computer that has booted starts over, with fresh RAM and CPU, and plugs every Device in when it boots again.
		computer.remove<computers::ComputerRuntime>();
	}
}

void ReconcileStructure(const flecs::world& world, const flecs::entity structure, ClaimedSlots& claimed) {
	const WireList list = structure.get<WireList>();
	for (const WireEntry& wire : list.wires) {
		const flecs::entity x = FindPart(structure, wire.a);
		const flecs::entity y = FindPart(structure, wire.b);
		if (!x || !y) {
			continue;
		}
		const WireKind kx = WireKindOf(x);
		const WireKind ky = WireKindOf(y);
		if (kx == WireKind::Computer && ky == WireKind::Device) {
			PlugWire(world, x, y, claimed);
		}
		else if (ky == WireKind::Computer && kx == WireKind::Device) {
			PlugWire(world, y, x, claimed);
		}
	}
}

void PlugWiredDevices(const flecs::world& world, const flecs::query<>& plugged, const flecs::query<>& structures) {
	// Collected first: plugging changes the tables being iterated.
	std::vector<flecs::entity> toCheck;
	plugged.each([&](const flecs::entity device) { toCheck.push_back(device); });
	for (const flecs::entity device : toCheck) {
		if (!StillWired(device, device.target<computers::WiredTo>())) {
			Unplug(device);
		}
	}
	std::vector<flecs::entity> toReconcile;
	structures.each([&](const flecs::entity structure) { toReconcile.push_back(structure); });
	ClaimedSlots claimed;
	for (const flecs::entity structure : toReconcile) {
		ReconcileStructure(world, structure, claimed);
	}
}

} // namespace

void RegisterWiringServer(flecs::world& world) {
	world.component<PluggedByWire>();

	netcode::HandleCommand<PlaceWire>(world, [](const flecs::entity avatar, const PlaceWire& command) {
		const flecs::world stage = avatar.world();
		const auto checked = CheckPlaceWire(avatar, command);
		if (!checked) {
			engine::ecs::WorldLog(stage).info(
				"[Building] Refused {} wiring {} to {} of Structure {}: {}",
				avatar.name().c_str(),
				PartName(command.a.anchor),
				PartName(command.b.anchor),
				command.a.structure.value,
				checked.error()
			);
			return;
		}
		const flecs::entity structure = FindStructure(stage, command.a.structure);
		WireList list = structure.get<WireList>();
		list.wires.push_back(*checked);
		structure.set<WireList>(std::move(list));
	});

	netcode::HandleCommand<RemoveWire>(world, [](const flecs::entity avatar, const RemoveWire& command) {
		const flecs::world stage = avatar.world();
		const auto checked = CheckRemoveWire(avatar, command);
		if (!checked) {
			engine::ecs::WorldLog(stage).info(
				"[Building] Refused {} unwiring {} from {} of Structure {}: {}",
				avatar.name().c_str(),
				PartName(command.a.anchor),
				PartName(command.b.anchor),
				command.a.structure.value,
				checked.error()
			);
			return;
		}
		const flecs::entity structure = FindStructure(stage, command.a.structure);
		WireList list = structure.get<WireList>();
		std::erase_if(list.wires, [&](const WireEntry& wire) { return wire.a == checked->a && wire.b == checked->b; });
		structure.set<WireList>(std::move(list));
	});

	const auto plugged = world.query_builder().with<PluggedByWire>().build();
	const auto structures = world.query_builder().with<Structure>().with<WireList>().build();
	world.system("PlugWiredDevices")
		.kind(flecs::PreUpdate)
		.immediate()
		.run([plugged, structures](flecs::iter& it) { PlugWiredDevices(it.world(), plugged, structures); })
		.add<engine::ecs::FixedStep>();
}

} // namespace trillek::building
