#include "building/connectivity.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "building/orientation.hpp"

namespace trillek::building {

namespace {

constexpr std::array<Cell, 6> kNeighborSteps{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};

// A Part type turned to one orientation: its footprint and its Connection Points about its center.
struct Shape {
	Cell footprint{1, 1, 1};
	std::vector<ConnectionPoint> points;
};

// A Part with what the search needs of it: its shape, shared by every Part of its type and orientation, and its center
// in the grid.
struct Placed {
	const PartEntry* entry{nullptr};
	const Shape* shape{nullptr};
	glm::vec3 center{0.0F};
};

// Each shape a Part list uses, worked out once rather than once per Part: a Structure can hold thousands.
class Shapes {
public:
	explicit Shapes(const PartTypeLookup& typeOf) : typeOf_(typeOf) {}

	const Shape& Of(const PartEntry& entry) {
		auto [found, fresh] = shapes_.try_emplace({entry.type, entry.orientation});
		if (fresh) {
			if (const PartType* type = typeOf_(entry.type)) {
				found->second = {
					.footprint = OrientedFootprint(type->footprint, entry.orientation),
					.points = OrientedConnectionPoints(*type, entry.orientation),
				};
			}
		}
		return found->second;
	}

private:
	const PartTypeLookup& typeOf_;
	std::map<std::pair<std::string_view, std::uint32_t>, Shape> shapes_;
};

bool Joined(const Placed& a, const Placed& b) {
	const glm::vec3 offset = b.center - a.center;
	for (const ConnectionPoint& mine : a.shape->points) {
		for (const ConnectionPoint& theirs : b.shape->points) {
			if (glm::length(mine.position - theirs.position - offset) < kMeetTolerance
				&& glm::length(mine.direction + theirs.direction) < kMeetTolerance) {
				return true;
			}
		}
	}
	return false;
}

} // namespace

bool StaysConnected(const std::vector<PartEntry>& parts, const Cell& removed, const PartTypeLookup& typeOf) {
	return RemovalCheck(parts, typeOf).Stays(removed);
}

bool PartsJoined(const PartEntry& a, const PartType& aType, const PartEntry& b, const PartType& bType) {
	const auto place = [](const PartEntry& entry, const PartType& type, Shape& shape) {
		shape = {
			.footprint = OrientedFootprint(type.footprint, entry.orientation),
			.points = OrientedConnectionPoints(type, entry.orientation),
		};
		return Placed{.entry = &entry, .shape = &shape, .center = PartCenter(entry.anchor, shape.footprint)};
	};
	Shape aShape;
	Shape bShape;
	return Joined(place(a, aType, aShape), place(b, bType, bShape));
}

RemovalCheck::RemovalCheck(const std::vector<PartEntry>& parts, const PartTypeLookup& typeOf) {
	Shapes shapes(typeOf);
	std::vector<Placed> placed;
	placed.reserve(parts.size());
	indexOf_.reserve(parts.size());
	for (const PartEntry& entry : parts) {
		const Shape& shape = shapes.Of(entry);
		placed.push_back({.entry = &entry, .shape = &shape, .center = PartCenter(entry.anchor, shape.footprint)});
	}
	std::unordered_map<Cell, std::size_t, CellHash> byCell;
	byCell.reserve(placed.size() * 2);
	for (std::size_t i = 0; i < placed.size(); ++i) {
		indexOf_[placed[i].entry->anchor] = i;
		ForEachCell(placed[i].entry->anchor, placed[i].shape->footprint, [&](const Cell& cell) { byCell[cell] = i; });
	}
	const auto rootAt = indexOf_.find(kRootAnchor);
	hasRoot_ = rootAt != indexOf_.end();
	cut_.assign(placed.size(), false);
	if (!hasRoot_) {
		return;
	}
	// The Parts that are joined: edges between the Parts of neighboring Cells whose Connection Points meet.
	std::vector<std::vector<std::size_t>> joined(placed.size());
	for (std::size_t i = 0; i < placed.size(); ++i) {
		ForEachCell(placed[i].entry->anchor, placed[i].shape->footprint, [&](const Cell& cell) {
			for (const Cell& step : kNeighborSteps) {
				const auto found = byCell.find(cell + step);
				if (found != byCell.end() && found->second != i && Joined(placed[i], placed[found->second])) {
					joined[i].push_back(found->second);
				}
			}
		});
		std::ranges::sort(joined[i]);
		joined[i].erase(std::ranges::unique(joined[i]).begin(), joined[i].end());
	}
	// Depth first from the Root Part, with no recursion, since a Structure can be a long chain: a Part other than the
	// Root Part is a cut when a child of it in the search can't reach above it by any other way, and the search's
	// own start never is, since the Root Part goes only as the last Part.
	constexpr std::size_t kNone = static_cast<std::size_t>(-1);
	const std::size_t root = rootAt->second;
	std::vector<std::size_t> order(placed.size(), kNone);
	std::vector<std::size_t> low(placed.size(), 0);
	std::vector<std::size_t> parent(placed.size(), kNone);
	std::vector<std::size_t> next(placed.size(), 0);
	std::vector<std::size_t> stack{root};
	std::size_t counter = 0;
	order[root] = low[root] = counter++;
	while (!stack.empty()) {
		const std::size_t at = stack.back();
		if (next[at] < joined[at].size()) {
			const std::size_t to = joined[at][next[at]++];
			if (order[to] == kNone) {
				parent[to] = at;
				order[to] = low[to] = counter++;
				stack.push_back(to);
			}
			else if (to != parent[at]) {
				low[at] = std::min(low[at], order[to]);
			}
			continue;
		}
		stack.pop_back();
		if (const std::size_t above = parent[at]; above != kNone) {
			low[above] = std::min(low[above], low[at]);
			if (above != root && low[at] >= order[above]) {
				cut_[above] = true;
			}
		}
	}
	// What the search never reached stays cut off whatever goes.
	for (std::size_t i = 0; i < placed.size(); ++i) {
		if (order[i] == kNone) {
			unreached_.push_back(i);
		}
	}
}

bool RemovalCheck::Stays(const Cell& removed) const {
	const auto found = indexOf_.find(removed);
	if (indexOf_.empty()) {
		return true;
	}
	if (!hasRoot_) {
		return false;
	}
	if (removed == kRootAnchor) {
		return indexOf_.size() == 1;
	}
	if (!unreached_.empty()) {
		// Parts the Root Part never reached stay cut off, unless the one that goes is the only one.
		return found != indexOf_.end() && unreached_.size() == 1 && unreached_.front() == found->second;
	}
	return found == indexOf_.end() || !cut_[found->second];
}

} // namespace trillek::building
