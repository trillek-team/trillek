#pragma once

#include <flecs.h>

namespace trillek::movement {

// Mouselook sensitivity in radians per pixel of mouse motion while the cursor is locked.
constexpr float kLookSensitivity = 0.0025F;

// Client-only Flecs module whose SampleAvatarInput system (PostLoad, after the Framework's InputPoll) turns the
// Player's input into the Avatar's MoveIntent and ViewAngles, which MovementModule's ApplyMoveIntent system then
// acts on:
// - WASD sets the move axes; opposite keys cancel. In Focus (see FocusModule, which it imports) they're zero.
// - Right-click toggles the cursor lock and Esc releases it, unless UpdateFocus consumed that Esc to leave Focus.
//   The lock is read from the Platform every frame and never cached, because the browser can drop it on its own.
// - While locked, mouse motion turns (yaw) and pitches the view, and pitch goes to the Avatar's Camera child. In Focus
//   the yaw goes to the Focus pair's yawOffset instead, which the Camera child takes as its own yaw, so the Avatar's
//   rotation stays frozen.
class AvatarInputModule {
public:
	explicit AvatarInputModule(flecs::world& world);
};

} // namespace trillek::movement
