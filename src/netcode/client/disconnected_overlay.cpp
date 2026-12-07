#include "netcode/client/disconnected_overlay.hpp"

#include <format>
#include <functional>
#include <utility>

#include "engine/engine.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::netcode {

namespace {

// Each overlay's own tag, so the Frame finds the entities it made.
struct DisconnectedOverlay {};
struct ConnectingOverlay {};

constexpr float kTextWidth = 900.0F;
constexpr float kTextHeight = 120.0F;
constexpr float kButtonWidth = 200.0F;
constexpr float kButtonHeight = 48.0F;
constexpr float kButtonGap = 24.0F;
// Above anything a level puts on screen.
constexpr int kOverlayZ = 1000;

template<typename Tag>
void AddButton(
	const flecs::world& world, const char* name, const char* label, const float x, const float y,
	std::function<void(flecs::entity)> onClick
) {
	engine::ui::CreateButton(world, {.x = x, .y = y, .w = kButtonWidth, .h = kButtonHeight}, label, std::move(onClick))
		.set_name(name)
		.template add<Tag>()
		.template set<engine::ui::UIElement>({.z_index = kOverlayZ + 1, .visible = true});
}

// Covers the screen as `name`, with `text` centered on it, frees the cursor, and returns the top of the button row.
template<typename Tag>
float Cover(const flecs::world& world, const char* name, const std::string& text) {
	auto& platform = *world.get<engine::platform::PlatformRef>().ptr;
	platform.SetCursorLocked(false);
	const auto width = static_cast<float>(platform.Width());
	const auto height = static_cast<float>(platform.Height());
	world.entity(name)
		.template add<Tag>()
		.template set<engine::ui::UIRect>({.rect = {.x = 0.0F, .y = 0.0F, .w = width, .h = height}})
		.template set<engine::ui::UIElement>({.z_index = kOverlayZ, .visible = true})
		.template set<engine::ui::Panel>({.color = {.r = 0, .g = 0, .b = 0, .a = 200}, .border_thickness = 0.0F});
	world.entity(std::format("{}Text", name).c_str())
		.template add<Tag>()
		.template set<engine::ui::UIRect>(
			{.rect = {.x = (width - kTextWidth) / 2.0F, .y = (height - kTextHeight) / 2.0F, .w = kTextWidth, .h = kTextHeight}}
		)
		.template set<engine::ui::UIElement>({.z_index = kOverlayZ + 1, .visible = true})
		.template set<engine::ui::Label>({
			.text = text,
			.font_size = 28.0F,
			.wrap = true,
			.outline = 2.0F,
		});
	return (height + kTextHeight) / 2.0F + kButtonGap;
}

float ScreenWidth(const flecs::world& world) {
	return static_cast<float>(world.get<engine::platform::PlatformRef>().ptr->Width());
}

void Show(const flecs::world& world, const std::string& reason) {
	const float buttonsTop = Cover<DisconnectedOverlay>(world, "DisconnectedOverlay", std::format("Disconnected: {}", reason));
	// Side by side under the text, the Start screen's on the left.
	const float buttonsLeft = (ScreenWidth(world) - 2.0F * kButtonWidth - kButtonGap) / 2.0F;
	AddButton<DisconnectedOverlay>(
		world, "DisconnectedStartScreenButton", "Start screen", buttonsLeft, buttonsTop,
		[](const flecs::entity e) { e.world().add<StartScreenRequested>(); }
	);
	AddButton<DisconnectedOverlay>(
		world, "DisconnectedQuitButton", "Quit", buttonsLeft + kButtonWidth + kButtonGap, buttonsTop,
		[](const flecs::entity e) { e.world().add<QuitRequested>(); }
	);
}

void ShowConnecting(const flecs::world& world, const std::string& address) {
	const float buttonsTop =
		Cover<ConnectingOverlay>(world, "ConnectingOverlay", std::format("Connecting to {}...", address));
	// Cancel ends the Session as the Start screen button does, which drops the half-made connection.
	AddButton<ConnectingOverlay>(
		world, "ConnectingCancelButton", "Cancel", (ScreenWidth(world) - kButtonWidth) / 2.0F, buttonsTop,
		[](const flecs::entity e) { e.world().add<StartScreenRequested>(); }
	);
}

} // namespace

DisconnectedOverlayModule::DisconnectedOverlayModule(flecs::world& world) {
	world.import<NetcodeClientModule>();
	world.module<DisconnectedOverlayModule>();
	world.component<QuitRequested>();
	world.component<DisconnectedOverlay>();
	world.component<ConnectingOverlay>();
	world.component<StartScreenRequested>();

	// A Frame system, so it runs whether or not any Tick does. It builds the overlay once the Session is lost and
	// takes it down once a new Session (or the Start screen) has cleared ConnectionLost.
	world.system("ShowDisconnectedOverlay").kind(flecs::PostLoad).run([](flecs::iter& it) {
		while (it.next()) {
		}
		flecs::world world = it.world();
		const auto* lost = world.try_get<ConnectionLost>();
		const bool shown = world.lookup("DisconnectedOverlay");
		if (lost != nullptr && !shown) {
			Show(world, lost->reason);
		}
		else if (lost == nullptr && shown) {
			world.delete_with<DisconnectedOverlay>();
		}
	});

	// While a Join waits for its Welcome, which can take about 10 s to fail, so the screen doesn't look frozen.
	world.system("ShowConnectingOverlay").kind(flecs::PostLoad).run([](flecs::iter& it) {
		while (it.next()) {
		}
		flecs::world world = it.world();
		const auto* playMode = world.try_get<SessionPlayMode>();
		const bool waiting = playMode != nullptr && playMode->mode == PlayMode::Connecting && !world.has<Welcome>() &&
							 !world.has<ConnectionLost>();
		const bool shown = world.lookup("ConnectingOverlay");
		if (waiting && !shown) {
			ShowConnecting(world, playMode->address);
		}
		else if (!waiting && shown) {
			world.delete_with<ConnectingOverlay>();
		}
	});
}

} // namespace trillek::netcode
