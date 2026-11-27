#pragma once

#include <string>
#include <vector>

#include <flecs.h>

#include "building/ghost.hpp"
#include "engine/engine.hpp"

namespace trillek::building {

// Client-local component on an Avatar: the Client-only entities that draw its Ghost, so they go when it does.
// `type` is the Part type they show, `root` the entity posed at the Ghost, and `parts` the translucent mesh entities
// under it.
struct GhostDraw {
	std::string type;
	flecs::entity root;
	std::vector<flecs::entity> parts;
};

// Client-local singleton: the last SetGhost the own Client sent, so it sends the next only when the Ghost changes.
struct GhostSent {
	SetGhost last;
};

// The tints a Ghost is drawn in, translucent: the own Ghost green when the pre-check accepts the placement and red
// when it refuses, and every other Player's Ghost neutral.
inline constexpr engine::core::Rgba kGhostAccepted{.r = 60, .g = 220, .b = 90, .a = 100};
inline constexpr engine::core::Rgba kGhostRefused{.r = 230, .g = 60, .b = 60, .a = 100};
inline constexpr engine::core::Rgba kGhostRemote{.r = 200, .g = 200, .b = 220, .a = 100};

// How much smaller than its Part the Ghost is drawn, so it never z-fights a Part beside it.
inline constexpr float kGhostScale = 0.95F;

// Client Module for Ghosts. Its UpdateOwnGhost system (PostLoad, after UpdateBuildMode) works out the own Player's
// Ghost: in Build mode, outside Focus, the placement RootPlacement or PartPlacement gives, held and nudged or by the Aim,
// none when they give neither. It draws it at once, green or red by the placement's pre-check, and sends a SetGhost Command whenever
// it differs from the last one sent. Its DrawRemoteGhosts system draws every other Avatar's Ghost component in the
// neutral tint and takes it down when the component goes. A Ghost whose Structure or aimed Part this Client doesn't
// hold yet isn't drawn. A Ghost is Client-only entities with the Part prefab's meshes, never an instance of the prefab,
// so it has no body and the Aim never hits it.
class GhostModule {
public:
	explicit GhostModule(flecs::world& world);
};

} // namespace trillek::building
