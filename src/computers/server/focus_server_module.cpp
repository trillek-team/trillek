#include "computers/server/focus_server_module.hpp"

#include "aim/aim.hpp"
#include "building/structure.hpp"
#include "computers/computer_module.hpp"
#include "computers/focus.hpp"
#include "computers/keyboard.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"

namespace trillek::computers {

namespace {

using engine::spatial::Transform;

// The Keyboard inside the Part of Structure `id` anchored at `anchor`, or a null entity.
flecs::entity FindKeyboard(const flecs::world& world, const netcode::NetworkId id, const building::Cell& anchor) {
	const flecs::entity structure = building::FindStructure(world, id);
	const flecs::entity part = structure ? building::FindPart(structure, anchor) : flecs::entity{};
	flecs::entity found;
	if (part) {
		part.children([&](const flecs::entity child) {
			if (!found && child.has<Keyboard>()) {
				found = child;
			}
		});
	}
	return found;
}

// Whether `part` is within `avatar`'s Interaction Range: from its eye to the nearest point of the box of its whole
// Cells (building::PartBoxOf). An Avatar is a root entity, so its Transform is where it stands; the Server runs no
// Frame pipeline to propagate WorldTransform, which a Part child may lack.
bool WithinRangeOf(const flecs::entity avatar, const flecs::entity part) {
	const auto* range = avatar.try_get<aim::InteractionRange>();
	const auto* position = avatar.try_get<Transform>();
	const auto box = building::PartBoxOf(part);
	if (range == nullptr || position == nullptr || !box) {
		return false;
	}
	return aim::WithinInteractionRange(*range, aim::EyePosition(*range, position->position), *box);
}

// Takes `avatar` out of Focus, for the Focus Command of Client Tick `tick`.
void EndFocus(const flecs::entity avatar, const std::uint64_t tick) {
	avatar.remove<Focus>(flecs::Wildcard);
	avatar.set<ServerFocus>({.keyboard = {}, .command = tick});
}

} // namespace

FocusServerModule::FocusServerModule(flecs::world& world) {
	world.import<ComputerModule>();
	world.module<FocusServerModule>();

	netcode::HandleCommand<EnterFocus>(
		world,
		[](const flecs::entity avatar, const std::uint64_t tick, const EnterFocus& command) {
			const flecs::world stage = avatar.world();
			const flecs::entity keyboard = FindKeyboard(stage, command.structure, command.anchor);
			const auto* keyboardId = keyboard ? keyboard.try_get<netcode::NetworkId>() : nullptr;
			if (keyboardId != nullptr && WithinRangeOf(avatar, keyboard.parent())) {
				avatar.set<Focus>(keyboard, {});
				avatar.set<ServerFocus>({.keyboard = *keyboardId, .command = tick});
				return;
			}
			engine::ecs::WorldLog(stage).info(
				"[Focus] Rejected {} entering Focus on the Part at ({}, {}, {}) of Structure {}: {}",
				EntityPath(avatar),
				command.anchor.x,
				command.anchor.y,
				command.anchor.z,
				command.structure.value,
				keyboardId != nullptr ? "out of its Interaction Range" : "no such Keyboard"
			);
			EndFocus(avatar, tick);
		}
	);
	netcode::HandleCommand<LeaveFocus>(world, [](const flecs::entity avatar, const std::uint64_t tick, const LeaveFocus&) {
		EndFocus(avatar, tick);
	});
	netcode::HandleCommand<Type>(world, [](const flecs::entity avatar, const Type& command) {
		const flecs::entity keyboard = avatar.target<Focus>();
		auto* input = keyboard ? keyboard.try_get_mut<KeyboardInput>() : nullptr;
		if (input == nullptr) {
			engine::ecs::WorldLog(avatar.world())
				.debug("[Focus] Dropping {} keystrokes from {}: not in Focus", command.keystrokes.size(), EntityPath(avatar));
			return;
		}
		input->pending.append_range(command.keystrokes);
	});

	world.system<ServerFocus>("EndFocusWithoutKeyboard")
		.kind(flecs::PostUpdate)
		.without<Focus>(flecs::Wildcard)
		.each([](ServerFocus& serverFocus) {
			if (serverFocus.keyboard.value != 0) {
				serverFocus.keyboard = {};
			}
		})
		.add<engine::ecs::FixedStep>();
}

} // namespace trillek::computers
