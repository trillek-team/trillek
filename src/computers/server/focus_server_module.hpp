#pragma once

#include <flecs.h>

namespace trillek::computers {

// Server Module for Focus: the Server's handlers for the Focus Commands, and what they keep on each Avatar,
// the Focus pair and ServerFocus beside it (focus.hpp).
// - EnterFocus puts the Avatar in Focus on the Keyboard inside the Part it names if the nearest point of the Part's
//   box is within the Avatar's Interaction Range of its eye (aim/aim.hpp, with a little slack for a Client's
//   prediction), and rejects it otherwise, which ends any Focus it had. It never recomputes the Client's ray.
// - LeaveFocus ends Focus.
// - Type appends its keystrokes, in order, to the KeyboardInput of the Keyboard the Focus pair names. Out of Focus it
//   is dropped.
// Each Focus Command handled, rejected or not, sets ServerFocus to the outcome and the Command's Client Tick. Its
// EndFocusWithoutKeyboard system, on the Tick, clears ServerFocus's Keyboard once the pair is gone some other way:
// the Keyboard was destroyed. A Player leaving destroys their Avatar, which ends their Focus with it. Imports
// ComputerModule.
class FocusServerModule {
public:
	explicit FocusServerModule(flecs::world& world);
};

} // namespace trillek::computers
