#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>

#include "building/cell.hpp"

// Part state as both worlds hold it (ADR 0012): a per-Structure list of JSON payloads, one per Part whose Part type
// names a state kind, which replicates by Stream Replication beside the Part list, and the registry of the kinds that
// read them.
namespace trillek::building {

// The state of the Part anchored at `anchor`: `payload` is a JSON document only its Part type's state kind reads, such
// as a Door's `{"open":false}`.
struct PartStateEntry {
	Cell anchor;
	std::string payload;

	[[nodiscard]] bool operator==(const PartStateEntry&) const = default;
};

// Every Part state of a Structure, at most one entry per anchor Cell. The Server owns it: placing a Part whose type
// has state adds its entry with its kind's default in the same edit, and removing the Part drops it, so every stateful
// Part has exactly one entry. A Stream Replicated Component with the stream_list trait, so a change sends only the
// entry it changed; the order isn't replicated.
struct PartStates {
	std::vector<PartStateEntry> entries;
};

// One kind of Part state, which a Part type names in its `part` component (`"state": "door"`).
struct PartStateKind {
	// Whether `payload` is a payload of this kind.
	std::function<bool(std::string_view payload)> parse;
	// The payload a newly placed Part of this kind gets.
	std::string defaultPayload;
	// Makes the Part child `part` show `payload`, which it parses (the payload was validated on entry, so a failed parse is a
	// bug), in place: never respawning it. Runs in both worlds, on
	// the Tick the state changes and once a stateful Part is spawned.
	std::function<void(flecs::entity part, std::string_view payload)> apply;
};

// Registers the kind named `name` in this world. Call it before DefinePartPrefabs, which refuses a Part type naming a
// kind nobody registered.
void RegisterPartStateKind(flecs::world& world, std::string name, PartStateKind kind);

// The kind registered as `name`, or null.
[[nodiscard]] const PartStateKind* FindPartStateKind(const flecs::world& world, std::string_view name);

// The state kind of the Part type named `type`, or null for a type with no state or one the world doesn't have.
[[nodiscard]] const PartStateKind* StateKindOf(const flecs::world& world, std::string_view type);

// The entry of `entries` anchored at `anchor`, or null.
[[nodiscard]] PartStateEntry* FindStateEntry(std::vector<PartStateEntry>& entries, const Cell& anchor);
[[nodiscard]] const PartStateEntry* FindStateEntry(const std::vector<PartStateEntry>& entries, const Cell& anchor);

// The entry of `structure`'s Part states anchored at `anchor`, or none.
[[nodiscard]] std::optional<PartStateEntry> FindPartState(flecs::entity structure, const Cell& anchor);

// Calls its kind's apply on each Part child of `structure` whose entry differs from what was last applied to it, as
// its CellMap records. BuildStructure runs it after each build, and both worlds whenever PartStates is set.
void ApplyPartStates(flecs::entity structure);

// Registers PartStates and the kind registry, marks PartStates for Stream Replication, and adds the observer that runs
// ApplyPartStates. Called by BuildingModule.
void RegisterPartStates(flecs::world& world);

} // namespace trillek::building
