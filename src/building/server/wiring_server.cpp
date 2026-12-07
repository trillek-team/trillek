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

// The Slots a Computer's Wires and bundled Devices hold, by Computer entity.
using ClaimedSlots = std::map<flecs::entity_t, std::set<std::uint32_t>>;

// Plugs `devicePart`'s Devices into `computerPart`'s Computer: the first into the Wire's Slot, a Part's others (none today)
// into the lowest Slot nothing else wants. A Device already plugged there stays; one in another Slot of the same Computer
// moves to the Wire's. Either reboots a Computer that has booted, which plugs every Device in when it boots again.
void PlugWire(
	const flecs::world& world,
	const flecs::entity computerPart,
	const flecs::entity devicePart,
	const WireEntry& wire,
	ClaimedSlots& claimed
) {
	const flecs::entity computer = ComputerOf(computerPart);
	if (!computer || !wire.slot) {
		return;
	}
	bool first = true;
	for (const flecs::entity device : DevicesOf(devicePart)) {
		const bool wireSlot = first;
		first = false;
		if (const auto* held = device.try_get<computers::DeviceSlot>(); wireSlot && held != nullptr &&
			device.target<computers::WiredTo>() == computer) {
			if (held->slot != *wire.slot) {
				device.set<computers::DeviceSlot>({*wire.slot});
				computer.remove<computers::ComputerRuntime>();
			}
			continue;
		}
		if (device.target<computers::WiredTo>()) {
			continue;
		}
		std::uint32_t slot = *wire.slot;
		if (!wireSlot) {
			std::set<std::uint32_t> taken = SlotsTaken(world, computer);
			taken.insert(claimed[computer.id()].begin(), claimed[computer.id()].end());
			const auto free = LowestFreeSlot(taken);
			if (!free) {
				engine::ecs::Log(world).error(
					"[Building] '{}' has no free slot for '{}'", computers::EntityPath(computer), computers::EntityPath(device)
				);
				continue;
			}
			slot = *free;
			claimed[computer.id()].insert(slot);
		}
		device.set<computers::DeviceSlot>({slot});
		device.add<computers::WiredTo>(computer);
		device.add<PluggedByWire>();
		computer.remove<computers::ComputerRuntime>();
	}
}

void ReconcileStructure(const flecs::world& world, const flecs::entity structure, ClaimedSlots& claimed) {
	AssignWireSlots(structure);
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
			PlugWire(world, x, y, wire, claimed);
		}
		else if (ky == WireKind::Computer && kx == WireKind::Device) {
			PlugWire(world, y, x, wire, claimed);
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

void AssignWireSlots(const flecs::entity structure) {
	WireList list = structure.get<WireList>();
	if (AssignSlots(list.wires, ComputerWiresOf(structure))) {
		structure.set<WireList>(std::move(list));
	}
}

void RegisterWiringServer(flecs::world& world) {
	world.component<PluggedByWire>();

	netcode::HandleCommand<PlaceWire>(world, [](const flecs::entity avatar, const PlaceWire& command) {
		const flecs::world stage = avatar.world();
		const auto checked = CheckPlaceWire(avatar, command);
		if (!checked) {
			engine::ecs::Log(stage).info(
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
		if (checked->slot) {
			list.wires = WiresWithPlaced(list.wires, *checked, ComputerWiresOf(structure));
		}
		else {
			list.wires.push_back(*checked);
		}
		structure.set<WireList>(std::move(list));
		AssignWireSlots(structure);
	});

	netcode::HandleCommand<MoveDeviceSlot>(world, [](const flecs::entity avatar, const MoveDeviceSlot& command) {
		const flecs::world stage = avatar.world();
		if (const auto checked = CheckMoveDeviceSlot(avatar, command); !checked) {
			engine::ecs::Log(stage).info(
				"[Building] Refused {} moving {} of Structure {} to Slot {}: {}",
				avatar.name().c_str(),
				PartName(command.anchor),
				command.structure.value,
				command.slot,
				checked.error()
			);
			return;
		}
		const flecs::entity structure = FindStructure(stage, command.structure);
		WireList list = structure.get<WireList>();
		if (auto moved = WiresWithMoved(list.wires, command.anchor, command.slot, ComputerWiresOf(structure))) {
			list.wires = std::move(*moved);
			structure.set<WireList>(std::move(list));
		}
	});

	netcode::HandleCommand<RemoveWire>(world, [](const flecs::entity avatar, const RemoveWire& command) {
		const flecs::world stage = avatar.world();
		const auto checked = CheckRemoveWire(avatar, command);
		if (!checked) {
			engine::ecs::Log(stage).info(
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
