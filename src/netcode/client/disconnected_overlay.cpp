#include "netcode/client/disconnected_overlay.hpp"

#include <format>
#include <functional>
#include <utility>

#include "engine/engine.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::netcode {

namespace {

// The overlay's own tag, so the Frame finds the entity it made.
struct DisconnectedOverlay {};

constexpr float kTextWidth = 900.0F;
constexpr float kTextHeight = 120.0F;
constexpr float kButtonWidth = 200.0F;
constexpr float kButtonHeight = 48.0F;
constexpr float kButtonGap = 24.0F;
// Above anything a level puts on screen.
constexpr int kOverlayZ = 1000;

void AddButton(
	const flecs::world& world, const char* name, const char* label, const float x, const float y,
	std::function<void(flecs::entity)> onClick
) {
	engine::ui::CreateButton(world, {.x = x, .y = y, .w = kButtonWidth, .h = kButtonHeight}, label, std::move(onClick))
		.set_name(name)
		.add<DisconnectedOverlay>()
		.set<engine::ui::UIElement>({.z_index = kOverlayZ + 1, .visible = true});
}

void Show(const flecs::world& world, const std::string& reason) {
	auto& platform = *world.get<engine::platform::PlatformRef>().ptr;
	platform.SetCursorLocked(false);
	const auto width = static_cast<float>(platform.Width());
	const auto height = static_cast<float>(platform.Height());
	world.entity("DisconnectedOverlay")
		.add<DisconnectedOverlay>()
		.set<engine::ui::UIRect>({.rect = {.x = 0.0F, .y = 0.0F, .w = width, .h = height}})
		.set<engine::ui::UIElement>({.z_index = kOverlayZ, .visible = true})
		.set<engine::ui::Panel>({.color = {.r = 0, .g = 0, .b = 0, .a = 200}, .border_thickness = 0.0F});
	world.entity("DisconnectedOverlayText")
		.add<DisconnectedOverlay>()
		.set<engine::ui::UIRect>(
			{.rect = {.x = (width - kTextWidth) / 2.0F, .y = (height - kTextHeight) / 2.0F, .w = kTextWidth, .h = kTextHeight}}
		)
		.set<engine::ui::UIElement>({.z_index = kOverlayZ + 1, .visible = true})
		.set<engine::ui::Label>({
			.text = std::format("Disconnected: {}", reason),
			.font_size = 28.0F,
			.wrap = true,
			.outline = 2.0F,
		});
	// Side by side under the text, the Start screen's on the left.
	const float buttonsLeft = (width - 2.0F * kButtonWidth - kButtonGap) / 2.0F;
	const float buttonsTop = (height + kTextHeight) / 2.0F + kButtonGap;
	AddButton(
		world, "DisconnectedStartScreenButton", "Start screen", buttonsLeft, buttonsTop,
		[](const flecs::entity e) { e.world().add<StartScreenRequested>(); }
	);
	AddButton(
		world, "DisconnectedQuitButton", "Quit", buttonsLeft + kButtonWidth + kButtonGap, buttonsTop,
		[](const flecs::entity e) { e.world().add<QuitRequested>(); }
	);
}

} // namespace

DisconnectedOverlayModule::DisconnectedOverlayModule(flecs::world& world) {
	world.import<NetcodeClientModule>();
	world.module<DisconnectedOverlayModule>();
	world.component<QuitRequested>();
	world.component<DisconnectedOverlay>();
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
}

} // namespace trillek::netcode
