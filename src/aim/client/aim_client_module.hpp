#pragma once

#include <flecs.h>
#include <glm/glm.hpp>

namespace trillek::aim {

// Client-local singleton: the Aim, what the own Avatar's eye ray hit first this Frame. The ray starts at the Avatar's
// camera, runs straight ahead of it for its InteractionRange, and passes through the own Avatar but stops at
// anything else: a Part, the level, or another Player's Avatar, which blocks it like a wall. `entity` is the one
// whose body was hit, 0 when the ray hit nothing within range. `origin` and `direction` (unit length) are the ray,
// kept for what draws from the crosshair.
// Cast once per Frame after the camera is posed (PreStore), so a system earlier in the Frame reads the last Frame's.
struct Aim {
	flecs::entity_t entity{0};
	glm::vec3 point{0.0F};
	glm::vec3 normal{0.0F};
	float distance{0.0F};
	glm::vec3 origin{0.0F};
	glm::vec3 direction{0.0F, 0.0F, -1.0F};
};

// Tag for the UI Label at the center of the window that shows where the Aim is. The entity also needs a UIRect (its
// size; PlaceCrosshair centers it) and a UIElement. Level data's "crosshair" ({}).
struct Crosshair {};

// Client-only Flecs module for the Aim. Its CastAim system casts the own Avatar's eye ray through the Framework's
// physics raycast each Frame, in PreStore after the Framework's TransformPropagation has posed the camera, and writes
// Aim. Its PlaceCrosshair system keeps each Crosshair label at the window's center. Imports AimModule and the
// highlights (highlight.hpp).
class AimClientModule {
public:
	explicit AimClientModule(flecs::world& world);
};

// The entity the Aim is on, or a null entity: also null once that entity is gone.
[[nodiscard]] flecs::entity AimedEntity(const flecs::world& world);

} // namespace trillek::aim
