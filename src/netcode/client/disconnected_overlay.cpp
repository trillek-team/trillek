#include "netcode/client/disconnected_overlay.hpp"

#include <format>

#include "engine/engine.hpp"
#include "netcode/client/netcode_client_module.hpp"

namespace trillek::netcode {

namespace {

using engine::input::InputState;

// The overlay's own tag, so the Frame finds the entity it made.
struct DisconnectedOverlay {};

constexpr float kTextWidth = 900.0F;
constexpr float kTextHeight = 160.0F;
// Above anything a level puts on screen.
constexpr int kOverlayZ = 1000;

bool AnythingPressed(const InputState& input) {
	for (const auto& key : input.keys) {
		if (key.pressed) {
			return true;
		}
	}
	return input.mouse.left.pressed || input.mouse.right.pressed;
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
			.text = std::format("Disconnected: {}\n\nPress any key to quit.", reason),
			.font_size = 28.0F,
			.wrap = true,
			.outline = 2.0F,
		});
}

} // namespace

DisconnectedOverlayModule::DisconnectedOverlayModule(flecs::world& world) {
	world.import<NetcodeClientModule>();
	world.module<DisconnectedOverlayModule>();
	world.component<QuitRequested>();
	world.component<DisconnectedOverlay>();

	// A Frame system, so it runs whether or not any Tick does. The press that quits has to come after the overlay
	// appears, so the Frame that shows it doesn't also read one.
	world.system("ShowDisconnectedOverlay").kind(flecs::PostLoad).run([](flecs::iter& it) {
		while (it.next()) {
		}
		flecs::world world = it.world();
		const auto* lost = world.try_get<ConnectionLost>();
		if (lost == nullptr) {
			return;
		}
		if (!world.lookup("DisconnectedOverlay")) {
			Show(world, lost->reason);
			return;
		}
		if (AnythingPressed(world.get<InputState>())) {
			world.add<QuitRequested>();
		}
	});
}

} // namespace trillek::netcode
