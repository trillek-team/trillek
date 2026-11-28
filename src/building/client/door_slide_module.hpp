#pragma once

#include <flecs.h>
#include <glm/vec3.hpp>

namespace trillek::building {

// Client-local component on a Door's panel entity: the state its slide last aimed for, so a change starts a new Tween
// from where the panel is, where the prefab put it (closed), and how far open it is now, 0 closed to 1 open. It also
// marks a panel already seen, so one first seen open snaps instead of sliding.
struct DoorPanelSlide {
	bool open{false};
	glm::vec3 closed{0.0F};
	float openness{0.0F};
};

// How long a panel takes to slide.
inline constexpr float kDoorSlideSeconds = 0.4F;

// Client Module for a Door's panels (Presentation: nothing gameplay reads it). Its SlideDoorPanels system (OnUpdate)
// reads each Door's DoorOpen, which the Door kind's apply sets in both worlds, and eases each child with a DoorPanel by
// its open offset with a Framework Tween on its local Transform: open slides the panels into the jambs, closed slides
// them back. A change mid-slide starts a new Tween from the panel's current openness, and a Door first seen open snaps
// to open. The Server never imports it, so it holds no slide state.
class DoorSlideModule {
public:
	explicit DoorSlideModule(flecs::world& world);
};

} // namespace trillek::building
