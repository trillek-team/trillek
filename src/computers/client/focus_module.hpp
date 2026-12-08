#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <flecs.h>

#include "computers/focus.hpp"
#include "computers/keyboard.hpp"

namespace trillek::computers {

// Tag for the bottom-center UI Label that hints at Focus: "E: use" out of Focus while the Aim is on a Keyboard,
// "E: open" or "E: close" while it is on a Door within reach, "Run by a Computer" on a Door a Computer runs, "E: press" on
// a Button, "(<disk>)" and "E: next (<disk>)" on a Drive, "Esc: leave" in Focus, hidden otherwise. The entity also needs a
// UIRect (its size; UpdateFocusHint places it) and a UIElement.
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
// - Out of Focus, E is Use on what the Aim (aim/client/aim_client_module.hpp) is on, in any mode: it puts the Avatar in
//   Focus on the Keyboard the Aim is on, or inside what it is on, once the Server has bound it, through
//   PredictEnterFocus; or, on a Door whose state has arrived and that building::CheckSetDoor accepts, it queues a
//   SetDoor for the opposite of that state (no Prediction: the Door follows the replicated state, and the hint says
//   "E: open" or "E: close"); or, on a Button that building::CheckPressButton accepts, it queues a PressButton ("E: press");
//   or, on a Drive that building::CheckSetDriveDisk accepts for the next Disk, it queues a SetDriveDisk. On a Door a
//   Computer runs, E does nothing and the hint says "Run by a Computer". The Aim is only as long as the Interaction
//   Range, so that is the range check. Anything else under the Aim means E does nothing. The entering E isn't sent.
// - In Focus, each Frame's keys (see TranslateKeys) go to the Server as one Type Command. Keys a focused UI text field
//   or the debug UI captures never reach InputState at all.
// - Esc leaves Focus, through PredictLeaveFocus, and is consumed: its press is cleared from InputState, so nothing
//   later in the Frame also acts on it. Once entered, Focus no longer follows the Aim: looking
//   away keeps it, and the Avatar stands still in it.
// - At most one Focus Command goes per Client Tick, so the Server's answers can be told apart by Tick: an E or Esc in
//   a second Frame before that Tick runs does nothing.
// - While the Input gate is closed (movement::GameplayInputClosed: the Pause menu, a pause), none of this happens: E
//   enters nothing, Esc is left for the Pause menu, nothing is typed, and the hint and the tint are gone.
// Its AdoptServerFocus system, on the Tick after Replication is applied, makes the own Avatar's Focus pair what
// the Server's ServerFocus says, once that has handled the last Focus Command sent (LastFocusCommand): a rejected
// or Server-ended Focus takes the Player out of Focus.
// Its UpdateFocusHint system, in the Frame pipeline after the sample, sets each FocusHint label's text and visibility
// and keeps it at the bottom center of the window. Its HighlightUsablePart system tints the Part the Aim is on while
// E would act there (enter Focus on its Keyboard, set its Door, press its Button or swap its Drive's Disk; not on a Door a
// Computer runs) (aim/client/highlight.hpp). E, the hint and the tint ask the same question, so they never disagree.
// Its FrameFocusCamera system keeps the own Avatar's FocusFraming (focus_camera.hpp): the camera frames the Screen of the
// Keyboard's Computer, with mouse look off, and eases back out of Focus. Presentation only; nothing is sent.
// However Focus ends, the pair's removal hands its yawOffset to the Avatar's ViewAngles (see Focus).
class FocusModule {
public:
	explicit FocusModule(flecs::world& world);
};

// Puts the own Avatar `avatar` in Focus on `keyboard` now, and queues EnterFocus for the Server, naming the Part
// `keyboard` is a child of. `keyboard` needs a Network Id. The caller has checked it is within the Interaction Range.
void PredictEnterFocus(flecs::entity avatar, flecs::entity keyboard);

// Takes the own Avatar `avatar` out of Focus now, and queues LeaveFocus for the Server.
void PredictLeaveFocus(flecs::entity avatar);

// Queues one Frame's typing, `keystrokes` in order, as a Type Command. Nothing for none.
void SendTyping(const flecs::world& world, std::vector<Keystroke> keystrokes);

} // namespace trillek::computers
