#include "computers/server/focus_server_module.hpp"

#include "computers/computer_module.hpp"
#include "computers/focus.hpp"
#include "computers/keyboard.hpp"
#include "engine/engine.hpp"
#include "netcode/commands.hpp"

namespace trillek::computers {

namespace {

using engine::spatial::Transform;
using engine::spatial::WorldTransform;
using KeyboardQuery = flecs::query<const netcode::NetworkId>;

// How far past its Interaction Range the Server still lets an Avatar enter Focus. The Server applies EnterFocus just
// before the Input Command of the same Tick, where its Avatar stands where the Client's stood, so this only covers a
// Client's small Misprediction at the edge of range.
constexpr float kRangeSlack = 0.1F;

flecs::entity FindKeyboard(const flecs::world& world, const KeyboardQuery& keyboards, const netcode::NetworkId id) {
	flecs::entity found;
	if (id.value == 0) {
		return found;
	}
	keyboards.iter(world).each([&](const flecs::entity keyboard, const netcode::NetworkId& keyboardId) {
		if (keyboardId == id) {
			found = keyboard;
		}
	});
	return found;
}

// Whether `avatar` may use `keyboard`. An Avatar is a root entity, so its Transform is where it stands; the Server runs
// no Frame pipeline to propagate WorldTransform, which a Keyboard, a static level entity, has from its Transform.
bool CanReach(const flecs::entity avatar, const flecs::entity keyboard) {
	const auto* range = avatar.try_get<InteractionRange>();
	const auto* position = avatar.try_get<Transform>();
	const auto* keyboardPosition = keyboard.try_get<WorldTransform>();
	if (range == nullptr || position == nullptr || keyboardPosition == nullptr) {
		return false;
	}
	const InteractionRange slackened{range->radius + kRangeSlack};
	return WithinInteractionRange(slackened, position->position, keyboardPosition->position);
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

	const KeyboardQuery keyboards = world.query_builder<const netcode::NetworkId>().with<Keyboard>().build();
	netcode::HandleCommand<EnterFocus>(
		world,
		[keyboards](const flecs::entity avatar, const std::uint64_t tick, const EnterFocus& command) {
			const flecs::world stage = avatar.world();
			const flecs::entity keyboard = FindKeyboard(stage, keyboards, command.keyboard);
			if (keyboard && CanReach(avatar, keyboard)) {
				avatar.set<Focus>(keyboard, {});
				avatar.set<ServerFocus>({.keyboard = command.keyboard, .command = tick});
				return;
			}
			engine::ecs::WorldLog(stage).info(
				"[Focus] Rejected {} entering Focus on Keyboard {}: {}",
				EntityPath(avatar),
				command.keyboard.value,
				keyboard ? "out of its Interaction Range" : "no such Keyboard"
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
