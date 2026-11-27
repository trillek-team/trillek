#include "building/client/build_mode_module.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "aim/client/aim_client_module.hpp"
#include "aim/client/highlight.hpp"
#include "building/building_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/orientation.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "computers/focus.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/input_gate.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::building {

namespace {

using engine::input::InputState;
namespace KeyCode = engine::input::KeyCode;

constexpr std::array<int, kPartTypeKeyCount> kPartTypeKeys{
	KeyCode::Key1, KeyCode::Key2, KeyCode::Key3, KeyCode::Key4, KeyCode::Key5, KeyCode::Key6, KeyCode::Key7,
};
static_assert(kPartTypeKeyCount <= kPartTypes.size());

bool IsLevelEntity(flecs::entity entity) {
	for (; entity; entity = entity.parent()) {
		if (entity.has<levels::LevelRoot>()) {
			return true;
		}
	}
	return false;
}

bool RootSelected(const BuildMode& mode) { return kPartTypes[mode.selected] == kRootPartType; }

// How many Connection Points the selected Part type has, 0 when it has no Part prefab.
std::uint32_t SelectedConnectionPoints(const flecs::world& world, const BuildMode& mode) {
	const flecs::entity prefab = FindPartPrefab(world, kPartTypes[mode.selected]);
	return prefab ? static_cast<std::uint32_t>(prefab.get<PartType>().connectionPoints.size()) : 0U;
}

void Place(const flecs::entity avatar, const BuildMode& mode) {
	const flecs::world world = avatar.world();
	if (RootSelected(mode)) {
		if (const auto command = AimedRootPlacement(world, mode, avatar.get<movement::ViewAngles>().yaw)) {
			SendPlaceRoot(avatar, *command);
		}
		return;
	}
	if (const auto command = AimedPartPlacement(world, mode)) {
		SendPlacePart(avatar, *command);
	}
}

void UpdateBuildMode(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	if (avatar.has<computers::Focus>(flecs::Wildcard) || movement::GameplayInputClosed(world)) {
		return;
	}
	auto& input = world.get_mut<InputState>();
	auto& mode = world.get_mut<BuildMode>();
	if (input.WasKeyPressed(KeyCode::B)) {
		SetBuildMode(world, !mode.active);
	}
	if (!mode.active) {
		return;
	}
	if (input.WasKeyPressed(KeyCode::Escape)) {
		// Eaten, so the Pause menu doesn't open on the press that left Build mode.
		input.keys[KeyCode::Escape].pressed = false;
		SetBuildMode(world, false);
		return;
	}
	if (input.WasKeyPressed(KeyCode::Tab)) {
		TurnHotbarPage(world);
	}
	for (std::size_t i = 0; i < kPartTypeKeys.size(); ++i) {
		const std::size_t index = HotbarFirstIndex(HotbarPageOf(mode.selected)) + i;
		if (input.WasKeyPressed(kPartTypeKeys[i]) && index < kPartTypes.size()) {
			mode.selected = static_cast<std::uint32_t>(index);
		}
	}
	if (RootSelected(mode)) {
		if (input.WasKeyPressed(KeyCode::Equals)) {
			mode.heightOffset += kHeightOffsetStep;
		}
		if (input.WasKeyPressed(KeyCode::Minus)) {
			mode.heightOffset = std::max(mode.heightOffset - kHeightOffsetStep, 0.0F);
		}
		if (input.WasKeyPressed(KeyCode::R)) {
			mode.yawSteps = (mode.yawSteps + 1) % kRootYawStepsPerTurn;
		}
	}
	else {
		if (input.WasKeyPressed(KeyCode::R)) {
			mode.spin = (mode.spin + 1) % 4;
		}
		const std::uint32_t points = SelectedConnectionPoints(world, mode);
		if (input.WasKeyPressed(KeyCode::T) && points > 1) {
			mode.attach = (mode.attach % points + 1) % points;
		}
	}
	if (input.mouse.left.pressed) {
		Place(avatar, mode);
	}
}

// Sends each `Command` set on the own Avatar, and takes it off again.
template<typename Command>
void SendCommandsSet(const flecs::world& world, const char* observer) {
	world.observer<const Command>(observer)
		.template with<movement::OwnAvatar>()
		.filter()
		.event(flecs::OnSet)
		.each([](const flecs::entity avatar, const Command& command) {
			const flecs::world world = avatar.world();
			netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
			avatar.remove<Command>();
		});
}

} // namespace

void SetBuildMode(const flecs::world& world, const bool active) {
	if (active) {
		SetWireMode(world, false);
		world.get_mut<RemoveMode>().active = false;
	}
	world.get_mut<BuildMode>().active = active;
}

void TurnHotbarPage(const flecs::world& world) {
	auto& mode = world.get_mut<BuildMode>();
	const auto slots = static_cast<std::uint32_t>(kPartTypeKeyCount);
	const std::uint32_t page = (HotbarPageOf(mode.selected) + 1) % HotbarPageCount();
	const auto last = static_cast<std::uint32_t>(kPartTypes.size()) - 1;
	mode.selected = std::min(HotbarFirstIndex(page) + mode.selected % slots, last);
}

void SelectPart(const flecs::world& world, const std::uint32_t index) {
	if (index >= kPartTypes.size()) {
		return;
	}
	SetBuildMode(world, true);
	world.get_mut<BuildMode>().selected = index;
}

