#include "movement/server/movement_server_module.hpp"

#include "engine/engine.hpp"
#include "movement/input_command.hpp"
#include "movement/movement_module.hpp"
#include "netcode/commands.hpp"
#include "netcode/server/netcode_server_module.hpp"

namespace trillek::movement {

MovementServerModule::MovementServerModule(flecs::world& world) {
	world.import<MovementModule>();
	world.import<netcode::NetcodeServerModule>();
	world.module<MovementServerModule>();

	netcode::HandleCommand<InputCommand>(world, [](const flecs::entity avatar, const InputCommand& command) {
		// In place: the Avatar has both from its prefab, and ApplyMoveIntent reads them later in this Tick.
		if (auto* intent = avatar.try_get_mut<MoveIntent>()) {
			intent->axes = glm::clamp(command.axes, glm::vec2{-1.0F}, glm::vec2{1.0F});
			intent->fly = command.fly;
			intent->rise = glm::clamp(command.rise, -1.0F, 1.0F);
			intent->jump = command.jump;
		}
		if (auto* angles = avatar.try_get_mut<ViewAngles>()) {
			*angles = ClampViewAngles({.yaw = command.yaw, .pitch = command.pitch});
		}
	});

	// After CharacterSyncFromBackend (PostUpdate, registered with the physics Module before this one), so it copies
	// what this Tick's step left.
	world.system<const engine::physics::CharacterState, AvatarVelocity>("CopyAvatarVelocity")
		.kind(flecs::PostUpdate)
		.each([](const engine::physics::CharacterState& state, AvatarVelocity& velocity) {
			velocity.velocity = state.velocity;
		})
		.add<engine::ecs::FixedStep>();
}

} // namespace trillek::movement
