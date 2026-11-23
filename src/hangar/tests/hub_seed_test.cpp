// The shipped Seed, loaded as a Server with no save loads it, with the real Part types and level: a hub a Player can
// spawn in, walk into and change.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "aim/aim.hpp"
#include "building/clearance.hpp"
#include "building/connectivity.hpp"
#include "building/orientation.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "levels/level.hpp"
#include "netcode/server/server.hpp"

namespace trillek::hangar {
namespace {

using building::Cell;
using building::PartEntry;
using building::PartType;

class HubSeed : public testing::Test {
protected:
	// One Server for the suite: no test changes it.
	static void SetUpTestSuite() {
		server = std::make_unique<netcode::Server>(
			TRILLEK_ASSET_DIR,
			std::nullopt,
			std::nullopt,
			std::filesystem::path(TRILLEK_ASSET_DIR) / kSeedPath
		);
	}
	static void TearDownTestSuite() { server.reset(); }

	void SetUp() override {
		ASSERT_FALSE(server->LoadError()) << *server->LoadError();
		std::vector<flecs::entity> structures;
		server->World().query_builder().with<building::Structure>().with<building::PartList>().build().each(
			[&](const flecs::entity found) { structures.push_back(found); }
		);
		ASSERT_EQ(structures.size(), 1U) << "the Seed holds the hub alone";
		hub = structures.front();
		for (const PartEntry& entry : Parts()) {
			const PartType* type = TypeOf(entry.type);
			ASSERT_NE(type, nullptr) << entry.type << " has no Part prefab";
			building::ForEachCell(
				entry.anchor,
				building::OrientedFootprint(type->footprint, entry.orientation),
				[&](const Cell& cell) { cells[cell].push_back(entry); }
			);
		}
	}

	static const std::vector<PartEntry>& Parts() { return hub.get<building::PartList>().parts; }

	static const PartType* TypeOf(const std::string_view type) {
		const flecs::entity prefab = building::FindPartPrefab(server->World(), type);
		return prefab ? &prefab.get<PartType>() : nullptr;
	}

	// Whether a floor block fills `cell`.
	[[nodiscard]] bool IsFloor(const Cell& cell) const {
		const auto found = cells.find(cell);
		return found != cells.end() && found->second.front().type.starts_with("hub_floor");
	}

	static inline std::unique_ptr<netcode::Server> server;
	static inline flecs::entity hub;
	// What fills each Cell.
	std::map<Cell, std::vector<PartEntry>> cells;
};

TEST_F(HubSeed, every_part_is_a_known_type_that_is_built) {
	for (const PartEntry& entry : Parts()) {
		EXPECT_TRUE(std::ranges::contains(building::kPartTypes, entry.type)) << entry.type;
		EXPECT_TRUE(building::FindPart(hub, entry.anchor)) << building::PartName(entry.anchor);
	}
}

TEST_F(HubSeed, no_two_parts_share_a_cell) {
	for (const auto& [cell, filling] : cells) {
		EXPECT_EQ(filling.size(), 1U) << building::PartName(cell);
	}
}

TEST_F(HubSeed, every_part_connects_to_the_root_part_in_the_lvl0_floor) {
	constexpr Cell kNowhere{1000, 1000, 1000};
	EXPECT_TRUE(building::StaysConnected(Parts(), kNowhere, &HubSeed::TypeOf));

	ASSERT_TRUE(cells.contains(building::kRootAnchor));
	EXPECT_EQ(cells.at(building::kRootAnchor).front().type, building::kRootPartType);
	for (const Cell& beside : {Cell{1, 0, 0}, Cell{-1, 0, 0}, Cell{0, 0, 1}, Cell{0, 0, -1}}) {
		EXPECT_TRUE(IsFloor(beside)) << building::PartName(beside);
	}
	EXPECT_FALSE(cells.contains(Cell{0, 1, 0})) << "the Root Part shows in the floor";
}

TEST_F(HubSeed, ramps_on_the_four_lvl0_rims_rise_from_the_room_to_the_deck) {
	// The ramps that rise each way, along x and z.
	std::map<std::pair<int, int>, int> rims;
	for (const PartEntry& entry : Parts()) {
		if (entry.type != "hub_ramp") {
			continue;
		}
		// A ramp rises toward its own +Z, over two Cells.
		const Cell rise = building::NearestCell(building::OrientationMatrix(entry.orientation) * glm::vec3{0.0F, 0.0F, 1.0F});
		const bool towardLow = rise.x + rise.z < 0;
		const Cell high = towardLow ? entry.anchor : entry.anchor + rise;
		const Cell low = towardLow ? entry.anchor + Cell{-rise.x, 0, -rise.z} : entry.anchor;
		EXPECT_TRUE(IsFloor(low + Cell{0, -1, 0})) << "the room's floor is under its low end";
		EXPECT_FALSE(cells.contains(low + Cell{-rise.x, 0, -rise.z})) << "a Player walks onto its low end";
		EXPECT_TRUE(IsFloor(low + Cell{-rise.x, -1, -rise.z})) << "from the room's floor";
		EXPECT_TRUE(IsFloor(high + rise)) << "its high end meets the deck";
		EXPECT_FALSE(cells.contains(high + rise + Cell{0, 1, 0})) << "which a Player steps off onto";
		++rims[{rise.x, rise.z}];
	}
	const std::map<std::pair<int, int>, int> expected{{{0, -1}, 6}, {{0, 1}, 6}, {{-1, 0}, 4}, {{1, 0}, 4}};
	EXPECT_EQ(rims, expected);
}

TEST_F(HubSeed, each_spawn_point_stands_clear_on_a_floor_facing_the_lvl0_room) {
	const flecs::world& world = server->World();
	const auto& pose = hub.get<building::StructurePose>();
	int points = 0;
	world.query_builder<const engine::spatial::Transform>().with<levels::SpawnPoint>().build().each(
		[&](const flecs::entity point, const engine::spatial::Transform& place) {
			++points;
			// An Avatar's body there: a 1.8 m capsule, 0.6 m across.
			const aim::Capsule body{
				.a = place.position + glm::vec3{0.0F, 0.3F, 0.0F},
				.b = place.position + glm::vec3{0.0F, 1.5F, 0.0F},
				.radius = 0.3F,
			};
			EXPECT_FALSE(building::OverlapsAnyPart(world, body)) << point.name();
			const glm::vec3 under = building::WorldToGrid(pose, place.position - glm::vec3{0.0F, 0.5F, 0.0F});
			EXPECT_TRUE(IsFloor(building::NearestCell(under))) << point.name();
			EXPECT_NEAR(under.y, std::round(under.y), 1e-3F) << point.name() << " stands on it";
			// Yaw 0 faces -Z, and the room's center is the grid's origin.
			const glm::vec3 facing{-std::sin(place.rotation.y), 0.0F, -std::cos(place.rotation.y)};
			EXPECT_GT(glm::dot(facing, glm::normalize(pose.origin - place.position) * glm::vec3{1.0F, 0.0F, 1.0F}), 0.8F);
		}
	);
	EXPECT_EQ(points, 2);
}

TEST_F(HubSeed, its_lowest_part_stands_on_the_ground) {
	const auto& pose = hub.get<building::StructurePose>();
	float lowest = std::numeric_limits<float>::max();
	for (const auto& [cell, filling] : cells) {
		lowest = std::min(lowest, building::GridToWorld(pose, building::CellCenter(cell)).y - 0.5F);
	}
	EXPECT_NEAR(lowest, 0.0F, 1e-4F);
	EXPECT_EQ(pose.yaw, 0.0F);
}

} // namespace
} // namespace trillek::hangar
