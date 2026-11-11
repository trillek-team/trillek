#include "client/avatar_input_module.hpp"

#include "client/focus_module.hpp"
#include "engine/input/input_components.hpp"
#include "engine/platform/platform.hpp"
#include "engine/render/render_components.hpp"
#include "engine/spatial/spatial_components.hpp"
#include "shared/movement_module.hpp"

namespace trillek::client {

namespace {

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

void WritePitchToCamera(const flecs::entity avatar, const float pitch) {
	avatar.children([pitch](const flecs::entity child) {
		if (child.has<engine::render::Camera>() && child.has<engine::spatial::Transform>()) {
			child.get_mut<engine::spatial::Transform>().rotation.x = pitch;
		}
	});
}

} // namespace

AvatarInputModule::AvatarInputModule(flecs::world& world) {
	world.module<AvatarInputModule>();
	// First, so its UpdateFocus registers ahead of SampleAvatarInput and runs before it in PostLoad.
	world.import<FocusModule>();

	// A run() rather than each(), so the cursor lock toggles once per frame however many entities match.
	world.system<shared::MoveIntent, shared::ViewAngles>("SampleAvatarInput")
		.kind(flecs::PostLoad)
		// Reads the Focus pair UpdateFocus adds or removes this frame, so Flecs merges those commands first.
		.read<Focus>(flecs::Wildcard)
		.run([](flecs::iter& it) {
			const auto world = it.world();
			const auto& input = world.get<InputState>();
			auto& platform = *world.get<engine::platform::PlatformRef>().ptr;

			UpdateCursorLock(input, platform);
			const bool locked = platform.IsCursorLocked();
			const glm::vec2 axes{Axis(input, KeyCode::D, KeyCode::A), Axis(input, KeyCode::W, KeyCode::S)};

			while (it.next()) {
				auto intents = it.field<shared::MoveIntent>(0);
				auto angles = it.field<shared::ViewAngles>(1);
				for (const auto i : it) {
					// In Focus the keys go to the Keyboard, so the Avatar stands still.
					intents[i].axes = it.entity(i).has<Focus>(flecs::Wildcard) ? glm::vec2{0.0F} : axes;
					if (locked) {
						angles[i].yaw -= input.mouse.relative.x * kLookSensitivity;
						angles[i].pitch -= input.mouse.relative.y * kLookSensitivity;
						angles[i] = shared::ClampViewAngles(angles[i]);
					}
					WritePitchToCamera(it.entity(i), angles[i].pitch);
				}
			}
		});
}

} // namespace trillek::client
