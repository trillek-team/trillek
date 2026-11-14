#pragma once

#include <flecs.h>

namespace trillek::computers {

// Relationship from an Avatar to the Keyboard its Player has Focus on: an exclusive pair (Focus, keyboard). A Local
// Component. Flecs removes the pair when the Keyboard entity is destroyed, which ends Focus.
//
// In Focus, mouse look turns only the camera: `yawOffset` (radians, positive turns left like ViewAngles.yaw) is the
// camera child's yaw relative to the Avatar, and ViewAngles.yaw stays frozen. However Focus ends, the pair's removal
// adds the offset to ViewAngles.yaw (through ClampViewAngles), so the Avatar turns to where the camera looked.
struct Focus {
	float yawOffset{0.0F};
};

// Tag for the bottom-center UI Label that hints at Focus: "E: use" with a Keyboard in range out of Focus, "Esc: leave"
// in Focus, hidden otherwise. The entity also needs a UIRect (its size; UpdateFocusHint places it) and a UIElement.
// Level data's "focus_hint" ({}).
struct FocusHint {};

// The Avatar's Interaction Range in meters: how far across the floor its position may be from a Keyboard's to use it.
// Level data's "interaction_range" ({"radius": ...}).
struct InteractionRange {
	float radius{2.0F};
};

// Client-only Flecs module whose UpdateFocus system (a FrameSample system in PostLoad, after the Framework's
// InputPoll, and registered before SampleAvatarInput so it runs first) puts the Player in and out of Focus and routes
// their typing:
// - Out of Focus, E puts the Avatar in Focus on the nearest Keyboard within its InteractionRange (planar distance,
//   the first found wins a tie). Nothing in range means E does nothing. The entering E isn't sent.
// - In Focus, each Frame's keys go to the Keyboard's KeyboardInput (see TranslateKeys), unless a UI element has
//   keyboard focus (UIFocus.focused is alive). Keys the debug UI captures never reach InputState at all.
// - Esc leaves Focus and is consumed: its press is cleared from InputState, so SampleAvatarInput doesn't release the
//   cursor lock on it. Moving out of range, or the Keyboard going away, also ends Focus.
// Its UpdateFocusHint system, in the Frame pipeline after the sample, sets each FocusHint label's text and visibility
// and keeps it at the bottom center of the window.
class FocusModule {
public:
	explicit FocusModule(flecs::world& world);
};

} // namespace trillek::computers
