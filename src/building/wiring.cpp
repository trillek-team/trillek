#include "building/wiring.hpp"

#include <algorithm>
#include <format>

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
	const flecs::entity device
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
	if (plugged + DeviceChildren(device) > kComputerSlots) {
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

} // namespace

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
	const WireEntry wire = MakeWire(command.a.anchor, command.b.anchor);
	const auto& list = ends->structure.get<WireList>();
	if (HasWire(list, wire)) {
		return std::unexpected("they are wired already");
	}
	if (kindA != kindB) {
		const bool aIsComputer = kindA == WireKind::Computer;
		const auto capacity = CheckCapacity(
			ends->structure, list, aIsComputer ? ends->partA : ends->partB, aIsComputer ? ends->partB : ends->partA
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
	world.component<WireEntry>().member("a", &WireEntry::a).member("b", &WireEntry::b);
	netcode::RegisterVector<WireEntry>(world);
	world.component<WireList>().member("wires", &WireList::wires);
	netcode::MarkReplicated<WireList, netcode::Stream>(world);
	netcode::MarkStreamList<WireList, WireEntry, &WireList::wires>(world);

	world.component<WireEnd>().member("structure", &WireEnd::structure).member("anchor", &WireEnd::anchor);
	world.component<PlaceWire>().member("a", &PlaceWire::a).member("b", &PlaceWire::b);
	world.component<RemoveWire>().member("a", &RemoveWire::a).member("b", &RemoveWire::b);
	netcode::RegisterCommand<PlaceWire>(world, "place_wire", netcode::CommandKind::Action);
	netcode::RegisterCommand<RemoveWire>(world, "remove_wire", netcode::CommandKind::Action);
}

} // namespace trillek::building
