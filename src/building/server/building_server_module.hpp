#pragma once

#include <flecs.h>

namespace trillek::building {

// Server Module for building: handles PlaceRoot. A Command CheckPlaceRoot accepts starts a Structure: an instance of
// the `structure` prefab, spawned through Replication (ReplicationRef) so every Client builds its own, with its pose
// and a Part list holding the Root Part at Cell (0, 0, 0). A refused Command is logged and changes nothing.
class BuildingServerModule {
public:
	explicit BuildingServerModule(flecs::world& world);
};

} // namespace trillek::building
