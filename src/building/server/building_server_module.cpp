#include "building/server/building_server_module.hpp"

#include <algorithm>
#include <cassert>
#include <span>

#include "building/building_module.hpp"
#include "building/button.hpp"
#include "building/door.hpp"
#include "building/drive.hpp"
#include "building/ghost.hpp"
#include "building/part.hpp"
#include "building/part_state.hpp"
#include "building/placing.hpp"
#include "building/server/door_server.hpp"
#include "building/server/drive_server.hpp"
#include "building/server/wiring_server.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/button.hpp"
#include "computers/computer_module.hpp"
#include "computers/keyboard.hpp"
#include "computers/screen.hpp"
#include "computers/server/button_device.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"
#include "netcode/server/netcode_server_module.hpp"
#include "netcode/server/replication.hpp"

namespace trillek::building {

flecs::entity StartStructure(
	const flecs::world& world,
	const StructurePose& pose,
	PartList parts,
	WireList wires,
	const std::optional<std::uint32_t> key,
	PartStates states
) {
	const flecs::entity prefab = world.lookup(std::string(kStructurePrefab).c_str());
	auto* replication = world.get<netcode::ReplicationRef>().replication;
	if (!prefab || !prefab.has(flecs::Prefab) || replication == nullptr) {
		engine::ecs::Log(world).error("[Building] Can't start a Structure: no '{}' prefab or no Replication", kStructurePrefab);
		return {};
	}
	const flecs::entity structure = world.entity().is_a(prefab);
	auto& counter = world.get_mut<SaveKeyCounter>();
	const std::uint32_t assigned = key.value_or(counter.next);
	counter.next = std::max(counter.next, assigned + 1);
	structure.set<SaveKey>({assigned});
	replication->Spawn(structure, kStructurePrefab);
	structure.set<StructurePose>(pose);
	// Every stateful Part has exactly one entry from the first Tick: a Part the given states miss gets its kind's default.
	for (const PartEntry& part : parts.parts) {
		const PartStateKind* kind = StateKindOf(world, part.type);
		if (kind != nullptr && FindStateEntry(states.entries, part.anchor) == nullptr) {
			states.entries.push_back({.anchor = part.anchor, .payload = kind->defaultPayload});
		}
	}
	structure.set<PartStates>(std::move(states));
	structure.set<WireList>(std::move(wires));
	structure.set<PartList>(std::move(parts));
	return structure;
}

namespace {

// A Part whose type has state gets its kind's default entry in the same edit that places it.
void GrowStructure(const flecs::world& world, const PlacePart& command, PartEntry placed) {
	const flecs::entity structure = FindStructure(world, command.structure);
	// DefinePartPrefabs refused a Part type naming an unregistered kind, so a type with state has its kind.
	if (const PartStateKind* kind = StateKindOf(world, placed.type)) {
		PartStates states = structure.get<PartStates>();
		states.entries.push_back({.anchor = placed.anchor, .payload = kind->defaultPayload});
		structure.set<PartStates>(std::move(states));
	}
	PartList list = structure.get<PartList>();
	list.parts.push_back(std::move(placed));
	structure.set<PartList>(std::move(list));
}

// Binds `device` by its path, if it is inside a Part child.
void BindPartDevice(const flecs::entity device) {
	const flecs::world world = device.world();
	auto* replication = world.get<netcode::ReplicationRef>().replication;
	if (replication != nullptr && EntryOf(device.parent())) {
		replication->Bind(device);
	}
}

// Forgets the Network Id of every Device bound inside the Part child `part`, before it is destroyed, so no id is reused.
void ForgetDevicesIn(const flecs::world& world, const flecs::entity part) {
	auto* replication = world.get<netcode::ReplicationRef>().replication;
	part.children([&](const flecs::entity device) {
		if (const auto* id = device.try_get<netcode::NetworkId>()) {
			replication->Forget(*id);
		}
	});
}

// Takes the Part at `command.anchor` out of the Structure; the last Part ends the Structure, which is forgotten first so
// its Network Id is never reused.
void ShrinkStructure(const flecs::world& world, const RemovePart& command) {
	const flecs::entity structure = FindStructure(world, command.structure);
	PartList list = structure.get<PartList>();
	// CheckRemovePart lets the Root Part go only as the last Part, so the one entry left is the Root Part.
	if (list.parts.size() == 1) {
		world.get<netcode::ReplicationRef>().replication->Forget(command.structure);
		structure.destruct();
		return;
	}
	ForgetDevicesIn(world, FindPart(structure, command.anchor));
	std::erase_if(list.parts, [&](const PartEntry& entry) { return entry.anchor == command.anchor; });
	structure.set<PartList>(std::move(list));
	// Its state goes with it.
	PartStates states = structure.get<PartStates>();
	if (std::erase_if(states.entries, [&](const PartStateEntry& entry) { return entry.anchor == command.anchor; }) > 0) {
		structure.set<PartStates>(std::move(states));
	}
	// Its Wires go with it, and the reconcile unplugs what they plugged.
	WireList wires = structure.get<WireList>();
	const auto dropped =
		std::erase_if(wires.wires, [&](const WireEntry& wire) { return wire.a == command.anchor || wire.b == command.anchor; });
	if (dropped > 0) {
		structure.set<WireList>(std::move(wires));
	}
}

} // namespace

BuildingServerModule::BuildingServerModule(flecs::world& world) {
	world.import<BuildingModule>();
	world.import<computers::ComputerModule>();
	world.import<computers::ComputerServerModule>();
	world.import<netcode::NetcodeServerModule>();
	world.module<BuildingServerModule>();
	world.component<SaveKey>();
	world.component<SaveKeyCounter>();
	world.set<SaveKeyCounter>({});

	netcode::HandleCommand<PlaceRoot>(world, [](const flecs::entity avatar, const PlaceRoot& command) {
		const flecs::world stage = avatar.world();
		if (const auto checked = CheckPlaceRoot(avatar, command); !checked) {
			engine::ecs::Log(stage).info(
				"[Building] Refused {} placing a Root Part at ({:.2f}, {:.2f}, {:.2f}): {}",
				avatar.name().c_str(),
				command.position.x,
				command.position.y,
				command.position.z,
				checked.error()
			);
			return;
		}
		StartStructure(
			stage,
			{.origin = RootCellCenter(command), .yaw = command.yaw},
			{.parts = {{.type = std::string(kRootPartType), .anchor = {}}}},
			{}
		);
	});

	netcode::HandleCommand<PlacePart>(world, [](const flecs::entity avatar, const PlacePart& command) {
		const flecs::world stage = avatar.world();
		auto checked = CheckPlacePart(avatar, command);
		if (!checked) {
			engine::ecs::Log(stage).info(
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

	netcode::HandleCommand<RemovePart>(world, [](const flecs::entity avatar, const RemovePart& command) {
		const flecs::world stage = avatar.world();
		if (const auto checked = CheckRemovePart(avatar, command); !checked) {
			engine::ecs::Log(stage).info(
				"[Building] Refused {} removing {} of Structure {}: {}",
				avatar.name().c_str(),
				PartName(command.anchor),
				command.structure.value,
				checked.error()
			);
			return;
		}
		ShrinkStructure(stage, command);
	});

	// No Prediction: the using Client follows the replicated entry like every other Client.
	netcode::HandleCommand<SetDoor>(world, [](const flecs::entity avatar, const SetDoor& command) {
		const flecs::world stage = avatar.world();
		if (const auto checked = CheckSetDoor(avatar, command); !checked) {
			engine::ecs::Log(stage).info(
				"[Building] Refused {} setting {} of Structure {}: {}",
				avatar.name().c_str(),
				PartName(command.anchor),
				command.structure.value,
				checked.error()
			);
			return;
		}
		const DoorRequest request{.anchor = command.anchor, .open = command.open};
		SetDoorStates(FindStructure(stage, command.structure), std::span{&request, 1});
	});

	// No Prediction: the using Client follows the replicated Part state like every other Client. The Drive's apply
	// (RegisterDriveServer) rewrites its working copy and inserts it.
	netcode::HandleCommand<SetDriveDisk>(world, [](const flecs::entity avatar, const SetDriveDisk& command) {
		const flecs::world stage = avatar.world();
		if (const auto checked = CheckSetDriveDisk(avatar, command); !checked) {
			engine::ecs::Log(stage).info(
				"[Building] Refused {} setting the Disk of {} of Structure {}: {}",
				avatar.name().c_str(),
				PartName(command.anchor),
				command.structure.value,
				checked.error()
			);
			return;
		}
		const flecs::entity structure = FindStructure(stage, command.structure);
		PartStates states = structure.get<PartStates>();
		PartStateEntry* entry = FindStateEntry(states.entries, command.anchor);
		const std::string payload = DrivePayload(command.disk);
		if (entry == nullptr || entry->payload == payload) {
			return;
		}
		entry->payload = payload;
		structure.set<PartStates>(std::move(states));
	});

	// No Prediction: a press is a fact only the Server holds, in the Button's Device. A Button no Computer has wired, or
	// whose Computer is off, takes the press and does nothing with it.
	netcode::HandleCommand<PressButton>(world, [](const flecs::entity avatar, const PressButton& command) {
		const flecs::world stage = avatar.world();
		if (const auto checked = CheckPressButton(avatar, command); !checked) {
			engine::ecs::Log(stage).info(
				"[Building] Refused {} pressing {} of Structure {}: {}",
				avatar.name().c_str(),
				PartName(command.anchor),
				command.structure.value,
				checked.error()
			);
			return;
		}
		FindPart(FindStructure(stage, command.structure), command.anchor).children([](const flecs::entity child) {
			if (child.has<computers::Button>()) {
				computers::PressButtonDevice(child);
			}
		});
	});

	// A Part's Device children exist only after the Part list change that makes them is applied, so they are bound here
	// rather than in the PlacePart handler. A Screen binds for its ScreenOutput and a Keyboard for ServerFocus. Level
	// Devices have their ids from BindLevel, which `without` skips, and a Computer entity gets none. A binding sent a
	// Tick after the Part list still arrives after it, which is all a Client needs to find the Device by path.
	world.system<const computers::Screen>("BindPartDevices")
		.kind(flecs::PostUpdate)
		.without<netcode::NetworkId>()
		.each([](const flecs::entity device, const computers::Screen&) { BindPartDevice(device); })
		.add<engine::ecs::FixedStep>();
	world.system<const computers::Keyboard>("BindPartKeyboards")
		.kind(flecs::PostUpdate)
		.without<netcode::NetworkId>()
		.each([](const flecs::entity device, const computers::Keyboard&) { BindPartDevice(device); })
		.add<engine::ecs::FixedStep>();

	RegisterWiringServer(world);
	RegisterDriveServer(world);
	RegisterDoorServer(world);

	// A Ghost is only a picture: all that is kept from it is a Part type that names a Part prefab.
	netcode::HandleCommand<SetGhost>(world, [](const flecs::entity avatar, const SetGhost& command) {
		const bool unknownType =
			command.ghost.kind == GhostKind::Part && !FindPartPrefab(WorldOf(avatar.world()), command.ghost.part.type);
		if (!command.shown || unknownType) {
			avatar.remove<Ghost>();
			return;
		}
		avatar.set<Ghost>(command.ghost);
	});
}

} // namespace trillek::building
