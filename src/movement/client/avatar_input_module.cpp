#include "movement/client/avatar_input_module.hpp"

#include "aim/aim.hpp"
#include "computers/client/focus_camera.hpp"
#include "computers/client/focus_module.hpp"
#include "computers/focus.hpp"
#include "engine/engine.hpp"
#include "movement/client/input_gate.hpp"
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

// The camera child's pose: the view's pitch, and in Focus its yaw relative to the Avatar, eased toward the Focus
// framing (focus_camera.hpp) by its `amount`. The eye is where the Avatar's InteractionRange puts it.
void WriteLookToCamera(const flecs::entity avatar, const float pitch, const float yawOffset) {
	const auto* framing = avatar.try_get<computers::FocusFraming>();
	const auto* range = avatar.try_get<aim::InteractionRange>();
	avatar.children([&](const flecs::entity child) {
		if (child.has<engine::render::Camera>() && child.has<engine::spatial::Transform>()) {
			auto& transform = child.get_mut<engine::spatial::Transform>();
			transform.rotation.x = pitch;
			transform.rotation.y = yawOffset;
			if (framing != nullptr && framing->amount > 0.0F && range != nullptr) {
				const float t = framing->amount * framing->amount * (3.0F - 2.0F * framing->amount);
				transform.position = glm::mix(glm::vec3{0.0F, range->eyeHeight, 0.0F}, framing->position, t);
				transform.rotation.x = glm::mix(pitch, framing->pitch, t);
				transform.rotation.y = glm::mix(yawOffset, framing->yaw, t);
			}
			else if (framing != nullptr && range != nullptr) {
				transform.position = {0.0F, range->eyeHeight, 0.0F};
			}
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
	// Before SampleAvatarInput, so the gate has zeroed the input and the cursor rule has set the lock it reads.
	world.import<InputGateModule>();
	world.import<netcode::NetcodeClientModule>();
	world.import<PredictionModule>();

	// A run() rather than each(), so the input and the lock are read once per Frame however many entities match. A
	// FrameSample system, so the Frame's Ticks see this Frame's intent.
	world.system<MoveIntent, ViewAngles>("SampleAvatarInput")
		.kind(flecs::PostLoad)
		.with<OwnAvatar>()
		// Reads the Focus pair UpdateFocus adds or removes this Frame, so Flecs merges those commands first. It must be
		// a read: a write annotation alone inserts no merge. The yaw offset it writes in place needs no command.
		.read<Focus>(flecs::Wildcard)
		.run([](flecs::iter& it) {
			const auto world = it.world();
			const auto& input = world.get<InputState>();
			const bool locked = world.get<engine::platform::PlatformRef>().ptr->IsCursorLocked();
			const glm::vec2 axes{Axis(input, KeyCode::D, KeyCode::A), Axis(input, KeyCode::W, KeyCode::S)};
			// Space climbs and Ctrl sinks, which only Flying acts on. Walking, Space held jumps instead.
			const float rise = Axis(input, KeyCode::Space, KeyCode::LeftCtrl);
			const bool jump = input.IsKeyDown(KeyCode::Space);

			while (it.next()) {
				auto intents = it.field<MoveIntent>(0);
				auto angles = it.field<ViewAngles>(1);
				for (const auto i : it) {
					// In Focus the keys go to the Keyboard, so the Avatar stands still, and look turns only the camera:
					// its yaw goes to the Focus pair's offset instead of ViewAngles.
					Focus* focus = TryGetFocus(it.entity(i));
					const bool inFocus = focus != nullptr;
					const auto* framing = it.entity(i).try_get<computers::FocusFraming>();
					const bool framed = framing != nullptr && framing->engaged;

					intents[i].axes = inFocus ? glm::vec2{0.0F} : axes;
					intents[i].rise = inFocus ? 0.0F : rise;
					intents[i].jump = !inFocus && jump;
					if (locked && !framed) {
						const float yawDelta = -input.mouse.raw_relative.x * kLookSensitivity;
						if (inFocus) {
							focus->yawOffset += yawDelta;
						}
						else {
							angles[i].yaw += yawDelta;
						}
						angles[i].pitch -= input.mouse.raw_relative.y * kLookSensitivity;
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
			const InputCommand command{
				.axes = intent.axes,
				.yaw = angles.yaw,
				.pitch = angles.pitch,
				.fly = intent.fly,
				.rise = intent.rise,
				.jump = intent.jump,
			};
			netcode::QueueInputCommand(world, tick, command);
			RecordPredictedCommand(avatar, tick, command);
		})
		.add<engine::ecs::FixedStep>();
}

} // namespace trillek::movement
