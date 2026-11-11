#pragma once

#include <cstdint>
#include <vector>

#include <flecs.h>

namespace trillek::shared {

// A Keyboard, the library's generic Western/Latin keyboard. Authored on a Vidstand's `keyboard` child, with a
// DeviceSlot and a WiredTo its Computer.
struct Keyboard {};

// One key event in the library's own codes: the physical key (a keyboard_scancode), what it typed (a printable ASCII
// character or a keyboard_keycode) and the held keyboard_modifier bits.
struct Keystroke {
	std::uint16_t scancode{0};
	std::uint8_t keycode{0};
	std::uint8_t modifiers{0};

	[[nodiscard]] bool operator==(const Keystroke&) const = default;
};

// A Keyboard's pending keystrokes as plain data: the Client appends, and the Keyboard's Device tick system drains them
// into the library device in order after each fixed tick, so the program reads them on the next. A keystroke that
// finds the library's 64-event buffer full is dropped, as on real hardware. The future command payload, the way
// MoveIntent is for movement. Reflected as its length only.
struct KeyboardInput {
	std::vector<Keystroke> pending;
};

// The library's scancodes for the keys that aren't printable characters. A printable character's scancode is its key's
// unshifted ASCII, uppercase for letters ('a' and 'A' are both 65).
namespace keyboard_scancode {
inline constexpr std::uint16_t kUnknown = 0xFFFF;
inline constexpr std::uint16_t kEnter = 257;
inline constexpr std::uint16_t kTab = 258;
inline constexpr std::uint16_t kBackspace = 259;
inline constexpr std::uint16_t kInsert = 260;
inline constexpr std::uint16_t kDelete = 261;
inline constexpr std::uint16_t kRight = 262;
inline constexpr std::uint16_t kLeft = 263;
inline constexpr std::uint16_t kDown = 264;
inline constexpr std::uint16_t kUp = 265;
inline constexpr std::uint16_t kLeftShift = 340;
inline constexpr std::uint16_t kLeftControl = 341;
inline constexpr std::uint16_t kLeftAlt = 342;
inline constexpr std::uint16_t kRightShift = 344;
inline constexpr std::uint16_t kRightControl = 345;
inline constexpr std::uint16_t kRightAlt = 346;
} // namespace keyboard_scancode

// The library's keycodes for the keys that aren't printable characters.
namespace keyboard_keycode {
inline constexpr std::uint8_t kDelete = 0x05;
inline constexpr std::uint8_t kAlt = 0x06;
inline constexpr std::uint8_t kBackspace = 0x08;
inline constexpr std::uint8_t kTab = 0x09;
inline constexpr std::uint8_t kReturn = 0x0D;
inline constexpr std::uint8_t kShift = 0x0E;
inline constexpr std::uint8_t kControl = 0x0F;
inline constexpr std::uint8_t kInsert = 0x10;
inline constexpr std::uint8_t kArrowUp = 0x12;
inline constexpr std::uint8_t kArrowDown = 0x13;
inline constexpr std::uint8_t kArrowLeft = 0x14;
inline constexpr std::uint8_t kArrowRight = 0x15;
} // namespace keyboard_keycode

// The library's modifier bits.
namespace keyboard_modifier {
inline constexpr std::uint8_t kShift = 0x1;
inline constexpr std::uint8_t kCtrl = 0x2;
inline constexpr std::uint8_t kAltGr = 0x4;
} // namespace keyboard_modifier

// Registers the Keyboard Device type: its components, the observer that creates its library device and KeyboardInput,
// and the Device tick system that drains KeyboardInput. Called by ComputerModule.
void RegisterKeyboard(flecs::world& world);

} // namespace trillek::shared
