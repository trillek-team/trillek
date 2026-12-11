#pragma once

#include <flecs.h>

namespace trillek::movement {

// Mouselook sensitivity in radians per window pixel of mouse motion while the cursor is locked. Look reads the
// unscaled delta (InputState mouse.raw_relative), so a given hand movement turns as far whatever the window size.
constexpr float kLookSensitivity = 0.0025F;

// Client-local tag on the one Avatar this Client's Player controls: the Avatar the Server's Welcome named. Every other
// Avatar in the Client's world belongs to another Player, and input never touches it.
struct OwnAvatar {};

// Client-only Flecs module whose SampleAvatarInput system turns the Player's input into its own Avatar's MoveIntent
// and ViewAngles (the entity tagged OwnAvatar) once per Frame, which MovementModule's ApplyMoveIntent system then acts
// on each Tick. It is a FrameSample system (PostLoad, after the Framework's InputPoll), so it runs before the Frame's
// Ticks and they see this Frame's sample; the camera reads ViewAngles every Frame, and the body's facing follows on
// the Tick:
// - WASD sets the move axes; opposite keys cancel. In Focus (see FocusModule, which it imports) they're zero.
// - The cursor lock is InputGateModule's (input_gate.hpp), imported first along with its gate, which zeroes this
//   Frame's move keys and mouse motion whenever gameplay input is off. The lock is read from the InputSample every Frame
//   and never cached, because the browser can drop it on its own.
// - While locked, mouse motion turns (yaw) and pitches the view, and pitch goes to the Avatar's Camera child. In Focus
//   the yaw goes to the Focus pair's yawOffset instead, which the Camera child takes as its own yaw, so the Avatar's
//   rotation stays frozen. While the Focus camera frames a Screen (FocusFraming) mouse look is off, and this system
//   poses the camera, easing it between the look and the framing.
// Its RecordInputCommand system runs on the Tick and queues the own Avatar's Input Command (input_command.hpp) for
// the Server, numbered by the Tick, once the Avatar has taken its first Server state, and notes it for Prediction, so
// it imports NetcodeClientModule and PredictionModule (prediction.hpp).
class AvatarInputModule {
public:
	explicit AvatarInputModule(flecs::world& world);
};

} // namespace trillek::movement
