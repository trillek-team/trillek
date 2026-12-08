#pragma once

#include <span>
#include <string>

#include <flecs.h>

#include "building/cell.hpp"

// The one place the Server writes a Part's state, whatever its kind: a Door's `set_door` and its Door controller's
// command, a Drive's `set_drive_disk`.
namespace trillek::building {

// One Part's new state payload.
struct PartPayload {
	Cell anchor;
	std::string payload;
};

// Sets the PartStates entries of the Parts `writes` name in `structure` to the payloads they carry, in one write. A Part
// without an entry, or whose entry already holds the payload, changes nothing, and nothing is sent when no entry
// changed. The caller has checked that the payloads parse for their kinds and who may ask.
void SetPartPayloads(flecs::entity structure, std::span<const PartPayload> writes);

} // namespace trillek::building
