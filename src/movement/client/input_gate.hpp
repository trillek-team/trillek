#pragma once

#include <array>

#include <flecs.h>

#include "engine/engine.hpp"

namespace trillek::movement {

// Client-local world tag: the online Pause menu is open. It pauses nothing but the Player's own input (ADR 0010), so
// the input gate closes while it is on the world.
struct MenuOpen {};

// The keys that move the own Avatar, which the input gate zeroes and SampleAvatarInput reads: walking, and Space and
// Ctrl, which jump, rise and sink.
constexpr std::array<int, 6> kMoveKeys{
	engine::input::KeyCode::W,
	engine::input::KeyCode::A,
	engine::input::KeyCode::S,
	engine::input::KeyCode::D,
	engine::input::KeyCode::Space,
	engine::input::KeyCode::LeftCtrl,
};

// Client-local singleton: the Alt rule's memory. `altHeld` while Alt is down; `lockedBeforeAlt` is whether the
// cursor was locked when it went down, so releasing Alt gives back only what it took.
struct CursorState {
	bool altHeld{false};
	bool lockedBeforeAlt{false};
};

// Whether a reason holds for gameplay input to be off: MenuOpen, scene::Paused (the Offline Pause menu), or the Start
// scene active. A focused text field is not among them: the Framework already withholds the keyboard from InputState.
[[nodiscard]] bool GameplayInputClosed(const flecs::world& world);

// Client-only Flecs module holding the Input gate, the one place that decides gameplay input is off, and the cursor
// rule. Both are FrameSample systems in PostLoad, after the Framework's InputPoll and before SampleAvatarInput, which
// imports this Module first. They run every Frame and carry no Pausable, so they work under scene::Paused.
// - GateGameplayInput: while GameplayInputClosed holds, zeroes the move keys and the mouse delta in InputState, so
//   the own Avatar's MoveIntent and look are zero. RecordInputCommand still queues an Input Command every Tick, each
//   a zero one, which keeps the Server's Avatar standing still.
// - UpdateCursor: the cursor is free while GameplayInputClosed holds. In play a right click toggles the lock. Alt frees
//   the cursor on the press and relocks it on the release only if it was locked when Alt went down. Escape does
//   nothing to the cursor: the Pause menu frees it when it opens.
class InputGateModule {
public:
	explicit InputGateModule(flecs::world& world);
};

} // namespace trillek::movement
