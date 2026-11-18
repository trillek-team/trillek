#include "building/connectivity.hpp"

#include <array>
#include <cstddef>
#include <map>
#include <vector>

#include <glm/glm.hpp>

#include "building/orientation.hpp"

namespace trillek::building {

namespace {

constexpr std::array<Cell, 6> kNeighborSteps{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};

// A Part with what the search needs of it: its footprint turned by its orientation and its Connection Points in the
// grid.
struct Placed {
	const PartEntry* entry{nullptr};
	Cell footprint{1, 1, 1};
	std::vector<ConnectionPoint> points;
};

Placed Place(const PartEntry& entry, const PartTypeLookup& typeOf) {
	Placed placed{.entry = &entry};
	if (const PartType* type = typeOf(entry.type)) {
		placed.footprint = OrientedFootprint(type->footprint, entry.orientation);
		placed.points = OrientedConnectionPoints(*type, entry.orientation);
		const glm::vec3 center = PartCenter(entry.anchor, placed.footprint);
		for (ConnectionPoint& point : placed.points) {
			point.position += center;
		}
	}
	return placed;
}

bool Joined(const Placed& a, const Placed& b) {
	for (const ConnectionPoint& mine : a.points) {
		for (const ConnectionPoint& theirs : b.points) {
			if (glm::length(mine.position - theirs.position) < kMeetTolerance
				&& glm::length(mine.direction + theirs.direction) < kMeetTolerance) {
				return true;
			}
		}
	}
	return false;
}

} // namespace

bool StaysConnected(const std::vector<PartEntry>& parts, const Cell& removed, const PartTypeLookup& typeOf) {
	std::vector<Placed> remaining;
	for (const PartEntry& entry : parts) {
		if (entry.anchor != removed) {
			remaining.push_back(Place(entry, typeOf));
		}
	}
	const bool removesRoot = removed == kRootAnchor && remaining.size() + 1 == parts.size();
	if (removesRoot) {
		return remaining.empty();
	}
	if (remaining.empty()) {
		return true;
	}
	std::map<Cell, std::size_t> byCell;
	std::size_t root = remaining.size();
	for (std::size_t i = 0; i < remaining.size(); ++i) {
		ForEachCell(remaining[i].entry->anchor, remaining[i].footprint, [&](const Cell& cell) { byCell[cell] = i; });
		if (remaining[i].entry->anchor == kRootAnchor) {
			root = i;
		}
	}
	if (root == remaining.size()) {
		return false;
	}
	std::vector<bool> reached(remaining.size(), false);
	std::vector<std::size_t> queue{root};
	reached[root] = true;
	for (std::size_t head = 0; head < queue.size(); ++head) {
		const Placed& current = remaining[queue[head]];
		ForEachCell(current.entry->anchor, current.footprint, [&](const Cell& cell) {
			for (const Cell& step : kNeighborSteps) {
				const auto found = byCell.find(cell + step);
				if (found != byCell.end() && !reached[found->second] && Joined(current, remaining[found->second])) {
					reached[found->second] = true;
					queue.push_back(found->second);
				}
			}
		});
	}
	return queue.size() == remaining.size();
}

} // namespace trillek::building
