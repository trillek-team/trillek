#include "building/client/build_mode_module.hpp"

#include <array>
#include <cmath>
#include <format>
#include <string>

#include <nlohmann/json.hpp>

#include "aim/client/aim_client_module.hpp"
#include "building/building_module.hpp"
#include "building/part.hpp"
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

void Place(const flecs::entity avatar, const BuildMode& mode) {
	const flecs::world world = avatar.world();
	if (kPartTypes[mode.selected] != kRootPartType) {
		return;
	}
	if (const auto command = AimedRootPlacement(world, mode, avatar.get<movement::ViewAngles>().yaw)) {
		SendPlaceRoot(avatar, *command);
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
	if (input.WasKeyPressed(KeyCode::Equals)) {
		mode.heightOffset += kHeightOffsetStep;
	}
	if (input.WasKeyPressed(KeyCode::Minus)) {
		mode.heightOffset = std::max(mode.heightOffset - kHeightOffsetStep, 0.0F);
	}
	if (input.WasKeyPressed(KeyCode::R)) {
		mode.yawSteps = (mode.yawSteps + 1) % kRootYawStepsPerTurn;
	}
	if (input.mouse.left.pressed) {
		Place(avatar, mode);
	}
}

std::string HintText(const BuildMode& mode) {
	if (!mode.active) {
		return {};
	}
	std::string text = std::format("Build: {} [1-7] | LMB place", kPartTypes[mode.selected]);
	if (kPartTypes[mode.selected] == kRootPartType) {
		text += std::format(" | R spin | =/- height | Root: {:+.2f} m", mode.heightOffset);
	}
	return text + " | B leave";
}

} // namespace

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
		.member("yawSteps", &BuildMode::yawSteps);
	world.set<BuildMode>({});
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

	world.system<engine::ui::Label, engine::ui::UIElement, engine::ui::UIRect>("UpdateBuildHint")
		.kind(flecs::PostLoad)
		.with<BuildHint>()
		.read<BuildMode>()
		.each([](flecs::iter& it, size_t, engine::ui::Label& label, engine::ui::UIElement& element, engine::ui::UIRect& rect) {
			const auto world = it.world();
			label.text = HintText(world.get<BuildMode>());
			element.visible = !label.text.empty();
			const auto& platform = *world.get<engine::platform::PlatformRef>().ptr;
			rect.rect.x = (static_cast<float>(platform.Width()) - rect.rect.w) / 2.0F;
			rect.rect.y = static_cast<float>(platform.Height()) - rect.rect.h - kHintBottomMargin;
		});
}

} // namespace trillek::building
