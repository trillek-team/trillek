#include "building/server/part_state_server.hpp"

#include <utility>

#include "building/part_state.hpp"

namespace trillek::building {

void SetPartPayloads(const flecs::entity structure, const std::span<const PartPayload> writes) {
	PartStates states = structure.get<PartStates>();
	bool changed = false;
	for (const PartPayload& write : writes) {
		PartStateEntry* entry = FindStateEntry(states.entries, write.anchor);
		if (entry == nullptr || entry->payload == write.payload) {
			continue;
		}
		entry->payload = write.payload;
		changed = true;
	}
	if (changed) {
		structure.set<PartStates>(std::move(states));
	}
}

} // namespace trillek::building
