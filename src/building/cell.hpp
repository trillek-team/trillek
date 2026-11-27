#pragma once

#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <string>

#include <flecs.h>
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

// A hash of a Cell, for unordered containers keyed by one: a large Structure's lookups by Cell are many.
struct CellHash {
	[[nodiscard]] std::size_t operator()(const Cell& cell) const {
		constexpr std::uint64_t kMix = 0x9E3779B97F4A7C15ULL;
		std::uint64_t hash = static_cast<std::uint32_t>(cell.x);
		hash = (hash * kMix) ^ static_cast<std::uint32_t>(cell.y);
		hash = (hash * kMix) ^ static_cast<std::uint32_t>(cell.z);
		return static_cast<std::size_t>(hash * kMix);
	}
};

// The center of `cell` in its Structure's grid, in meters.
[[nodiscard]] inline glm::vec3 CellCenter(const Cell& cell) {
	return {static_cast<float>(cell.x), static_cast<float>(cell.y), static_cast<float>(cell.z)};
}

// The Cell whose center is nearest `point`, in a Structure's grid; also a size rounded to whole Cells.
[[nodiscard]] inline Cell NearestCell(const glm::vec3 point) {
	return {
		static_cast<std::int32_t>(std::lround(point.x)),
		static_cast<std::int32_t>(std::lround(point.y)),
		static_cast<std::int32_t>(std::lround(point.z)),
	};
}

// Calls `visit` with each Cell of the box of `size` Cells whose lowest corner is `anchor`.
template<typename Visit>
void ForEachCell(const Cell& anchor, const Cell& size, Visit&& visit) {
	for (std::int32_t x = 0; x < size.x; ++x) {
		for (std::int32_t y = 0; y < size.y; ++y) {
			for (std::int32_t z = 0; z < size.z; ++z) {
				visit(anchor + Cell{x, y, z});
			}
		}
	}
}

// Reflects Cell, for the Commands that carry one. A no-op once it is, so the modules that need it (BuildingModule, and
// ComputerModule for EnterFocus, which building depends on) each call it.
void RegisterCell(flecs::world& world);

} // namespace trillek::building
