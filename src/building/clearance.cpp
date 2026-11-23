#include "building/clearance.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/constants.hpp>

#include "building/overlap.hpp"
#include "building/structure.hpp"

namespace trillek::building {

namespace {

// The spacing of the places tried, around each ring and from one ring to the next.
constexpr float kSearchStep = 0.25F;

aim::Capsule Shifted(const aim::Capsule& capsule, const glm::vec3 shift) {
	return {.a = capsule.a + shift, .b = capsule.b + shift, .radius = capsule.radius};
}

// Whether `capsule` overlaps any of `cells`, the Cells filled in the Structure posed at `pose`. Only those around the
// capsule are looked at.
bool OverlapsAnyCell(const StructurePose& pose, const CellMap& cells, const aim::Capsule& capsule) {
	const glm::vec3 a = WorldToGrid(pose, capsule.a);
	const glm::vec3 b = WorldToGrid(pose, capsule.b);
	const Cell low = NearestCell(glm::min(a, b) - capsule.radius);
	const Cell high = NearestCell(glm::max(a, b) + capsule.radius);
	bool overlaps = false;
	ForEachCell(low, {high.x - low.x + 1, high.y - low.y + 1, high.z - low.z + 1}, [&](const Cell& cell) {
		overlaps = overlaps
			|| (cells.parts.contains(cell) && BoxOverlapsCapsule(PartBox(pose, cell, {1, 1, 1}), capsule));
	});
	return overlaps;
}

} // namespace

bool OverlapsAnyPart(const flecs::world& world, const aim::Capsule& capsule) {
	bool overlaps = false;
	WorldOf(world).each(world.id<Structure>(), [&](const flecs::entity structure) {
		const auto* pose = structure.try_get<StructurePose>();
		const auto* cells = structure.try_get<CellMap>();
		if (!structure.has(flecs::Prefab) && pose != nullptr && cells != nullptr) {
			overlaps = overlaps || OverlapsAnyCell(*pose, *cells, capsule);
		}
	});
	return overlaps;
}

std::optional<glm::vec3> ShiftClearOfParts(const flecs::world& world, const aim::Capsule& capsule) {
	if (!OverlapsAnyPart(world, capsule)) {
		return glm::vec3{0.0F};
	}
	// Rings outward, nearest first, each tried around evenly at about kSearchStep apart.
	for (float radius = kSearchStep; radius <= kClearSearchRadius; radius += kSearchStep) {
		const int places = std::max(8, static_cast<int>(std::ceil(glm::two_pi<float>() * radius / kSearchStep)));
		for (int i = 0; i < places; ++i) {
			const float angle = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(places);
			const glm::vec3 shift{radius * std::cos(angle), 0.0F, radius * std::sin(angle)};
			if (!OverlapsAnyPart(world, Shifted(capsule, shift))) {
				return shift;
			}
		}
	}
	return std::nullopt;
}

} // namespace trillek::building
