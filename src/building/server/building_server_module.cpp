#include "building/server/building_server_module.hpp"

#include "building/building_module.hpp"
#include "building/part.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"
#include "netcode/server/netcode_server_module.hpp"
#include "netcode/server/replication.hpp"

namespace trillek::building {

namespace {

void StartStructure(const flecs::world& world, const PlaceRoot& command) {
	const flecs::entity prefab = world.lookup(std::string(kStructurePrefab).c_str());
	auto* replication = world.get<netcode::ReplicationRef>().replication;
	if (!prefab || !prefab.has(flecs::Prefab) || replication == nullptr) {
		engine::ecs::WorldLog(world).error("[Building] Can't start a Structure: no '{}' prefab or no Replication", kStructurePrefab);
		return;
	}
	const flecs::entity structure = world.entity().is_a(prefab);
	replication->Spawn(structure, kStructurePrefab);
	structure.set<StructurePose>({.origin = RootCellCenter(command), .yaw = command.yaw});
	structure.set<PartList>({.parts = {{.type = std::string(kRootPartType), .anchor = {}}}});
}

void GrowStructure(const flecs::world& world, const PlacePart& command, PartEntry placed) {
	const flecs::entity structure = FindStructure(world, command.structure);
	PartList list = structure.get<PartList>();
	list.parts.push_back(std::move(placed));
	structure.set<PartList>(std::move(list));
}

} // namespace

BuildingServerModule::BuildingServerModule(flecs::world& world) {
	world.import<BuildingModule>();
	world.import<netcode::NetcodeServerModule>();
	world.module<BuildingServerModule>();

	netcode::HandleCommand<PlaceRoot>(world, [](const flecs::entity avatar, const PlaceRoot& command) {
		const flecs::world stage = avatar.world();
		if (const auto checked = CheckPlaceRoot(avatar, command); !checked) {
			engine::ecs::WorldLog(stage).info(
				"[Building] Refused {} placing a Root Part at ({:.2f}, {:.2f}, {:.2f}): {}",
				avatar.name().c_str(),
				command.position.x,
				command.position.y,
				command.position.z,
				checked.error()
			);
			return;
		}
		StartStructure(stage, command);
	});

	netcode::HandleCommand<PlacePart>(world, [](const flecs::entity avatar, const PlacePart& command) {
		const flecs::world stage = avatar.world();
		auto checked = CheckPlacePart(avatar, command);
		if (!checked) {
			engine::ecs::WorldLog(stage).info(
				"[Building] Refused {} placing a '{}' on {} of Structure {}: {}",
				avatar.name().c_str(),
				command.type,
				PartName(command.anchor),
				command.structure.value,
				checked.error()
			);
			return;
		}
		GrowStructure(stage, command, std::move(*checked));
	});
}

} // namespace trillek::building
