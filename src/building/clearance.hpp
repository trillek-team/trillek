#pragma once

#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>

#include "aim/aim.hpp"

// Where an Avatar's body can stand clear of the Parts built around it.
namespace trillek::building {

// How far from where it was put the search for a clear place goes, in meters.
inline constexpr float kClearSearchRadius = 8.0F;

// Whether `capsule` overlaps any Part of any Structure in `world` by more than a sliver. A Part counts as its whole
// Cells, as placing counts it.
[[nodiscard]] bool OverlapsAnyPart(const flecs::world& world, const aim::Capsule& capsule);

// The shortest horizontal shift that puts `capsule` clear of every Part: zero when it already is, none when nothing
// within kClearSearchRadius is. Only Parts are checked, not the level's own colliders, so a shift is as small as it
// can be to keep clear of the walls of a level the Spawn Point was placed well inside.
[[nodiscard]] std::optional<glm::vec3> ShiftClearOfParts(const flecs::world& world, const aim::Capsule& capsule);

} // namespace trillek::building
