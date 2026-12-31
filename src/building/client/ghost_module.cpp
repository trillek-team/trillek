#include "building/client/ghost_module.hpp"

#include <optional>
#include <string>
#include <vector>

#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/euler_angles.hpp>

#include "avatar/avatar_module.hpp"
#include "building/building_module.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/orientation.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "computers/focus.hpp"
#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::building {

namespace {

using engine::render::Material;
using engine::render::Translucent;
using engine::render::UseMesh;
using engine::spatial::Transform;

// Where a Ghost's root stands and how it is turned (Euler, as Transform has it), and which Part type it shows.
struct GhostPose {
	std::string type;
	glm::vec3 position{0.0F};
	glm::vec3 rotation{0.0F};
};

// A Part Ghost's pose, from its Structure's pose and the snapped entry, as SpawnPart poses a Part child; none when
// this Client doesn't hold what it names.
std::optional<GhostPose> PartPose(const flecs::world& world, const PlacePart& part) {
	const flecs::entity structure = FindStructure(world, part.structure);
	const auto* pose = structure ? structure.try_get<StructurePose>() : nullptr;
	const flecs::entity prefab = FindPartPrefab(world, part.type);
	const auto snapped = pose != nullptr && prefab ? SnapPlacement(world, part) : std::nullopt;
	if (!snapped) {
		return std::nullopt;
	}
	const Cell footprint = OrientedFootprint(prefab.get<PartType>().footprint, snapped->orientation);
	const glm::mat3 turn =
		glm::mat3_cast(glm::angleAxis(pose->yaw, glm::vec3{0.0F, 1.0F, 0.0F})) * OrientationMatrix(snapped->orientation);
	float z = 0.0F;
	float y = 0.0F;
	float x = 0.0F;
	glm::extractEulerAngleZYX(glm::mat4(turn), z, y, x);
	return GhostPose{
		.type = part.type,
		.position = GridToWorld(*pose, PartCenter(snapped->anchor, footprint)),
		.rotation = {x, y, z},
	};
}

std::optional<GhostPose> RootPose(const flecs::world& world, const PlaceRoot& root) {
	if (!FindPartPrefab(world, kRootPartType)) {
		return std::nullopt;
	}
	return GhostPose{.type = std::string(kRootPartType), .position = RootCellCenter(root), .rotation = {0.0F, root.yaw, 0.0F}};
}

std::optional<GhostPose> PoseOf(const flecs::world& world, const Ghost& ghost) {
	return ghost.kind == GhostKind::Root ? RootPose(world, ghost.root) : PartPose(world, ghost.part);
}

Material GhostMaterial(const engine::core::Rgba color) { return {.color = color, .cast_shadow = false, .unlit = true}; }

// One translucent entity under `root` showing the mesh of `source` (a Part prefab or one of its children) at the local
// `transform`, scaled to the Ghost's size.
flecs::entity SpawnGhostMesh(const flecs::world& world, const flecs::entity root, const flecs::entity source, Transform transform) {
	transform.scale *= kGhostScale;
	return world.entity()
		.child_of(root)
		.set<Transform>(transform)
		.add<UseMesh>(source.target<UseMesh>())
		.set<Material>(GhostMaterial(kGhostRemote))
		.add<Translucent>();
}

GhostDraw BuildGhost(const flecs::world& world, const std::string& type) {
	const flecs::entity prefab = FindPartPrefab(world, type);
	GhostDraw draw{.type = type, .root = world.entity().set<Transform>({}), .parts = {}};
	if (prefab.has<UseMesh>(flecs::Wildcard)) {
		draw.parts.push_back(SpawnGhostMesh(world, draw.root, prefab, {}));
	}
	prefab.children([&](const flecs::entity child) {
		if (child.has<UseMesh>(flecs::Wildcard)) {
			const auto* local = child.try_get<Transform>();
			draw.parts.push_back(SpawnGhostMesh(world, draw.root, child, local != nullptr ? *local : Transform{}));
		}
	});
	return draw;
}

void Recolor(const std::vector<flecs::entity>& parts, const engine::core::Rgba color) {
	for (const flecs::entity part : parts) {
		part.set<Material>(GhostMaterial(color));
	}
}

// Shows `avatar`'s Ghost at `pose` in `color`, building its entities when the Part type changes; otherwise only the
// root moves and the parts are recolored.
void ShowGhost(const flecs::entity avatar, const GhostPose& pose, const engine::core::Rgba color) {
	const flecs::world world = avatar.world();
	const Transform at{.position = pose.position, .rotation = pose.rotation};
	const auto* drawn = avatar.try_get<GhostDraw>();
	if (drawn == nullptr || drawn->type != pose.type) {
		// Setting GhostDraw over the old one fires no OnRemove, so the old entities go here.
		if (drawn != nullptr && drawn->root.is_alive()) {
			drawn->root.destruct();
		}
		GhostDraw draw = BuildGhost(world, pose.type);
		draw.root.set<Transform>(at);
		Recolor(draw.parts, color);
		avatar.set<GhostDraw>(std::move(draw));
		return;
	}
	drawn->root.set<Transform>(at);
	Recolor(drawn->parts, color);
}

void HideGhost(const flecs::entity avatar) {
	if (avatar.has<GhostDraw>()) {
		avatar.remove<GhostDraw>();
	}
}

bool SameGhost(const SetGhost& a, const SetGhost& b) {
	if (a.shown != b.shown) {
		return false;
	}
	if (!a.shown) {
		return true;
	}
	return a.ghost.kind == b.ghost.kind
		&& (a.ghost.kind == GhostKind::Root ? a.ghost.root == b.ghost.root : a.ghost.part == b.ghost.part);
}

// The Ghost the own Player's Build mode gives now, or none.
std::optional<Ghost> WantedGhost(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	const auto& mode = world.get<BuildMode>();
	if (!mode.active || avatar.has<computers::Focus>(flecs::Wildcard)) {
		return std::nullopt;
	}
	if (kPartTypes[mode.selected] == kRootPartType) {
		if (const auto root = RootPlacement(world, mode, avatar.get<movement::ViewAngles>().yaw)) {
			return Ghost{.kind = GhostKind::Root, .part = {}, .root = *root};
		}
		return std::nullopt;
	}
	if (const auto part = PartPlacement(world, mode)) {
		return Ghost{.kind = GhostKind::Part, .part = *part, .root = {}};
	}
	return std::nullopt;
}

void UpdateOwnGhost(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	const auto wanted = WantedGhost(avatar);
	const SetGhost command{.shown = wanted.has_value(), .ghost = wanted.value_or(Ghost{})};
	auto& sent = world.get_mut<GhostSent>();
	if (!SameGhost(command, sent.last)) {
		netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
		sent.last = command;
	}
	const auto pose = wanted ? PoseOf(world, *wanted) : std::nullopt;
	if (!pose) {
		HideGhost(avatar);
		return;
	}
	const bool accepted = wanted->kind == GhostKind::Root ? CheckPlaceRoot(avatar, wanted->root).has_value()
														  : CheckPlacePart(avatar, wanted->part).has_value();
	ShowGhost(avatar, *pose, accepted ? kGhostAccepted : kGhostRefused);
}

void DrawRemoteGhost(const flecs::entity avatar) {
	const auto* ghost = avatar.try_get<Ghost>();
	const auto pose = ghost != nullptr ? PoseOf(avatar.world(), *ghost) : std::nullopt;
	if (pose) {
		ShowGhost(avatar, *pose, kGhostRemote);
	}
	else {
		HideGhost(avatar);
	}
}

} // namespace

