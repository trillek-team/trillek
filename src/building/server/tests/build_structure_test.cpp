// BuildStructure rebuilds only what changed in a Part list: an unchanged Part keeps its child, a changed or removed one
// is replaced or destroyed, and the CellMap follows.

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include <flecs.h>

#include "building/cell.hpp"
#include "building/part.hpp"
#include "building/server/building_server_module.hpp"
#include "building/structure.hpp"
#include "netcode/server/server.hpp"

namespace trillek::building {
namespace {

PartEntry Root() { return {.type = std::string(kRootPartType), .anchor = {0, 0, 0}}; }

PartEntry Cube(const Cell& anchor, const std::uint32_t orientation = 0) {
	return {.type = "cube", .anchor = anchor, .orientation = orientation};
}

std::vector<Cell> FilledCells(const flecs::entity structure) {
	std::vector<Cell> cells;
	for (const auto& [cell, part] : structure.get<CellMap>().parts) {
		cells.push_back(cell);
		EXPECT_EQ(structure.world().entity(part).parent(), structure);
	}
	return cells;
}

TEST(BuildStructure, keeps_unchanged_parts_and_rebuilds_only_what_changed) {
	netcode::Server server(TRILLEK_ASSET_DIR);
	const flecs::entity structure = StartStructure(
		server.World(),
		{.origin = {0.0F, 5.0F, 0.0F}},
		{.parts = {Root(), Cube({1, 0, 0}), Cube({2, 0, 0})}},
		{}
	);
	ASSERT_TRUE(structure);
	const flecs::entity root = FindPart(structure, {0, 0, 0});
	const flecs::entity turned = FindPart(structure, {1, 0, 0});
	const flecs::entity removed = FindPart(structure, {2, 0, 0});
	ASSERT_TRUE(root && turned && removed);

	structure.set<PartList>({.parts = {Root(), Cube({1, 0, 0}, 4), Cube({0, 1, 0})}});

	EXPECT_EQ(FindPart(structure, {0, 0, 0}), root) << "an unchanged Part keeps its child";
	EXPECT_TRUE(FindPart(structure, {1, 0, 0}));
	EXPECT_NE(FindPart(structure, {1, 0, 0}), turned) << "a Part turned is built again";
	EXPECT_FALSE(turned.is_alive());
	EXPECT_FALSE(removed.is_alive());
	EXPECT_FALSE(FindPart(structure, {2, 0, 0}));
	EXPECT_TRUE(FindPart(structure, {0, 1, 0}));
	EXPECT_EQ(FilledCells(structure), (std::vector<Cell>{{0, 0, 0}, {0, 1, 0}, {1, 0, 0}}));
}

} // namespace
} // namespace trillek::building
