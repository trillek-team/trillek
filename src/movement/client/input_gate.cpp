#include "movement/client/input_gate.hpp"

#include <cstddef>

#include "engine/engine.hpp"
#include "start_screen/client/start_scene.hpp"

namespace trillek::movement {

namespace {

using engine::input::InputState;
namespace KeyCode = engine::input::KeyCode;

void ZeroGameplayInput(InputState& input) {
	for (const int key : kMoveKeys) {
		input.keys[static_cast<std::size_t>(key)] = {};
	}
	input.mouse.relative = {};
	input.mouse.raw_relative = {};
}

// Locks or frees the cursor only when that changes it: the desktop Platform recenters the cursor on every free.
void SetCursorLocked(engine::platform::Platform& platform, const bool locked) {
	if (platform.IsCursorLocked() != locked) {
		platform.SetCursorLocked(locked);
	}
}

void UpdateCursor(const flecs::world& world) {
	const auto& input = world.get<InputState>();
	auto& platform = *world.get<engine::platform::PlatformRef>().ptr;
	auto& cursor = world.get_mut<CursorState>();
	const bool altDown = input.IsKeyDown(KeyCode::LeftAlt) || input.IsKeyDown(KeyCode::RightAlt);

	if (GameplayInputClosed(world)) {
		// A menu or the Start screen owns the cursor: free, and an Alt held across it gives nothing back on release.
		SetCursorLocked(platform, false);
		cursor = {.altHeld = altDown, .lockedBeforeAlt = false};
		return;
	}

	if (altDown && !cursor.altHeld) {
		cursor.lockedBeforeAlt = platform.IsCursorLocked();
		SetCursorLocked(platform, false);
	}
	else if (!altDown && cursor.altHeld) {
		if (cursor.lockedBeforeAlt) {
			SetCursorLocked(platform, true);
		}
		cursor.lockedBeforeAlt = false;
	}
	cursor.altHeld = altDown;

	// While Alt holds the cursor free, a right click is the UI's, not a mouselook toggle.
	if (!altDown && input.mouse.right.pressed) {
		platform.SetCursorLocked(!platform.IsCursorLocked());
	}
}

} // namespace

bool GameplayInputClosed(const flecs::world& world) {
	if (world.has<MenuOpen>() || world.has<engine::scene::Paused>()) {
		return true;
	}
	const flecs::entity start = engine::scene::FindScene<start_screen::StartSceneTag>(world);
	return start && start.has<engine::scene::Active>();
}

InputGateModule::InputGateModule(flecs::world& world) {
	world.module<InputGateModule>();
	// The gate reads scene::Paused and scene::Active, so their Module registers them before any system runs.
	world.import<engine::scene::SceneManagementModule>();
	world.component<MenuOpen>();
	world.component<start_screen::StartSceneTag>();
	world.component<CursorState>().member<bool>("altHeld").member<bool>("lockedBeforeAlt");
	world.set<CursorState>({});

	world.system("GateGameplayInput")
		.kind(flecs::PostLoad)
		.write<InputState>()
		.run([](flecs::iter& it) {
			// No query terms: next() yields once, and must be called to finish the iteration.
			while (it.next()) {
			}
			const auto world = it.world();
			if (GameplayInputClosed(world)) {
				ZeroGameplayInput(world.get_mut<InputState>());
			}
		})
		.add<engine::ecs::FrameSample>();

	world.system("UpdateCursor")
		.kind(flecs::PostLoad)
		.write<CursorState>()
		.run([](flecs::iter& it) {
			while (it.next()) {
			}
			UpdateCursor(it.world());
		})
		.add<engine::ecs::FrameSample>();
}

} // namespace trillek::movement
