#pragma once

#include <flecs.h>

#include "building/placing.hpp"

// The Ghost as both worlds hold it: the picture of where a Player's selected Part would go, which each Client draws
// (building/client/ghost_module.hpp). It is only a picture, so the Server validates nothing about where it is.
namespace trillek::building {

// Which of a Ghost's placements is meaningful.
enum class GhostKind { Part, Root };

// A Player's Ghost, a Stream Replicated Component on their Avatar: absent outside Build mode and changed only by
// SetGhost. Only the placement `kind` names is meaningful.
struct Ghost {
	GhostKind kind{GhostKind::Part};
	PlacePart part;
	PlaceRoot root;
};

// The Action Command that sets or clears the sender's Ghost: `ghost` when `shown`, none when not. Sent only when the
// Ghost changes. The Server keeps it unchecked but for a Part type that names a Part prefab. Registered as
// "set_ghost".
struct SetGhost {
	bool shown{false};
	Ghost ghost;
};

// Registers Ghost and SetGhost, and marks Ghost for Stream Replication. Called by BuildingModule.
void RegisterGhost(flecs::world& world);

} // namespace trillek::building
