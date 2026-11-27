#pragma once

#include <cstddef>
#include <functional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "building/cell.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"

// Whether a Structure stays whole when a Part goes, as both worlds judge a RemovePart. Pure logic over the Part list and
// the Part types' Connection Points, with no world.
namespace trillek::building {

// How far apart two Connection Points can be and still meet, in meters, and two directions and still face.
inline constexpr float kMeetTolerance = 1e-3F;

// The anchor Cell of a Structure's Root Part: StartStructure always puts it there.
inline constexpr Cell kRootAnchor{0, 0, 0};

// The Part type named `name`, or null for an unknown type, which counts as having no Connection Points.
using PartTypeLookup = std::function<const PartType*(std::string_view)>;

// Whether every Part of `parts` but the one anchored at `removed` still reaches the Root Part, the entry anchored at Cell
// (0, 0, 0), through Connection Points that meet: two Parts are joined when a Connection Point of one, in the grid,
// sits within kMeetTolerance of one of the other's and their directions face opposite ways. The Root Part itself may go
// only when it is the only entry. A `removed` that names no entry removes nothing.
[[nodiscard]] bool StaysConnected(const std::vector<PartEntry>& parts, const Cell& removed, const PartTypeLookup& typeOf);

// Whether the Parts `a`, of type `aType`, and `b`, of type `bType`, in one grid are joined: a Connection Point of one
// meets one of the other's, as StaysConnected judges it.
[[nodiscard]] bool PartsJoined(const PartEntry& a, const PartType& aType, const PartEntry& b, const PartType& bType);

// The answer to StaysConnected for every Part of one Part list, found once: the search walks every Part, so a caller that
// asks about many Parts of a list that doesn't change builds this and asks it. `parts` and `typeOf` are only read while
// building.
class RemovalCheck {
public:
	RemovalCheck(const std::vector<PartEntry>& parts, const PartTypeLookup& typeOf);

	// What StaysConnected(parts, removed, typeOf) says, from the list this was built from.
	[[nodiscard]] bool Stays(const Cell& removed) const;

private:
	std::unordered_map<Cell, std::size_t, CellHash> indexOf_;  // each entry's anchor
	std::vector<bool> cut_;                // whether each entry is one whose removal cuts the rest off the Root Part
	std::vector<std::size_t> unreached_;   // the entries that don't reach the Root Part as they are
	bool hasRoot_{false};
};

} // namespace trillek::building
