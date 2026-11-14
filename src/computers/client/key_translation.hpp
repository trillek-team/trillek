#pragma once

#include <string_view>
#include <vector>

#include "computers/keyboard.hpp"
#include "engine/input/input_components.hpp"

namespace trillek::computers {

// One frame's input as Keyboard keystrokes, in order: first each printable ASCII character of `typedText` (Shift and
// the layout already applied, its keycode the character and its scancode its key on a US layout, so '!' is the 1 key),
// then the special keys pressed or auto-repeated this frame (Enter, Backspace, Tab, Insert, Delete, the arrows), then
// Shift, Ctrl and Alt on their press only. Every keystroke carries the held modifiers: Shift, Ctrl, and AltGr for
// either Alt key. Esc never produces a keystroke, and characters outside printable ASCII are dropped, since the
// library's keycode is one byte of ASCII.
[[nodiscard]] std::vector<Keystroke> TranslateKeys(
	const engine::input::InputState& input, std::string_view typedText
);

} // namespace trillek::computers
