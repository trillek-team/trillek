#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <flecs.h>

#include "building/cell.hpp"
#include "netcode/netcode_module.hpp"

// Wiring as both worlds check it: a Structure's Wire list, the Commands that edit it, and the one validation function
// each Command's Client pre-check and the Server share. What a Wire does (plugging a Device into a Computer's slot) is
// the Server's, in building/server/wiring_server.hpp.
namespace trillek::building {

// How many Devices one Computer holds: the library's slots, 0 to 31.
inline constexpr std::uint32_t kComputerSlots = 32;

// One Wire: the anchor Cells of the two Parts it joins, always stored with `a < b`, so a pair has one encoding. A Wire
// between a Computer end and a Device end carries the Slot its Device plugs into; any other Wire carries none, and an
// old save's Wires have none until the Server assigns one. What makes it the same Wire (HasWire, removal) is its two
// ends alone; `==` also compares the Slot, because the stream list's diff must see a Slot change.
struct WireEntry {
	Cell a;
	Cell b;
	std::optional<std::uint8_t> slot;

	[[nodiscard]] bool operator==(const WireEntry&) const = default;
};

// The Wire joining the Parts anchored at `x` and `y`, normalized.
[[nodiscard]] WireEntry MakeWire(const Cell& x, const Cell& y);

// Every Wire of a Structure. A Stream Replicated Component with the stream_list trait, so wiring sends one entry; the
// Server plugs each Device into the Slot its Wire carries (WiredTo and DeviceSlot), and a Client only reads it.
struct WireList {
	std::vector<WireEntry> wires;
};

// Whether `list` holds the Wire `wire`, which is normalized (MakeWire).
[[nodiscard]] bool HasWire(const WireList& list, const WireEntry& wire);

// Whether `entity` is a Device: it has a Screen, a Keyboard, a Drive, a Button or a Door controller.
[[nodiscard]] bool IsDeviceEntity(flecs::entity entity);

// One end of a Wire as a Command names it: a Part, by its Structure's Network Id and its anchor Cell.
struct WireEnd {
	netcode::NetworkId structure;
	Cell anchor;

	[[nodiscard]] bool operator==(const WireEnd&) const = default;
};

// The Action Command that wires two Parts. `b` is the end picked last. With a `slot` it plugs the Device into that Slot
// of the Computer (the Wire already there goes); without, the Server picks the lowest free one. Registered as "place_wire".
struct PlaceWire {
	WireEnd a;
	WireEnd b;
	std::optional<std::uint8_t> slot;
};

// The Action Command that moves a wired Device to another Slot of its Computer: the Device's Part, by its Structure's
// Network Id and its anchor Cell. A Device already in that Slot takes the mover's old one. Registered as "move_device_slot".
struct MoveDeviceSlot {
	netcode::NetworkId structure;
	Cell anchor;
	std::uint8_t slot{0};
};

// The Action Command that removes the Wire between two Parts. Registered as "remove_wire".
struct RemoveWire {
	WireEnd a;
	WireEnd b;
};

// What a Part is for wiring: a Computer end when it has a child with `computers::Computer`, else a Device end when it
// has a child with a Screen, Keyboard, Drive, Button or Door controller, else not wireable.
enum class WireKind { None, Computer, Device };

[[nodiscard]] WireKind WireKindOf(flecs::entity part);

// The Part's child with `computers::Computer`, or a null entity.
[[nodiscard]] flecs::entity ComputerOf(flecs::entity part);

// Whether the Part anchored at `anchor` in `structure` is Run by a Computer: a Wire in the Structure's WireList joins it
// to a Computer end. Read from the Wire list alone, so it holds while the Computer is off or faulted, and a Client
// answers it as the Server does.
[[nodiscard]] bool IsRunByComputer(flecs::entity structure, const Cell& anchor);

// The lowest slot not in `taken`, or none when all kComputerSlots are taken.
[[nodiscard]] std::optional<std::uint32_t> LowestFreeSlot(const std::set<std::uint32_t>& taken);

// A Computer–Device Wire as the Slot functions see it: the anchors of its two ends, and the Slots the Computer's bundled
// Devices (a Vidstand's) hold, which no Wire may use.
struct ComputerWire {
	Cell computer;
	Cell device;
	std::set<std::uint32_t> bundled;
};

// What a Structure says about a Wire: its ComputerWire, or none when it isn't a Computer–Device Wire.
using ComputerWireOf = std::function<std::optional<ComputerWire>(const WireEntry&)>;

// The ComputerWireOf of `structure`, read from its Parts. A Wire whose Part is missing is none.
[[nodiscard]] ComputerWireOf ComputerWiresOf(flecs::entity structure);

// Whether a Wire may carry `slot`: it is below kComputerSlots and not in `bundled`.
[[nodiscard]] std::expected<void, std::string> CheckSlot(std::uint32_t slot, const std::set<std::uint32_t>& bundled);

// Gives each Computer–Device Wire in `wires` that has no Slot the lowest free one of its Computer, in list order, skipping
// Slots on other Wires and bundled ones. A Wire of a full Computer stays without. True when it gave any.
bool AssignSlots(std::vector<WireEntry>& wires, const ComputerWireOf& of);

// `wires` with `placed` (which has a Slot) added last and the Wire already in that Slot of the same Computer taken out.
[[nodiscard]] std::vector<WireEntry>
WiresWithPlaced(const std::vector<WireEntry>& wires, const WireEntry& placed, const ComputerWireOf& of);

// `wires` with the Device at `device` moved to `slot`: its Wire and, when another Device holds `slot`, that Device's
// Wire, which takes the mover's old Slot, both put last. None when `device` has no Computer–Device Wire.
[[nodiscard]] std::optional<std::vector<WireEntry>>
WiresWithMoved(const std::vector<WireEntry>& wires, const Cell& device, std::uint8_t slot, const ComputerWireOf& of);

// Whether the Avatar `placer` may wire the Parts `command` names, and the Wire it adds, or why not, checked in order:
// both Structures exist and are the same one; both Parts exist and differ; both are wireable; no Wire joins them
// already; for a Computer end and a Device end, the Device has no Wire to a Computer end yet and the Computer end has
// room for its Devices (counted from the Wire list); `b`'s Part box is in range. With a Slot, also: the pair is a Computer
// and a Device, and the Slot is in range and no bundled Device's (the room is then never short: the Slot's Wire goes).
// The Wire returned carries the command's Slot.
[[nodiscard]] std::expected<WireEntry, std::string> CheckPlaceWire(flecs::entity placer, const PlaceWire& command);

// Whether the Avatar `placer` may move the Device `command` names: the Structure and Part exist, the Part is a Device
// end wired to a Computer end, `slot` is in range, no bundled Device's, and not where the Device already is, and the
// Part's box is in range.
[[nodiscard]] std::expected<void, std::string> CheckMoveDeviceSlot(flecs::entity placer, const MoveDeviceSlot& command);

// Whether the Avatar `placer` may remove the Wire `command` names, and which, or why not: the Structure, both Parts and
// the Wire exist, and `b`'s Part box is in range.
[[nodiscard]] std::expected<WireEntry, std::string> CheckRemoveWire(flecs::entity placer, const RemoveWire& command);

// Registers WireList, WireEntry and the three Commands. Called by BuildingModule.
void RegisterWiring(flecs::world& world);

} // namespace trillek::building
