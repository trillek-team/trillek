#pragma once

#include <flecs.h>

namespace trillek::client {

// Relationship from an Avatar to the Keyboard its Player has Focus on: an exclusive pair (Focus, keyboard). A Local
// Component. Flecs removes the pair when the Keyboard entity is destroyed, which ends Focus.
struct Focus {};

// The Avatar's Interaction Range in meters: how far across the floor its position may be from a Keyboard's to use it.
// Level data's "interaction_range" ({"radius": ...}).
struct InteractionRange {
	float radius{2.0F};
};

// Client-only Flecs module whose UpdateFocus system (PostLoad, after the Framework's InputPoll, and registered before
// SampleAvatarInput so it runs first) puts the Player in and out of Focus and routes their typing:
// - Out of Focus, E puts the Avatar in Focus on the nearest Keyboard within its InteractionRange (planar distance,
//   the first found wins a tie). Nothing in range means E does nothing. The entering E isn't sent.
// - In Focus, each frame's keys go to the Keyboard's KeyboardInput (see TranslateKeys), unless a UI element has
//   keyboard focus (UIFocus.focused is alive). Keys the debug UI captures never reach InputState at all.
// - Esc leaves Focus and is consumed: its press is cleared from InputState, so SampleAvatarInput doesn't release the
//   cursor lock on it. Moving out of range, or the Keyboard going away, also ends Focus.
class FocusModule {
public:
	explicit FocusModule(flecs::world& world);
};

} // namespace trillek::client
