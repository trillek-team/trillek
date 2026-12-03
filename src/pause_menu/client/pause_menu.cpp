#include "pause_menu/client/pause_menu.hpp"

#include <functional>
#include <utility>
#include <vector>

#include "building/client/build_mode_module.hpp"
#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/input_gate.hpp"
#include "netcode/client/disconnected_overlay.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "settings/client/settings.hpp"

namespace trillek::pause_menu {

namespace {

using engine::input::InputState;
using engine::ui::UIAnchor;
using netcode::PlayMode;
namespace KeyCode = engine::input::KeyCode;

constexpr float kMenuWidth = 360.0F;
constexpr float kTitleTop = 18.0F;
constexpr float kTitleHeight = 40.0F;
constexpr float kRowWidth = 280.0F;
constexpr float kButtonHeight = 44.0F;
constexpr float kButtonStep = 56.0F;
constexpr float kFirstButton = 76.0F;
constexpr float kHintGap = 6.0F;
constexpr float kHintHeight = 24.0F;
constexpr float kBottomPadding = 20.0F;

// The Modal's name, at the world's root: the menu is built inside a system, whose scope is the root.
constexpr const char* kMenuName = "PauseMenuModal";

flecs::entity FindMenu(const flecs::world& world) { return world.lookup(kMenuName); }

// Parents `element` to the menu as `name`, centered across it, `top` pixels below its top edge.
void Place(const flecs::entity element, const flecs::entity menu, const char* name, const float top) {
	element.child_of(menu).set_name(name).set<UIAnchor>({
		.anchor = {0.5F, 0.0F},
		.pivot = {0.5F, 0.0F},
		.offset = {0.0F, top},
	});
}

void SetCursorLocked(const flecs::world& world, const bool locked) {
	auto& platform = *world.get<engine::platform::PlatformRef>().ptr;
	if (platform.IsCursorLocked() != locked) {
		platform.SetCursorLocked(locked);
	}
}

// Takes the menu down and lifts what opening it put on the world, relocking the cursor only when asked to.
void Close(const flecs::world& world, const bool relockCursor) {
	if (const flecs::entity menu = FindMenu(world)) {
		menu.destruct();
	}
	world.remove<engine::scene::Paused>();
	world.remove<movement::MenuOpen>();
	if (relockCursor) {
		SetCursorLocked(world, true);
	}
}

void Resume(const flecs::world& world) {
	const flecs::entity menu = FindMenu(world);
	Close(world, menu && menu.get<PauseMenu>().relockCursor);
}

void Open(const flecs::world& world, const PlayMode mode) {
	const bool wasLocked = world.get<engine::platform::PlatformRef>().ptr->IsCursorLocked();
	SetCursorLocked(world, false);
	if (mode == PlayMode::Offline) {
		world.add<engine::scene::Paused>();
	}
	else {
		world.add<movement::MenuOpen>();
	}

	struct Entry {
		const char* name;
		const char* label;
		std::function<void(flecs::entity)> onClick;
	};
	std::vector<Entry> entries;
	entries.push_back({"PauseMenuResumeButton", "Resume", [](const flecs::entity e) { Resume(e.world()); }});
	entries.push_back({"PauseMenuSettingsButton", "Settings", [](const flecs::entity e) {
		settings::OpenSettings(e.world(), FindMenu(e.world()));
	}});
	// Connected, leaving is a Disconnect; Offline or Hosting it ends the Session, saving the build, as Quit does.
	const bool connected = mode == PlayMode::Connecting;
	entries.push_back({
		connected ? "PauseMenuDisconnectButton" : "PauseMenuStartScreenButton",
		connected ? "Disconnect" : "Start screen",
		[](const flecs::entity e) { e.world().add<netcode::StartScreenRequested>(); },
	});
	entries.push_back({"PauseMenuQuitButton", "Quit", [](const flecs::entity e) {
		e.world().add<netcode::QuitRequested>();
	}});

	const float buttonsBottom = kFirstButton + static_cast<float>(entries.size() - 1) * kButtonStep + kButtonHeight;
	const bool hosting = mode == PlayMode::Hosting;
	const float height = buttonsBottom + (hosting ? kHintGap + kHintHeight : 0.0F) + kBottomPadding;
	const flecs::entity menu =
		engine::ui::CreateModal(world, {.x = 0.0F, .y = 0.0F, .w = kMenuWidth, .h = height})
			.set_name(kMenuName)
			.set<PauseMenu>({.relockCursor = wasLocked})
			.set<UIAnchor>({.anchor = {0.5F, 0.5F}, .pivot = {0.5F, 0.5F}});

	// Offline the world stands still; online it carries on behind the menu.
	const char* title = mode == PlayMode::Offline ? "Paused" : "Menu";
	Place(
		engine::ui::CreateLabel(world, {.x = 0.0F, .y = 0.0F, .w = kRowWidth, .h = kTitleHeight}, title, 30.0F),
		menu,
		"PauseMenuTitle",
		kTitleTop
	);
	float top = kFirstButton;
	for (auto& [name, label, onClick] : entries) {
		Place(
			engine::ui::CreateButton(
				world, {.x = 0.0F, .y = 0.0F, .w = kRowWidth, .h = kButtonHeight}, label, std::move(onClick)
			),
			menu,
			name,
			top
		);
		top += kButtonStep;
	}
	if (hosting) {
		Place(
			engine::ui::CreateLabel(
				world, {.x = 0.0F, .y = 0.0F, .w = kRowWidth, .h = kHintHeight}, "Leaving disconnects every guest", 16.0F
			),
			menu,
			"PauseMenuGuestHint",
			buttonsBottom + kHintGap
		);
	}
}

void TogglePauseMenu(const flecs::world& world) {
	const auto* playMode = world.try_get<netcode::SessionPlayMode>();
	if (playMode == nullptr || world.has<netcode::ConnectionLost>()) {
		// The Session ended (Disconnect) or was lost, and the Start screen or the Disconnected overlay has the cursor.
		if (FindMenu(world)) {
			Close(world, false);
		}
		return;
	}
	auto& input = world.get_mut<InputState>();
	if (!input.WasKeyPressed(KeyCode::Escape)) {
		return;
	}
	input.keys[KeyCode::Escape].pressed = false;
	if (FindMenu(world)) {
		Resume(world);
	}
	else {
		Open(world, playMode->mode);
	}
}

} // namespace

PauseMenuModule::PauseMenuModule(flecs::world& world) {
	// Their key systems first, so this one sees only an Escape they didn't take.
	world.import<movement::AvatarInputModule>();
	world.import<building::BuildModeModule>();
	world.import<netcode::NetcodeClientModule>();
	world.import<netcode::DisconnectedOverlayModule>();
	world.module<PauseMenuModule>();

	world.component<PauseMenu>().member<bool>("relockCursor");

	world.system("TogglePauseMenu")
		.kind(flecs::PostLoad)
		.write<InputState>()
		.run([](flecs::iter& it) {
			// No query terms: next() yields once, and must be called to finish the iteration.
			while (it.next()) {
			}
			TogglePauseMenu(it.world());
		})
		.add<engine::ecs::FrameSample>();
}

} // namespace trillek::pause_menu
