#include "building/wiring.hpp"

#include <algorithm>
#include <format>
#include <map>

#include "building/placing.hpp"
#include "building/structure.hpp"
#include "computers/computer_module.hpp"
#include "computers/button.hpp"
#include "computers/door_controller.hpp"
#include "computers/drive.hpp"
#include "computers/keyboard.hpp"
#include "computers/screen.hpp"
#include "netcode/commands.hpp"

namespace trillek::building {

namespace {

// The two Parts of a command and the Structure they are on.
struct Ends {
	flecs::entity structure;
	flecs::entity partA;
	flecs::entity partB;
};

std::expected<Ends, std::string> FindEnds(const flecs::world& world, const WireEnd& a, const WireEnd& b) {
	if (a.structure != b.structure) {
		return std::unexpected("the Parts are on different Structures");
	}
	const flecs::entity structure = FindStructure(world, a.structure);
	if (!structure || !structure.has<WireList>()) {
		return std::unexpected(std::format("there is no Structure with Network Id {}", a.structure.value));
	}
	if (a.anchor == b.anchor) {
		return std::unexpected("a Part can't be wired to itself");
	}
	const flecs::entity partA = FindPart(structure, a.anchor);
	const flecs::entity partB = FindPart(structure, b.anchor);
	if (!partA || !partB) {
		return std::unexpected(
			std::format("{} has no Part at {}", structure.name().c_str(), PartName(partA ? b.anchor : a.anchor))
		);
	}
	return Ends{structure, partA, partB};
}

std::size_t DeviceChildren(const flecs::entity part) {
	std::size_t count = 0;
	part.children([&](const flecs::entity child) {
		count += IsDeviceEntity(child) ? 1 : 0;
	});
	return count;
}

// A Device end may have one Wire to a Computer end, and a Computer end holds at most kComputerSlots Devices.
std::expected<void, std::string> CheckCapacity(
	const flecs::entity structure,
	const WireList& list,
	const flecs::entity computer,
	const flecs::entity device,
	const bool needRoom
) {
	std::size_t plugged = 0;
	for (const WireEntry& wire : list.wires) {
		const flecs::entity x = FindPart(structure, wire.a);
		const flecs::entity y = FindPart(structure, wire.b);
		if (!x || !y) {
			continue;
		}
		const WireKind kx = WireKindOf(x);
		const WireKind ky = WireKindOf(y);
		const bool xIsComputer = kx == WireKind::Computer && ky == WireKind::Device;
		const bool yIsComputer = ky == WireKind::Computer && kx == WireKind::Device;
		if (!xIsComputer && !yIsComputer) {
			continue;
		}
		const flecs::entity wiredComputer = xIsComputer ? x : y;
		const flecs::entity wiredDevice = xIsComputer ? y : x;
		if (wiredDevice == device) {
			return std::unexpected("it is already wired to a Computer");
		}
		if (wiredComputer == computer) {
			plugged += DeviceChildren(wiredDevice);
		}
	}
	if (needRoom && plugged + DeviceChildren(device) > kComputerSlots) {
		return std::unexpected("the Computer has no free slot");
	}
	return {};
}

std::expected<void, std::string> CheckBInRange(const flecs::entity placer, const flecs::entity partB) {
	const auto box = PartBoxOf(partB);
	if (!box) {
		return std::unexpected("the Part has no box");
	}
	return CheckRange(placer, *box);
}

// The Slots the Devices bundled in a Computer's own Part hold (a Vidstand's Screen and Keyboard).
std::set<std::uint32_t> BundledSlots(const flecs::entity computerPart) {
	std::set<std::uint32_t> slots;
	computerPart.children([&](const flecs::entity child) {
		if (const auto* slot = child.try_get<computers::DeviceSlot>(); slot != nullptr && IsDeviceEntity(child)) {
			slots.insert(slot->slot);
		}
	});
	return slots;
}

// The Wire of `structure` that joins the Device Part anchored at `device` to a Computer end, or null.
const WireEntry* WireOfDevice(const std::vector<WireEntry>& wires, const Cell& device, const ComputerWireOf& of) {
	for (const WireEntry& wire : wires) {
		if (const auto info = of(wire); info && info->device == device) {
			return &wire;
		}
	}
	return nullptr;
}

} // namespace

ComputerWireOf ComputerWiresOf(const flecs::entity structure) {
	return [structure](const WireEntry& wire) -> std::optional<ComputerWire> {
		const flecs::entity x = FindPart(structure, wire.a);
		const flecs::entity y = FindPart(structure, wire.b);
		if (!x || !y) {
			return std::nullopt;
		}
		const WireKind kx = WireKindOf(x);
		const WireKind ky = WireKindOf(y);
		if (kx == WireKind::Computer && ky == WireKind::Device) {
			return ComputerWire{.computer = wire.a, .device = wire.b, .bundled = BundledSlots(x)};
		}
		if (ky == WireKind::Computer && kx == WireKind::Device) {
			return ComputerWire{.computer = wire.b, .device = wire.a, .bundled = BundledSlots(y)};
		}
		return std::nullopt;
	};
}

std::expected<void, std::string> CheckSlot(const std::uint32_t slot, const std::set<std::uint32_t>& bundled) {
	if (slot >= kComputerSlots) {
		return std::unexpected(std::format("Slot {} is out of range, a Computer has Slots 0 to {}", slot, kComputerSlots - 1));
	}
	if (bundled.contains(slot)) {
		return std::unexpected(std::format("Slot {} is a bundled Device's", slot));
	}
	return {};
}

bool AssignSlots(std::vector<WireEntry>& wires, const ComputerWireOf& of) {
	// Per Computer: the Slots in use, which grow as Wires are given theirs.
	std::map<Cell, std::set<std::uint32_t>> taken;
	for (const WireEntry& wire : wires) {
		if (const auto info = of(wire)) {
			auto& slots = taken[info->computer];
			slots.insert(info->bundled.begin(), info->bundled.end());
			if (wire.slot) {
				slots.insert(*wire.slot);
			}
		}
	}
	bool gave = false;
	for (WireEntry& wire : wires) {
		const auto info = wire.slot ? std::nullopt : of(wire);
		if (!info) {
			continue;
		}
		if (const auto slot = LowestFreeSlot(taken[info->computer])) {
			taken[info->computer].insert(*slot);
			wire.slot = static_cast<std::uint8_t>(*slot);
			gave = true;
		}
	}
	return gave;
}

std::vector<WireEntry>
WiresWithPlaced(const std::vector<WireEntry>& wires, const WireEntry& placed, const ComputerWireOf& of) {
	const auto info = of(placed);
	std::vector<WireEntry> result;
	for (const WireEntry& wire : wires) {
		const auto other = info && wire.slot == placed.slot ? of(wire) : std::nullopt;
		if (!other || other->computer != info->computer) {
			result.push_back(wire);
		}
	}
	result.push_back(placed);
	return result;
}

std::optional<std::vector<WireEntry>>
WiresWithMoved(const std::vector<WireEntry>& wires, const Cell& device, const std::uint8_t slot, const ComputerWireOf& of) {
	const WireEntry* mover = WireOfDevice(wires, device, of);
	if (mover == nullptr) {
		return std::nullopt;
	}
	const Cell computer = of(*mover)->computer;
	std::optional<WireEntry> occupant;
	for (const WireEntry& wire : wires) {
		const auto info = of(wire);
		if (info && info->computer == computer && wire.slot == slot && &wire != mover) {
			occupant = wire;
		}
	}
	WireEntry moved = *mover;
	moved.slot = slot;
	if (occupant) {
		occupant->slot = mover->slot;
	}
	std::vector<WireEntry> result;
	for (const WireEntry& wire : wires) {
		if (&wire != mover && !(occupant && wire.a == occupant->a && wire.b == occupant->b)) {
			result.push_back(wire);
		}
	}
	result.push_back(moved);
	if (occupant) {
		result.push_back(*occupant);
	}
	return result;
}

WireEntry MakeWire(const Cell& x, const Cell& y) { return x < y ? WireEntry{x, y} : WireEntry{y, x}; }

bool HasWire(const WireList& list, const WireEntry& wire) {
	return std::ranges::any_of(list.wires, [&](const WireEntry& w) { return w.a == wire.a && w.b == wire.b; });
}

bool IsDeviceEntity(const flecs::entity entity) {
	return entity.has<computers::Screen>() || entity.has<computers::Keyboard>() || entity.has<computers::Drive>() ||
		   entity.has<computers::Button>() || entity.has<computers::DoorController>();
}

flecs::entity ComputerOf(const flecs::entity part) {
	flecs::entity found;
	part.children([&](const flecs::entity child) {
		if (!found && child.has<computers::Computer>()) {
			found = child;
		}
	});
	return found;
}

WireKind WireKindOf(const flecs::entity part) {
	if (ComputerOf(part)) {
		return WireKind::Computer;
	}
	return DeviceChildren(part) > 0 ? WireKind::Device : WireKind::None;
}

bool IsRunByComputer(const flecs::entity structure, const Cell& anchor) {
	const auto* list = structure.try_get<WireList>();
	if (list == nullptr) {
		return false;
	}
	return std::ranges::any_of(list->wires, [&](const WireEntry& wire) {
		if (wire.a != anchor && wire.b != anchor) {
			return false;
		}
		const flecs::entity other = FindPart(structure, wire.a == anchor ? wire.b : wire.a);
		return other && WireKindOf(other) == WireKind::Computer;
	});
}

std::optional<std::uint32_t> LowestFreeSlot(const std::set<std::uint32_t>& taken) {
	for (std::uint32_t slot = 0; slot < kComputerSlots; ++slot) {
		if (!taken.contains(slot)) {
			return slot;
		}
	}
	return std::nullopt;
}

std::expected<WireEntry, std::string> CheckPlaceWire(const flecs::entity placer, const PlaceWire& command) {
	const flecs::world world = WorldOf(placer.world());
	const auto ends = FindEnds(world, command.a, command.b);
	if (!ends) {
		return std::unexpected(ends.error());
	}
	const WireKind kindA = WireKindOf(ends->partA);
	const WireKind kindB = WireKindOf(ends->partB);
	if (kindA == WireKind::None || kindB == WireKind::None) {
		return std::unexpected("only Computers, Screens, Keyboards, Drives, Buttons and Doors can be wired");
	}
	WireEntry wire = MakeWire(command.a.anchor, command.b.anchor);
	const auto& list = ends->structure.get<WireList>();
	if (HasWire(list, wire)) {
		return std::unexpected("they are wired already");
	}
	if (command.slot) {
		if (kindA == kindB) {
			return std::unexpected("a Slot needs a Computer and a Device to wire");
		}
		const auto bundled = BundledSlots(kindA == WireKind::Computer ? ends->partA : ends->partB);
		if (const auto slotOk = CheckSlot(*command.slot, bundled); !slotOk) {
			return std::unexpected(slotOk.error());
		}
		wire.slot = command.slot;
	}
	if (kindA != kindB) {
		const bool aIsComputer = kindA == WireKind::Computer;
		const auto capacity = CheckCapacity(
			ends->structure, list, aIsComputer ? ends->partA : ends->partB, aIsComputer ? ends->partB : ends->partA,
			!command.slot
		);
		if (!capacity) {
			return std::unexpected(capacity.error());
		}
	}
	if (const auto inRange = CheckBInRange(placer, ends->partB); !inRange) {
		return std::unexpected(inRange.error());
	}
	return wire;
}

std::expected<void, std::string> CheckMoveDeviceSlot(const flecs::entity placer, const MoveDeviceSlot& command) {
	const flecs::world world = WorldOf(placer.world());
	const flecs::entity structure = FindStructure(world, command.structure);
	if (!structure || !structure.has<WireList>()) {
		return std::unexpected(std::format("there is no Structure with Network Id {}", command.structure.value));
	}
	const flecs::entity part = FindPart(structure, command.anchor);
	if (!part) {
		return std::unexpected(std::format("{} has no Part at {}", structure.name().c_str(), PartName(command.anchor)));
	}
	const auto of = ComputerWiresOf(structure);
	const auto& wires = structure.get<WireList>().wires;
	const WireEntry* wire = WireOfDevice(wires, command.anchor, of);
	if (wire == nullptr) {
		return std::unexpected("it isn't wired to a Computer");
	}
	if (const auto slotOk = CheckSlot(command.slot, of(*wire)->bundled); !slotOk) {
		return std::unexpected(slotOk.error());
	}
	if (wire->slot == command.slot) {
		return std::unexpected(std::format("it is in Slot {} already", command.slot));
	}
	return CheckBInRange(placer, part);
}

std::expected<WireEntry, std::string> CheckRemoveWire(const flecs::entity placer, const RemoveWire& command) {
	const flecs::world world = WorldOf(placer.world());
	const auto ends = FindEnds(world, command.a, command.b);
	if (!ends) {
		return std::unexpected(ends.error());
	}
	const WireEntry wire = MakeWire(command.a.anchor, command.b.anchor);
	if (!HasWire(ends->structure.get<WireList>(), wire)) {
		return std::unexpected("they are not wired");
	}
	if (const auto inRange = CheckBInRange(placer, ends->partB); !inRange) {
		return std::unexpected(inRange.error());
	}
	return wire;
}

void RegisterWiring(flecs::world& world) {
	// An optional Slot, as an integer on the wire and in a save: below 0 is none, above 255 is 255 (which no Computer has).
	world.component<std::optional<std::uint8_t>>("OptionalSlot")
		.opaque(flecs::I32)
		.assign_int([](std::optional<std::uint8_t>* slot, const std::int64_t value) {
			if (value < 0) {
				slot->reset();
			}
			else {
				*slot = static_cast<std::uint8_t>(std::min<std::int64_t>(value, 255));
			}
		})
		.assign_uint([](std::optional<std::uint8_t>* slot, const std::uint64_t value) {
			*slot = static_cast<std::uint8_t>(std::min<std::uint64_t>(value, 255));
		})
		.serialize([](const flecs::serializer* s, const std::optional<std::uint8_t>* slot) {
			const std::int32_t value = slot->has_value() ? static_cast<std::int32_t>(**slot) : -1;
			return s->value(flecs::I32, &value);
		});
	world.component<WireEntry>().member("a", &WireEntry::a).member("b", &WireEntry::b).member("slot", &WireEntry::slot);
	netcode::RegisterVector<WireEntry>(world);
	world.component<WireList>().member("wires", &WireList::wires);
	netcode::MarkReplicated<WireList, netcode::Stream>(world);
	netcode::MarkStreamList<WireList, WireEntry, &WireList::wires>(world);

	world.component<WireEnd>().member("structure", &WireEnd::structure).member("anchor", &WireEnd::anchor);
	world.component<PlaceWire>().member("a", &PlaceWire::a).member("b", &PlaceWire::b).member("slot", &PlaceWire::slot);
	world.component<MoveDeviceSlot>()
		.member("structure", &MoveDeviceSlot::structure)
		.member("anchor", &MoveDeviceSlot::anchor)
		.member("slot", &MoveDeviceSlot::slot);
	world.component<RemoveWire>().member("a", &RemoveWire::a).member("b", &RemoveWire::b);
	netcode::RegisterCommand<PlaceWire>(world, "place_wire", netcode::CommandKind::Action);
	netcode::RegisterCommand<RemoveWire>(world, "remove_wire", netcode::CommandKind::Action);
	netcode::RegisterCommand<MoveDeviceSlot>(world, "move_device_slot", netcode::CommandKind::Action);
}

} // namespace trillek::building
