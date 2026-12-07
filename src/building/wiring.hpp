#pragma once

#include <cstdint>
#include <expected>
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

// One Wire: the anchor Cells of the two Parts it joins, always stored with `a < b`, so a pair has one encoding.
struct WireEntry {
	Cell a;
	Cell b;

	[[nodiscard]] bool operator==(const WireEntry&) const = default;
};

// The Wire joining the Parts anchored at `x` and `y`, normalized.
[[nodiscard]] WireEntry MakeWire(const Cell& x, const Cell& y);

// Every Wire of a Structure. A Stream Replicated Component with the stream_list trait, so wiring sends one entry; the
// Server derives each Device's (WiredTo, computer) pair and slot from it, and a Client only reads it.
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

// The Action Command that wires two Parts. `b` is the end picked last. Registered as "place_wire".
struct PlaceWire {
	WireEnd a;
	WireEnd b;
};

// The Action Command that removes the Wire between two Parts. Registered as "remove_wire".
struct RemoveWire {
	WireEnd a;
	WireEnd b;
};

// What a Part is for wiring: a Computer end when it has a child with `computers::Computer`, else a Device end when it
// has a child with a Screen, Keyboard or Drive, else not wireable.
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

// Whether the Avatar `placer` may wire the Parts `command` names, and the Wire it adds, or why not, checked in order:
// both Structures exist and are the same one; both Parts exist and differ; both are wireable; no Wire joins them
// already; for a Computer end and a Device end, the Device has no Wire to a Computer end yet and the Computer end has
// room for its Devices (counted from the Wire list); `b`'s Part box is in range.
[[nodiscard]] std::expected<WireEntry, std::string> CheckPlaceWire(flecs::entity placer, const PlaceWire& command);

// Whether the Avatar `placer` may remove the Wire `command` names, and which, or why not: the Structure, both Parts and
// the Wire exist, and `b`'s Part box is in range.
[[nodiscard]] std::expected<WireEntry, std::string> CheckRemoveWire(flecs::entity placer, const RemoveWire& command);

// Registers WireList, WireEntry and the two Commands. Called by BuildingModule.
void RegisterWiring(flecs::world& world);

} // namespace trillek::building
