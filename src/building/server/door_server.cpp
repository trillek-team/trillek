#include "building/server/door_server.hpp"

#include <map>
#include <vector>

#include "building/door.hpp"
#include "building/part_state.hpp"
#include "building/structure.hpp"
#include "computers/door_controller.hpp"
#include "computers/server/computer_server_module.hpp"
#include "computers/server/door_controller_device.hpp"

namespace trillek::building {

void SetDoorStates(const flecs::entity structure, const std::span<const DoorRequest> requests) {
	PartStates states = structure.get<PartStates>();
	bool changed = false;
	for (const DoorRequest& request : requests) {
		PartStateEntry* entry = FindStateEntry(states.entries, request.anchor);
		if (entry == nullptr || ParseDoor(entry->payload) == request.open) {
			continue;
		}
		entry->payload = DoorPayload(request.open);
		changed = true;
	}
	if (changed) {
		structure.set<PartStates>(std::move(states));
	}
}

void RegisterDoorServer(flecs::world& world) {
	// A system's changes are deferred, so every request of a Structure goes in one write, and a controller that took a
	// request keeps the A its command set until the next Tick reads the new state.
	world.system<const computers::DeviceRuntime>("RunDoorControllers")
		.kind(0)
		.with<computers::DoorController>()
		.run([](flecs::iter& it) {
			std::map<flecs::entity_t, std::vector<DoorRequest>> requests;
			while (it.next()) {
				const auto runtimes = it.field<const computers::DeviceRuntime>(0);
				for (const auto i : it) {
					const flecs::entity part = it.entity(i).parent();
					const auto entry = EntryOf(part);
					if (!entry || !runtimes[i].device) {
						continue;
					}
					const flecs::entity structure = part.parent();
					auto& device = static_cast<computers::DoorControllerDevice&>(*runtimes[i].device);
					if (const auto request = device.TakeRequest()) {
						requests[structure.id()].push_back({.anchor = entry->anchor, .open = *request});
						continue;
					}
					const auto state = FindPartState(structure, entry->anchor);
					if (const auto open = state ? ParseDoor(state->payload) : std::nullopt) {
						device.SetOpen(*open);
					}
				}
			}
			for (const auto& [id, list] : requests) {
				SetDoorStates(flecs::entity{it.world(), id}, list);
			}
		})
		.add<computers::DeviceTickSystem>();
}

} // namespace trillek::building
