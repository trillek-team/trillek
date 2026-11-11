#include "shared/keyboard.hpp"

#include <memory>

#include <devices/gkeyb.hpp>
#include <vcomputer.hpp>

#include "engine/level/level_module.hpp"
#include "shared/computer_module.hpp"

namespace trillek::shared {

namespace {

namespace gk = computer::gkeyboard;

static_assert(keyboard_scancode::kUnknown == gk::SCAN_UNKNOWN);
static_assert(keyboard_scancode::kEnter == gk::SCAN_ENTER && keyboard_scancode::kTab == gk::SCAN_TAB);
static_assert(keyboard_scancode::kBackspace == gk::SCAN_BACKSPACE);
static_assert(keyboard_scancode::kInsert == gk::SCAN_INSERT && keyboard_scancode::kDelete == gk::SCAN_DELETE);
static_assert(keyboard_scancode::kRight == gk::SCAN_RIGHT && keyboard_scancode::kLeft == gk::SCAN_LEFT);
static_assert(keyboard_scancode::kDown == gk::SCAN_DOWN && keyboard_scancode::kUp == gk::SCAN_UP);
static_assert(keyboard_scancode::kLeftShift == gk::SCAN_LEFT_SHIFT);
static_assert(keyboard_scancode::kLeftControl == gk::SCAN_LEFT_CONTROL);
static_assert(keyboard_scancode::kLeftAlt == gk::SCAN_LEFT_ALT);
static_assert(keyboard_scancode::kRightShift == gk::SCAN_RIGHT_SHIFT);
static_assert(keyboard_scancode::kRightControl == gk::SCAN_RIGHT_CONTROL);
static_assert(keyboard_scancode::kRightAlt == gk::SCAN_RIGHT_ALT);

static_assert(keyboard_keycode::kDelete == gk::KEY_DELETE && keyboard_keycode::kAlt == gk::KEY_ALT);
static_assert(keyboard_keycode::kBackspace == gk::KEY_BACKSPACE && keyboard_keycode::kTab == gk::KEY_TAB);
static_assert(keyboard_keycode::kReturn == gk::KEY_RETURN && keyboard_keycode::kShift == gk::KEY_SHIFT);
static_assert(keyboard_keycode::kControl == gk::KEY_CONTROL && keyboard_keycode::kInsert == gk::KEY_INSERT);
static_assert(keyboard_keycode::kArrowUp == gk::KEY_ARROW_UP && keyboard_keycode::kArrowDown == gk::KEY_ARROW_DOWN);
static_assert(keyboard_keycode::kArrowLeft == gk::KEY_ARROW_LEFT);
static_assert(keyboard_keycode::kArrowRight == gk::KEY_ARROW_RIGHT);

static_assert(keyboard_modifier::kShift == gk::KEY_MOD_SHIFT && keyboard_modifier::kCtrl == gk::KEY_MOD_CTRL);
static_assert(keyboard_modifier::kAltGr == gk::KEY_MOD_ALTGR);

} // namespace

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

	world.observer("CreateKeyboardLibraryDevice")
		.with<Keyboard>()
		.event(flecs::OnAdd)
		.each([](const flecs::entity e) {
			e.set<DeviceRuntime>({std::make_shared<gk::GKeyboardDev>()});
			e.set<KeyboardInput>({});
		});

	// A Device tick system: after every fixed tick, hand the pending keystrokes to the library device, so the program
	// reads them on the next tick. The queue empties every tick, so a Keyboard whose Computer didn't boot or didn't
	// plug it in (a slot clash) drops its keystrokes rather than piling them up.
	world.system<const DeviceRuntime, const DeviceSlot, KeyboardInput, const ComputerRuntime*>("DrainKeyboardInput")
		.kind(0)
		.with<Keyboard>()
		.with<WiredTo>("$computer")
		.term_at(3)
		.src("$computer")
		.each([](const DeviceRuntime& runtime,
				 const DeviceSlot& slot,
				 KeyboardInput& input,
				 const ComputerRuntime* computer) {
			if (computer != nullptr && computer->libraryComputer->GetDevice(slot.slot) == runtime.device) {
				auto& keyboard = static_cast<gk::GKeyboardDev&>(*runtime.device);
				for (const auto& [scancode, keycode, modifiers] : input.pending) {
					// False when the library's buffer is full: the keystroke is dropped.
					(void)keyboard.SendKeyEvent(scancode, keycode, modifiers);
				}
			}
			input.pending.clear();
		})
		.add<DeviceTickSystem>();
}

} // namespace trillek::shared
