#pragma once

#include <flecs.h>

namespace trillek::building {

// Client-local component on a Door's panel entity: the state its slide last aimed for, so a change starts a new Tween
// from where the panel is. It also marks a panel already seen, so one first seen open snaps instead of sliding.
struct DoorPanelSlide {
	bool open{false};
};

// How long the panel takes to slide.
inline constexpr float kDoorSlideSeconds = 0.4F;

// Client Module for the Door's panel (Presentation: nothing gameplay reads it). Its SlideDoorPanels system (OnUpdate)
// reads each Door's DoorOpen, which the Door kind's apply sets in both worlds, and eases the child named `panel` along
// the Door's local +X by its own width with a Framework Tween on its local Transform: open slides into the wall, closed
// slides back. A change mid-slide starts a new Tween from the panel's current offset, and a Door first seen open snaps
// to open. The Server never imports it, so it holds no slide state.
class DoorSlideModule {
public:
	explicit DoorSlideModule(flecs::world& world);
};

} // namespace trillek::building
