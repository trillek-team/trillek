#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "building/cell.hpp"
#include "building/part.hpp"

// The 24 axis-aligned orientations a Part can have in its Structure's grid, and the six faces of a Part's box: what
// placing turns a Part type's footprint and Connection Points by.
namespace trillek::building {

// How many orientations there are: every axis-aligned rotation of a cube.
inline constexpr std::uint32_t kOrientationCount = 24;

// One of a Part's six faces, by its outward direction along the grid's axes: Top +Y, Bottom -Y, Right +X, Left -X,
// Front -Z, Back +Z, as Part type files name them. Reflected by name, so a Command carries it as "Top".
enum class Face { Top, Bottom, Right, Left, Front, Back };

// Every face, in Face's order.
inline constexpr std::array<Face, 6> kFaces{Face::Top, Face::Bottom, Face::Right, Face::Left, Face::Front, Face::Back};

// The outward unit direction of `face`.
[[nodiscard]] glm::vec3 FaceNormal(Face face);

// The name Part type files give `face`: "top", "bottom", "right", "left", "front" or "back".
[[nodiscard]] std::string_view FaceName(Face face);

// The face whose outward direction is `direction`, or none when `direction` isn't along an axis.
[[nodiscard]] std::optional<Face> FaceAlong(glm::vec3 direction);

// The rotation orientation `orientation` (0 to 23) turns a Part by, from its Part type's own frame into its
// Structure's grid. Every entry is -1, 0 or 1 exactly. Orientation 0 is no turn, the one a Root Part has; the others
// go in fours, one four for each way the Part's top can face (+Y, -Y, +X, -X, +Z, -Z), spun a quarter turn more
// about that direction each step. An `orientation` past 23 is no turn.
[[nodiscard]] glm::mat3 OrientationMatrix(std::uint32_t orientation);

// The Euler angles, in radians, a Transform's `rotation` takes to draw and build `orientation` (the Framework composes
// them Z, then Y, then X).
[[nodiscard]] glm::vec3 OrientationEuler(std::uint32_t orientation);

// The orientation that turns a Part's local `attachDirection` to face `face` head on (to its opposite direction), spun
// `spin` quarter turns about `face`'s direction from the lowest-numbered such orientation. None when
// `attachDirection` isn't along an axis, so no orientation can meet a face with it.
[[nodiscard]] std::optional<std::uint32_t> OrientationFacing(glm::vec3 attachDirection, Face face, std::uint32_t spin);

// The box of Cells `footprint` fills turned by `orientation`, as a size along the grid's axes.
[[nodiscard]] Cell OrientedFootprint(const Cell& footprint, std::uint32_t orientation);

// `type`'s Connection Points turned by `orientation`, from the center of the Part's footprint along the grid's axes.
[[nodiscard]] std::vector<ConnectionPoint> OrientedConnectionPoints(const PartType& type, std::uint32_t orientation);

} // namespace trillek::building
