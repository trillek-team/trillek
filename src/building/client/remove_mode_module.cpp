#include "building/client/remove_mode_module.hpp"

#include "aim/client/aim_client_module.hpp"
#include "aim/client/highlight.hpp"
#include "building/building_module.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "computers/focus.hpp"
#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/input_gate.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::building {

namespace {

using engine::input::InputState;
namespace KeyCode = engine::input::KeyCode;

// What the aimed Part is tinted in Remove mode: red when a click would remove it, grey when it can't go.
constexpr engine::core::Rgba kRemovableTint{.r = 235, .g = 40, .b = 40, .a = 255};
constexpr engine::core::Rgba kRefusedTint{.r = 110, .g = 110, .b = 110, .a = 255};

void UpdateRemoveMode(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	if (avatar.has<computers::Focus>(flecs::Wildcard) || movement::GameplayInputClosed(world)) {
		return;
	}
	auto& input = world.get_mut<InputState>();
	const bool active = world.get<RemoveMode>().active;
	if (input.WasKeyPressed(KeyCode::Delete)) {
		SetRemoveMode(world, !active);
		return;
	}
	if (!active) {
		return;
	}
	if (input.WasKeyPressed(KeyCode::Escape)) {
		input.keys[KeyCode::Escape].pressed = false;
		SetRemoveMode(world, false);
	}
	else if (input.mouse.left.pressed) {
		if (const auto command = AimedPartRemoval(world)) {
			SendRemovePart(avatar, *command);
		}
	}
}

// Tints the aimed Part for a click while in Remove mode, outside Focus and with no UI element holding the keyboard.
void HighlightRemovable(const flecs::entity avatar) {
	const flecs::world world = avatar.world();
	if (!world.get<RemoveMode>().active || avatar.has<computers::Focus>(flecs::Wildcard)) {
		return;
	}
	if (const auto command = AimedPartRemoval(world)) {
		// The aimed Part is the same for many frames, and the connectivity search walks every Part, so it is remembered.
		thread_local RemoveMemo memo;
		const auto tint = CheckRemovePart(avatar, *command, &memo).has_value() ? kRemovableTint : kRefusedTint;
		for (const flecs::entity mesh : PartMeshes(aim::AimedEntity(world))) {
			aim::Highlight(world, mesh, tint);
		}
	}
}

} // namespace

void SetRemoveMode(const flecs::world& world, const bool active) {
	if (active) {
		SetWireMode(world, false);
		world.get_mut<BuildMode>().active = false;
	}
	world.get_mut<RemoveMode>().active = active;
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
		engine::ecs::Log(world).debug("[Building] Not removing {}: {}", PartName(command.anchor), checked.error());
		return false;
	}
	netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	return true;
}

RemoveModeModule::RemoveModeModule(flecs::world& world) {
	world.import<BuildingModule>();
	world.import<movement::AvatarInputModule>();
	world.import<netcode::NetcodeClientModule>();
	world.import<aim::AimClientModule>();
	world.module<RemoveModeModule>();

	world.component<RemoveMode>().member("active", &RemoveMode::active);
	world.set<RemoveMode>({});

	world.system("UpdateRemoveMode")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<RemoveMode>()
		.write<netcode::OutgoingCommands>()
		.each([](flecs::iter& it, const size_t i) { UpdateRemoveMode(it.entity(i)); })
		.add<engine::ecs::FrameSample>();

	// The aimed Part is tinted while a click would act on it, before ApplyHighlights (PreStore).
	world.system("HighlightRemovable")
		.kind(flecs::PostLoad)
		.with<movement::OwnAvatar>()
		.read<RemoveMode>()
		.read<computers::Focus>(flecs::Wildcard)
		.write<aim::Highlights>()
		.each([](flecs::iter& it, const size_t i) { HighlightRemovable(it.entity(i)); });
}

} // namespace trillek::building
