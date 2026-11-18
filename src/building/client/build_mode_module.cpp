#include "building/client/build_mode_module.hpp"

#include <array>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "aim/client/aim_client_module.hpp"
#include "aim/client/highlight.hpp"
#include "building/building_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/orientation.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "computers/focus.hpp"
#include "engine/engine.hpp"
#include "levels/level.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::building {

namespace {

using engine::input::InputState;
namespace KeyCode = engine::input::KeyCode;

// Gap between the hint label and the bottom of the window, in pixels: above the Focus hint.
constexpr float kHintBottomMargin = 96.0F;

// What the aimed Part is tinted in Build mode: orange when Del would remove it, dim red when it can't go.
constexpr engine::core::Rgba kRemovableTint{.r = 255, .g = 140, .b = 0, .a = 255};
constexpr engine::core::Rgba kRefusedTint{.r = 120, .g = 30, .b = 30, .a = 255};

constexpr std::array<int, 7> kPartTypeKeys{
	KeyCode::Key1, KeyCode::Key2, KeyCode::Key3, KeyCode::Key4, KeyCode::Key5, KeyCode::Key6, KeyCode::Key7,
};

bool UiHasKeyboardFocus(const flecs::world& world) {
	const auto* focus = world.try_get<engine::ui::UIFocus>();
	return focus != nullptr && focus->focused && focus->focused.is_alive();
}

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
	if (avatar.has<computers::Focus>(flecs::Wildcard) || UiHasKeyboardFocus(world)) {
		return;
	}
	const auto& input = world.get<InputState>();
	auto& mode = world.get_mut<BuildMode>();
	if (input.WasKeyPressed(KeyCode::B)) {
		mode.active = !mode.active;
	}
	if (!mode.active) {
		return;
	}
	for (std::size_t i = 0; i < kPartTypeKeys.size() && i < kPartTypes.size(); ++i) {
		if (input.WasKeyPressed(kPartTypeKeys[i])) {
			mode.selected = static_cast<std::uint32_t>(i);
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
	if (input.WasKeyPressed(KeyCode::Delete)) {
		if (const auto command = AimedPartRemoval(world)) {
			SendRemovePart(avatar, *command);
		}
	}
}

// Tints the aimed Part for Del while in Build mode, outside Focus and with no UI element holding the keyboard.
void HighlightRemovable(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	if (!world.get<BuildMode>().active || avatar.has<computers::Focus>(flecs::Wildcard) || UiHasKeyboardFocus(world)) {
		return;
	}
	if (const auto command = AimedPartRemoval(world)) {
		const auto tint = CheckRemovePart(avatar, *command).has_value() ? kRemovableTint : kRefusedTint;
		for (const flecs::entity mesh : PartMeshes(aim::AimedEntity(world))) {
			aim::Highlight(world, mesh, tint);
		}
	}
}

std::string HintText(const BuildMode& mode) {
	if (!mode.active) {
		return {};
	}
	std::string text = std::format("Build: {} [1-7] | LMB place | Del remove", kPartTypes[mode.selected]);
	if (RootSelected(mode)) {
		text += std::format(" | R spin | =/- height | Root: {:+.2f} m", mode.heightOffset);
	}
	else {
		text += " | R spin | T attach";
	}
	return text + " | B leave";
}

} // namespace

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
		engine::ecs::WorldLog(world).debug("[Building] Not placing a Root Part: {}", checked.error());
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
		engine::ecs::WorldLog(world).debug("[Building] Not placing a '{}': {}", command.type, checked.error());
		return false;
	}
	netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	return true;
}

std::optional<RemovePart> AimedPartRemoval(const flecs::world& world) {
	const flecs::entity aimed = aim::AimedEntity(world);
	const auto entry = EntryOf(aimed);
	const flecs::entity structure = entry ? aimed.parent() : flecs::entity{};
	const auto* id = structure ? structure.try_get<netcode::NetworkId>() : nullptr;
	if (id == nullptr) {
		return std::nullopt;
	}
	return RemovePart{.structure = *id, .anchor = entry->anchor};
}

bool SendRemovePart(const flecs::entity avatar, const RemovePart& command) {
	const flecs::world world = avatar.world();
	if (const auto checked = CheckRemovePart(avatar, command); !checked) {
		engine::ecs::WorldLog(world).debug("[Building] Not removing {}: {}", PartName(command.anchor), checked.error());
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
	// After BuildMode, which Wire mode leaves Build mode through, and before this module's own systems, so Wire mode reads
	// its keys first.
	world.import<WireModeModule>();
	world.component<BuildHint>();
	// Registered here too (a no-op once the Framework's UIModule has), so UpdateBuildMode never registers it lazily.
	world.component<engine::ui::UIFocus>();
	engine::level::RegisterComponentLoader(world, "build_hint", [](const flecs::entity e, const nlohmann::json&) {
		e.add<BuildHint>();
	});

	world.system("UpdateBuildMode")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<BuildMode>()
		.write<netcode::OutgoingCommands>()
		.each([](flecs::iter& it, const size_t i) { UpdateBuildMode(it.entity(i)); })
		.add<engine::ecs::FrameSample>();

	// The aimed Part is tinted while Del would act on it, before ApplyHighlights (PreStore).
	world.system("HighlightRemovable")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<BuildMode>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<aim::Highlights>()
		.each([](flecs::iter& it, const size_t i) { HighlightRemovable(it.entity(i)); });

	world.system<engine::ui::Label, engine::ui::UIElement, engine::ui::UIRect>("UpdateBuildHint")
		.kind(flecs::PostLoad)
		.with<BuildHint>()
		.read<BuildMode>()
		.each([](flecs::iter& it, size_t, engine::ui::Label& label, engine::ui::UIElement& element, engine::ui::UIRect& rect) {
			const auto world = it.world();
			const auto& wire = world.get<WireMode>();
			label.text = wire.active ? WireHintText(wire) : HintText(world.get<BuildMode>());
			element.visible = !label.text.empty();
			const auto& platform = *world.get<engine::platform::PlatformRef>().ptr;
			rect.rect.x = (static_cast<float>(platform.Width()) - rect.rect.w) / 2.0F;
			rect.rect.y = static_cast<float>(platform.Height()) - rect.rect.h - kHintBottomMargin;
		});
}

} // namespace trillek::building
