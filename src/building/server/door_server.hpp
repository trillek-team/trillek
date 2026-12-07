#pragma once

#include <span>

#include <flecs.h>

#include "building/cell.hpp"

// What the Server does to a Door's `door` Part state: the one place it is changed, for a Player's `set_door` and for a
// Door controller's command alike.
namespace trillek::building {

// One Door to set: its anchor Cell and the state wanted.
struct DoorRequest {
	Cell anchor;
	bool open{false};
};

// Sets the entries of the Doors `requests` name in `structure`'s PartStates, each to the state it asks for, in one
// write. A Door already in the state it asks for, or without an entry, changes nothing, and nothing is sent when no
// entry changed. The caller has checked who may ask (CheckSetDoor), or that nobody needs to (a Door controller).
void SetDoorStates(flecs::entity structure, std::span<const DoorRequest> requests);

// Registers the Server's per-Tick system for Door controllers, which StepComputers runs after each Tick's Computer
// step: it applies each controller's request to its Door with SetDoorStates and refreshes the register A of the others
// from the Door's state. Called by BuildingServerModule.
void RegisterDoorServer(flecs::world& world);

} // namespace trillek::building
