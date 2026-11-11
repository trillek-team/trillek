#include "client/key_translation.hpp"

#include <array>
#include <cstdint>

namespace trillek::client {

namespace {

using engine::input::InputState;
namespace KeyCode = engine::input::KeyCode;
namespace scan = shared::keyboard_scancode;
namespace key = shared::keyboard_keycode;
namespace mod = shared::keyboard_modifier;

struct SpecialKey {
	int key;
	std::uint16_t scancode;
	std::uint8_t keycode;
};

// Sent on press and on each auto-repeat, so a held key edits like a real keyboard's.
constexpr std::array kEditingKeys{
	SpecialKey{KeyCode::Return, scan::kEnter, key::kReturn},
	SpecialKey{KeyCode::NumPadEnter, scan::kEnter, key::kReturn},
	SpecialKey{KeyCode::Backspace, scan::kBackspace, key::kBackspace},
	SpecialKey{KeyCode::Tab, scan::kTab, key::kTab},
	SpecialKey{KeyCode::Insert, scan::kInsert, key::kInsert},
	SpecialKey{KeyCode::Delete, scan::kDelete, key::kDelete},
	SpecialKey{KeyCode::Right, scan::kRight, key::kArrowRight},
	SpecialKey{KeyCode::Left, scan::kLeft, key::kArrowLeft},
	SpecialKey{KeyCode::Down, scan::kDown, key::kArrowDown},
	SpecialKey{KeyCode::Up, scan::kUp, key::kArrowUp},
};

// Sent on press only.
constexpr std::array kModifierKeys{
	SpecialKey{KeyCode::LeftShift, scan::kLeftShift, key::kShift},
	SpecialKey{KeyCode::RightShift, scan::kRightShift, key::kShift},
	SpecialKey{KeyCode::LeftCtrl, scan::kLeftControl, key::kControl},
	SpecialKey{KeyCode::RightCtrl, scan::kRightControl, key::kControl},
	SpecialKey{KeyCode::LeftAlt, scan::kLeftAlt, key::kAlt},
	SpecialKey{KeyCode::RightAlt, scan::kRightAlt, key::kAlt},
};

std::uint8_t HeldModifiers(const InputState& input) {
	std::uint8_t bits = 0;
	if (input.IsKeyDown(KeyCode::LeftShift) || input.IsKeyDown(KeyCode::RightShift)) {
		bits |= mod::kShift;
	}
	if (input.IsKeyDown(KeyCode::LeftCtrl) || input.IsKeyDown(KeyCode::RightCtrl)) {
		bits |= mod::kCtrl;
	}
	if (input.IsKeyDown(KeyCode::LeftAlt) || input.IsKeyDown(KeyCode::RightAlt)) {
		bits |= mod::kAltGr;
	}
	return bits;
}

// The key a printable ASCII character is typed on, on a US layout, as the library's scancode: its unshifted
// character, uppercase for letters.
std::uint16_t ScancodeFor(const char c) {
	if (c >= 'a' && c <= 'z') {
		return static_cast<std::uint16_t>(c - 'a' + 'A');
	}
	constexpr std::string_view shifted = R"(!@#$%^&*()_+{}|:"<>?~)";
	constexpr std::string_view unshifted = R"(1234567890-=[]\;',./`)";
	if (const auto at = shifted.find(c); at != std::string_view::npos) {
		return static_cast<std::uint16_t>(unshifted[at]);
	}
	return static_cast<std::uint16_t>(c);
}

} // namespace

std::vector<shared::Keystroke> TranslateKeys(const InputState& input, const std::string_view typedText) {
	const std::uint8_t modifiers = HeldModifiers(input);
	std::vector<shared::Keystroke> keystrokes;
	for (const char c : typedText) {
		if (c >= ' ' && c <= '~') {
			keystrokes.push_back(
				{.scancode = ScancodeFor(c), .keycode = static_cast<std::uint8_t>(c), .modifiers = modifiers}
			);
		}
	}
	for (const auto& [key, scancode, keycode] : kEditingKeys) {
		if (input.WasKeyPressedOrRepeated(key)) {
			keystrokes.push_back({.scancode = scancode, .keycode = keycode, .modifiers = modifiers});
		}
	}
	for (const auto& [key, scancode, keycode] : kModifierKeys) {
		if (input.WasKeyPressed(key)) {
			keystrokes.push_back({.scancode = scancode, .keycode = keycode, .modifiers = modifiers});
		}
	}
	return keystrokes;
}

} // namespace trillek::client
