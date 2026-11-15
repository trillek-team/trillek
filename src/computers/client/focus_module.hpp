#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <flecs.h>

#include "computers/focus.hpp"
#include "computers/keyboard.hpp"

namespace trillek::computers {

// Tag for the bottom-center UI Label that hints at Focus: "E: use" with a Keyboard in range out of Focus, "Esc: leave"
// in Focus, hidden otherwise. The entity also needs a UIRect (its size; UpdateFocusHint places it) and a UIElement.
// Level data's "focus_hint" ({}).
struct FocusHint {};

// Client-local singleton: the Client Tick of the last Focus Command (EnterFocus or LeaveFocus) this Client sent, none
// before the first. The Server's ServerFocus is adopted only once its `command` reaches it, so a stale "not in
// Focus" never ends a Focus just entered.
struct LastFocusCommand {
	std::optional<std::uint64_t> tick;
};

// Client-only Flecs module for the own Avatar's Focus (focus.hpp), which the Client predicts: it enters and leaves at
// once and tells the Server, whose word is final. Its UpdateFocus system (a FrameSample system in PostLoad,
// after the Framework's InputPoll, and registered before SampleAvatarInput so it runs first) puts the Player in and out
// of Focus and sends their typing:
// - Out of Focus, E puts the Avatar in Focus on the nearest Keyboard within its InteractionRange (planar distance,
//   the first found wins a tie) that the Server has bound, through PredictEnterFocus. Nothing in range means E does
//   nothing. The entering E isn't sent.
// - In Focus, each Frame's keys (see TranslateKeys) go to the Server as one Type Command, unless a UI element has
//   keyboard focus (UIFocus.focused is alive). Keys the debug UI captures never reach InputState at all.
// - Esc leaves Focus, through PredictLeaveFocus, and is consumed: its press is cleared from InputState, so
//   SampleAvatarInput doesn't release the cursor lock on it. Moving out of range also leaves Focus.
// - At most one Focus Command goes per Client Tick, so the Server's answers can be told apart by Tick: an E or Esc in
//   a second Frame before that Tick runs does nothing, and leaving range waits for the next.
// Its AdoptServerFocus system, on the Tick after Replication is applied, makes the own Avatar's Focus pair what
// the Server's ServerFocus says, once that has handled the last Focus Command sent (LastFocusCommand): a rejected
// or Server-ended Focus takes the Player out of Focus.
// Its UpdateFocusHint system, in the Frame pipeline after the sample, sets each FocusHint label's text and visibility
// and keeps it at the bottom center of the window.
// However Focus ends, the pair's removal hands its yawOffset to the Avatar's ViewAngles (see Focus).
class FocusModule {
public:
	explicit FocusModule(flecs::world& world);
};

// Puts the own Avatar `avatar` in Focus on `keyboard` now, and queues EnterFocus for the Server. `keyboard` needs a
// Network Id. The caller has checked the Interaction Range.
void PredictEnterFocus(flecs::entity avatar, flecs::entity keyboard);

// Takes the own Avatar `avatar` out of Focus now, and queues LeaveFocus for the Server.
void PredictLeaveFocus(flecs::entity avatar);

// Queues one Frame's typing, `keystrokes` in order, as a Type Command. Nothing for none.
void SendTyping(const flecs::world& world, std::vector<Keystroke> keystrokes);

} // namespace trillek::computers
