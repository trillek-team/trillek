#pragma once

#include <compare>
#include <cstdint>
#include <string>

#include <glm/glm.hpp>

namespace trillek::building {

// A Cell of a Structure's grid, by its whole-number coordinates along the grid's axes: (0, 0, 0) is the Root Part's.
// Every Cell is a 1 m cube, so the center of Cell (x, y, z) is that many meters from the grid's origin, the center of
// the Root Part's Cell. Also a size in Cells, as a Part type's footprint.
struct Cell {
	std::int32_t x{0};
	std::int32_t y{0};
	std::int32_t z{0};

	[[nodiscard]] auto operator<=>(const Cell&) const = default;
};

[[nodiscard]] inline Cell operator+(const Cell& a, const Cell& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

// The center of `cell` in its Structure's grid, in meters.
[[nodiscard]] inline glm::vec3 CellCenter(const Cell& cell) {
	return {static_cast<float>(cell.x), static_cast<float>(cell.y), static_cast<float>(cell.z)};
}

} // namespace trillek::building