std::vector<flecs::entity> PartMeshes(const flecs::entity part) {
	if (part.has<engine::render::MeshPrimitive>()) {
		return {part};
	}
	std::vector<flecs::entity> meshes;
	part.children([&](const flecs::entity child) {
		if (child.has<engine::render::MeshPrimitive>()) {
			meshes.push_back(child);
		}
	});
	return meshes;
}

std::optional<PlaceRoot> AimedRootPlacement(const flecs::world& world, const BuildMode& mode, const float viewYaw) {
	const auto& aim = world.get<aim::Aim>();
	const flecs::entity aimed = aim::AimedEntity(world);
	if (!aimed || !IsLevelEntity(aimed) || aim.normal.y < kSteepestRootGround) {
		return std::nullopt;
	}
	const float yaw = std::round(viewYaw / kRootYawStep) * kRootYawStep + static_cast<float>(mode.yawSteps) * kRootYawStep;
	return PlaceRoot{.position = aim.point + glm::vec3{0.0F, mode.heightOffset, 0.0F}, .yaw = yaw};
}

bool SendPlaceRoot(const flecs::entity avatar, const PlaceRoot& command) {
	const flecs::world world = avatar.world();
	if (const auto checked = CheckPlaceRoot(avatar, command); !checked) {
		engine::ecs::Log(world).debug("[Building] Not placing a Root Part: {}", checked.error());
		return false;
	}
	netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	return true;
}

std::optional<PlacePart> AimedPartPlacement(const flecs::world& world, const BuildMode& mode) {
	const flecs::entity aimed = aim::AimedEntity(world);
	const auto entry = EntryOf(aimed);
	const flecs::entity structure = entry ? aimed.parent() : flecs::entity{};
	const auto* id = structure ? structure.try_get<netcode::NetworkId>() : nullptr;
	const auto* pose = structure ? structure.try_get<StructurePose>() : nullptr;
	const flecs::entity aimedPrefab = entry ? FindPartPrefab(world, entry->type) : flecs::entity{};
	const flecs::entity prefab = FindPartPrefab(world, kPartTypes[mode.selected]);
	if (id == nullptr || pose == nullptr || !aimedPrefab || !prefab) {
		return std::nullopt;
	}
	const auto& points = prefab.get<PartType>().connectionPoints;
	if (points.empty()) {
		return std::nullopt;
	}
	const Cell aimedFootprint = OrientedFootprint(aimedPrefab.get<PartType>().footprint, entry->orientation);
	const Face face = AimedFace(*pose, *entry, aimedFootprint, world.get<aim::Aim>().point);
	const std::uint32_t attach = mode.attach % static_cast<std::uint32_t>(points.size());
	const auto orientation = OrientationFacing(points[attach].direction, face, mode.spin);
	if (!orientation) {
		return std::nullopt;
	}
	return PlacePart{
		.structure = *id,
		.anchor = entry->anchor,
		.face = face,
		.type = std::string(kPartTypes[mode.selected]),
		.orientation = *orientation,
		.connectionPoint = attach,
	};
}

bool SendPlacePart(const flecs::entity avatar, const PlacePart& command) {
	const flecs::world world = avatar.world();
	if (const auto checked = CheckPlacePart(avatar, command); !checked) {
		engine::ecs::Log(world).debug("[Building] Not placing a '{}': {}", command.type, checked.error());
		return false;
	}
	netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	return true;
}

BuildModeModule::BuildModeModule(flecs::world& world) {
	world.import<BuildingModule>();
	world.import<movement::AvatarInputModule>();
	world.import<netcode::NetcodeClientModule>();
	world.import<aim::AimClientModule>();
	world.module<BuildModeModule>();

	world.component<BuildMode>()
		.member("active", &BuildMode::active)
		.member("selected", &BuildMode::selected)
		.member("heightOffset", &BuildMode::heightOffset)
		.member("yawSteps", &BuildMode::yawSteps)
		.member("attach", &BuildMode::attach)
		.member("spin", &BuildMode::spin);
	world.set<BuildMode>({});
	// After BuildMode, which Remove mode and Wire mode leave Build mode through, and before this module's own systems,
	// so they read their keys first.
	world.import<RemoveModeModule>();
	world.import<WireModeModule>();

	SendCommandsSet<PlaceRoot>(world, "SendPlaceRootSet");
	SendCommandsSet<PlacePart>(world, "SendPlacePartSet");
	SendCommandsSet<RemovePart>(world, "SendRemovePartSet");

	world.system("UpdateBuildMode")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<BuildMode>()
		.write<RemoveMode>()
		.write<netcode::OutgoingCommands>()
		.each([](flecs::iter& it, const size_t i) { UpdateBuildMode(it.entity(i)); })
		.add<engine::ecs::FrameSample>();

	// After UpdateBuildMode and the Remove and Wire mode systems, any of which may have just left Build mode.
	world.system<movement::MoveIntent>("FlyInBuildMode")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<BuildMode>()
		.each([](const flecs::entity avatar, movement::MoveIntent& intent) {
			intent.fly = avatar.world().get<BuildMode>().active;
		})
		.add<engine::ecs::FrameSample>();
}

} // namespace trillek::building
