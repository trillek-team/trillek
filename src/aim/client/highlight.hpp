#pragma once

#include <utility>
#include <vector>

#include <flecs.h>

#include "engine/engine.hpp"

namespace trillek::aim {

// Client-local singleton: the entities to show tinted this Frame, each with its tint. A system that shows something
// about what the Player aims at (the Keyboard E would use, the Part Del would remove) calls Highlight each Frame it
// wants the tint, before ApplyHighlights runs in PreStore. That system tints them, puts back the Material color of any
// entity that has dropped out, and clears the list for the next Frame. Presentation only: nothing here is sent.
struct Highlights {
	std::vector<std::pair<flecs::entity, engine::core::Rgba>> entries;
};

// Client-local component on an entity ApplyHighlights has tinted: its Material color before the tint, and whether
// that Material was its own. One it inherited from its prefab is inherited again once the tint goes.
struct Highlighted {
	engine::core::Rgba original;
	bool ownedMaterial{true};
};

// Shows `entity` tinted `color` this Frame. The last call for one entity wins.
void Highlight(const flecs::world& world, flecs::entity entity, engine::core::Rgba color);

// Registers the highlight components and the ApplyHighlights system. Called by AimClientModule.
void RegisterHighlights(flecs::world& world);

} // namespace trillek::aim
