#include "building/building_module.hpp"

#include "aim/aim.hpp"
#include "avatar/avatar_module.hpp"
#include "building/button.hpp"
#include "building/door.hpp"
#include "building/drive.hpp"
#include "building/ghost.hpp"
#include "building/part.hpp"
#include "building/part_state.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/computer_module.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::building {

BuildingModule::BuildingModule(flecs::world& world) {
	// Core reflects glm's vectors, which the pose, Connection Points and PlaceRoot hold.
	world.import<engine::core::CoreModule>();
	world.import<engine::spatial::SpatialModule>();
	world.import<netcode::NetcodeModule>();
	world.import<aim::AimModule>();
	world.import<avatar::AvatarModule>();
	// Wireable Parts are found by their Devices' components.
	world.import<computers::ComputerModule>();
	world.module<BuildingModule>();

	RegisterPartTypes(world);
	RegisterPartStates(world);
	RegisterDoors(world);
	RegisterDrives(world);
	RegisterButtons(world);
	RegisterStructures(world);
	RegisterPlacing(world);
	RegisterWiring(world);
	RegisterGhost(world);
}

std::expected<void, std::string> DefineBuildingPrefabs(flecs::world& world) {
	if (const auto structure = levels::DefinePrefab(world, kStructurePrefab, kStructurePrefabPath); !structure) {
		return std::unexpected(structure.error());
	}
	return DefinePartPrefabs(world);
}

} // namespace trillek::building
