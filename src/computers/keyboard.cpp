#include "computers/keyboard.hpp"

#include "engine/level/level_module.hpp"

namespace trillek::computers {

void RegisterKeyboard(flecs::world& world) {
	world.component<Keyboard>();
	world.component<Keystroke>()
		.member("scancode", &Keystroke::scancode)
		.member("keycode", &Keystroke::keycode)
		.member("modifiers", &Keystroke::modifiers);
	// Shown as its length, which is all the Explorer needs to see keystrokes arrive and drain.
	world.component<KeyboardInput>()
		.opaque(flecs::U32)
		.serialize([](const flecs::serializer* s, const KeyboardInput* data) {
			const auto length = static_cast<std::uint32_t>(data->pending.size());
			return s->value(length);
		});
	engine::level::RegisterTag<Keyboard>(world, "keyboard");
}

} // namespace trillek::computers
