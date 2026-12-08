#include "computers/server/keyboard_device.hpp"

#include <memory>

#include <devices/gkeyb.hpp>
#include <vcomputer.hpp>

#include "computers/computer_module.hpp"
#include "computers/keyboard.hpp"
#include "computers/server/computer_server_module.hpp"

namespace trillek::computers {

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

void RegisterKeyboardDevice(flecs::world& world) {
	world.observer("CreateKeyboardLibraryDevice")
		.with<Keyboard>()
		.event(flecs::OnAdd)
		.each([](const flecs::entity e) {
			e.set<DeviceRuntime>({std::make_shared<gk::GKeyboardDev>()});
			e.set<KeyboardInput>({});
		});

	// A Device tick system: after every Tick's Computer step, hand the pending keystrokes to the library device, so the
	// program reads them on the next Tick. The queue empties every Tick, so a Keyboard whose Computer didn't boot or
	// didn't plug it in (a slot clash) drops its keystrokes rather than piling them up.
	// The Computer is looked up from the Device rather than matched by an optional term on a query variable: Flecs
	// answers that by walking every entity in the world.
	world.system<const DeviceRuntime, const DeviceSlot, KeyboardInput>("DrainKeyboardInput")
		.kind(0)
		.with<Keyboard>()
		.with<WiredTo>(flecs::Any)
		.each(
			[](const flecs::entity device, const DeviceRuntime& runtime, const DeviceSlot& slot, KeyboardInput& input) {
				if (input.pending.empty()) {
					return;
				}
				const flecs::entity wired = device.target<WiredTo>();
				const auto* computer = wired ? wired.try_get<ComputerRuntime>() : nullptr;
				if (computer != nullptr && computer->libraryComputer->GetDevice(slot.slot) == runtime.device) {
					auto& keyboard = static_cast<gk::GKeyboardDev&>(*runtime.device);
					for (const auto& [scancode, keycode, modifiers] : input.pending) {
						// False when the library's buffer is full: the keystroke is dropped.
						(void)keyboard.SendKeyEvent(scancode, keycode, modifiers);
					}
				}
				input.pending.clear();
			}
		)
		.add<DeviceTickSystem>();
}

} // namespace trillek::computers
