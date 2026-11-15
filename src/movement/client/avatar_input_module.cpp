#include "movement/client/avatar_input_module.hpp"

#include "computers/client/focus_module.hpp"
#include "computers/focus.hpp"
#include "engine/engine.hpp"
#include "movement/client/prediction.hpp"
#include "movement/input_command.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/own_avatar_state.hpp"

namespace trillek::movement {

namespace {

using computers::Focus;
using engine::input::InputState;
namespace KeyCode = engine::input::KeyCode;

float Axis(const InputState& input, const int positive, const int negative) {
	return (input.IsKeyDown(positive) ? 1.0F : 0.0F) - (input.IsKeyDown(negative) ? 1.0F : 0.0F);
}

void UpdateCursorLock(const InputState& input, engine::platform::Platform& platform) {
	if (input.mouse.right.pressed) {
		platform.SetCursorLocked(!platform.IsCursorLocked());
	}
	if (input.WasKeyPressed(KeyCode::Escape)) {
		platform.SetCursorLocked(false);
	}
}

// The camera child's rotation: the view's pitch, and in Focus its yaw relative to the Avatar.
void WriteLookToCamera(const flecs::entity avatar, const float pitch, const float yawOffset) {
	avatar.children([pitch, yawOffset](const flecs::entity child) {
		if (child.has<engine::render::Camera>() && child.has<engine::spatial::Transform>()) {
			auto& rotation = child.get_mut<engine::spatial::Transform>().rotation;
			rotation.x = pitch;
			rotation.y = yawOffset;
		}
	});
}

// The Avatar's Focus pair, or null out of Focus.
Focus* TryGetFocus(const flecs::entity avatar) {
	const flecs::entity keyboard = avatar.target<Focus>();
	return keyboard ? avatar.try_get_mut<Focus>(keyboard) : nullptr;
}

} // namespace

AvatarInputModule::AvatarInputModule(flecs::world& world) {
	world.module<AvatarInputModule>();
	// Before FocusModule and PredictionModule, whose systems match it, so it is registered in this Module's scope.
	world.component<OwnAvatar>();
	// First, so its UpdateFocus registers ahead of SampleAvatarInput and runs before it in the Frame sample.
	world.import<computers::FocusModule>();
	world.import<netcode::NetcodeClientModule>();
	world.import<PredictionModule>();

	// A run() rather than each(), so the cursor lock toggles once per Frame however many entities match. A FrameSample
	// system, so the Frame's Ticks see this Frame's intent.
	world.system<MoveIntent, ViewAngles>("SampleAvatarInput")
		.kind(flecs::PostLoad)
		.with<OwnAvatar>()
		// Reads the Focus pair UpdateFocus adds or removes this Frame, so Flecs merges those commands first. It must be
		// a read: a write annotation alone inserts no merge. The yaw offset it writes in place needs no command.
		.read<Focus>(flecs::Wildcard)
		.run([](flecs::iter& it) {
			const auto world = it.world();
			const auto& input = world.get<InputState>();
			auto& platform = *world.get<engine::platform::PlatformRef>().ptr;

			UpdateCursorLock(input, platform);
			const bool locked = platform.IsCursorLocked();
			const glm::vec2 axes{Axis(input, KeyCode::D, KeyCode::A), Axis(input, KeyCode::W, KeyCode::S)};

			while (it.next()) {
				auto intents = it.field<MoveIntent>(0);
				auto angles = it.field<ViewAngles>(1);
				for (const auto i : it) {
					// In Focus the keys go to the Keyboard, so the Avatar stands still, and look turns only the camera:
					// its yaw goes to the Focus pair's offset instead of ViewAngles.
					Focus* focus = TryGetFocus(it.entity(i));
					const bool inFocus = focus != nullptr;

					intents[i].axes = inFocus ? glm::vec2{0.0F} : axes;
					if (locked) {
						const float yawDelta = -input.mouse.relative.x * kLookSensitivity;
						if (inFocus) {
							focus->yawOffset += yawDelta;
						}
						else {
							angles[i].yaw += yawDelta;
						}
						angles[i].pitch -= input.mouse.relative.y * kLookSensitivity;
						angles[i] = ClampViewAngles(angles[i]);
					}
					WriteLookToCamera(it.entity(i), angles[i].pitch, inFocus ? focus->yawOffset : 0.0F);
				}
			}
		})
		.add<engine::ecs::FrameSample>();

	// On the Tick, as it starts: what this Tick applies to the own Avatar becomes its Input Command, numbered by the
	// Tick, so the Server applies the same on its own Tick, and Prediction notes it. Only once the Avatar has taken
	// the Server's state: before that it holds the prefab's view, which would turn the Server's Avatar away from its
	// Spawn Point.
	world.system<const MoveIntent, const ViewAngles>("RecordInputCommand")
		.kind(flecs::OnLoad)
		.with<OwnAvatar>()
		.with<netcode::OwnAvatarStateTaken>()
		.each([](const flecs::entity avatar, const MoveIntent& intent, const ViewAngles& angles) {
			const flecs::world world = avatar.world();
			const std::uint64_t tick = world.get<engine::fixed_step::FixedStepState>().tick;
			const InputCommand command{.axes = intent.axes, .yaw = angles.yaw, .pitch = angles.pitch};
			netcode::QueueInputCommand(world, tick, command);
			RecordPredictedCommand(avatar, tick, command);
		})
		.add<engine::ecs::FixedStep>();
}

} // namespace trillek::movement