GhostModule::GhostModule(flecs::world& world) {
	world.import<BuildingModule>();
	world.import<netcode::NetcodeClientModule>();
	world.import<BuildModeModule>();
	world.module<GhostModule>();

	world.component<GhostDraw>();
	world.component<GhostSent>();
	world.set<GhostSent>({});

	// The Ghost's entities go with the Avatar they belong to, or when its Ghost is taken down.
	world.observer<const GhostDraw>("DestroyGhostEntities")
		.event(flecs::OnRemove)
		.each([](flecs::iter& it, size_t, const GhostDraw& draw) {
			if (draw.root.is_alive()) {
				it.stage().entity(draw.root).destruct();
			}
		});

	world.system("UpdateOwnGhost")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<BuildMode>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<GhostSent>()
		.write<GhostDraw>()
		.write<netcode::OutgoingCommands>()
		.each([](flecs::iter& it, const size_t i) { UpdateOwnGhost(it.entity(i)); });

	world.system("DrawRemoteGhosts")
		.kind(flecs::PostLoad)
		.with<avatar::Avatar>()
		.without<movement::OwnAvatar>()
		.read<Ghost>()
		.write<GhostDraw>()
		.each([](flecs::iter& it, const size_t i) { DrawRemoteGhost(it.entity(i)); });
}

} // namespace trillek::building
