#include "building/client/tests/structures_match.hpp"

#include <algorithm>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "building/part.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "engine/engine.hpp"
#include "engine/physics/jolt/jolt_backend.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::building {

namespace {

using engine::spatial::WorldTransform;

std::vector<flecs::entity> Structures(const flecs::world& world) {
	std::vector<flecs::entity> structures;
	world.each(world.id<Structure>(), [&](const flecs::entity structure) {
		if (!structure.has(flecs::Prefab)) {
			structures.push_back(structure);
		}
	});
	return structures;
}

std::vector<std::tuple<std::string, Cell, std::uint32_t>> SortedParts(const flecs::entity structure) {
	std::vector<std::tuple<std::string, Cell, std::uint32_t>> parts;
	for (const auto& [type, anchor, orientation] : structure.get<PartList>().parts) {
		parts.emplace_back(type, anchor, orientation);
	}
	std::ranges::sort(parts);
	return parts;
}

// Each Wire as its ends and its Slot (-1 for none), so a Slot that differs shows.
std::vector<std::tuple<Cell, Cell, int>> SortedWires(const flecs::entity structure) {
	std::vector<std::tuple<Cell, Cell, int>> wires;
	if (const auto* list = structure.try_get<WireList>()) {
		for (const WireEntry& wire : list->wires) {
			wires.emplace_back(wire.a, wire.b, wire.slot ? *wire.slot : -1);
		}
	}
	std::ranges::sort(wires);
	return wires;
}

std::vector<Cell> FilledCells(const flecs::entity structure) {
	std::vector<Cell> cells;
	if (const auto* map = structure.try_get<CellMap>()) {
		for (const auto& [cell, part] : map->parts) {
			cells.push_back(cell);
		}
	}
	return cells;
}

void ExpectPartMatches(const flecs::entity onServer, const flecs::entity onClient, const std::string& where) {
	ASSERT_TRUE(onClient) << where << ": the Client built no such Part";
	EXPECT_STREQ(onClient.target(flecs::IsA).name().c_str(), onServer.target(flecs::IsA).name().c_str()) << where;
	const glm::vec3 served = onServer.get<WorldTransform>().position;
	const glm::vec3 built = onClient.get<WorldTransform>().position;
	EXPECT_LT(glm::length(built - served), 1e-4F) << where << ": the Part isn't where the Server has it";
	const glm::mat3 servedTurn(onServer.get<WorldTransform>().matrix);
	const glm::mat3 builtTurn(onClient.get<WorldTransform>().matrix);
	for (int column = 0; column < 3; ++column) {
		EXPECT_LT(glm::length(builtTurn[column] - servedTurn[column]), 1e-4F)
			<< where << ": the Part isn't turned as the Server has it";
	}
	const auto& physics = onClient.world().get<engine::physics::JoltBackend>();
	EXPECT_TRUE(physics.HasBody(onClient.id())) << where << ": the Client built no body for the Part";
}

} // namespace

int CountStructures(const flecs::world& world) { return static_cast<int>(Structures(world).size()); }

void ExpectStructuresMatch(const flecs::world& server, const flecs::world& client) {
	const auto served = Structures(server);
	EXPECT_EQ(CountStructures(client), static_cast<int>(served.size())) << "the Client holds another number of Structures";
	for (const flecs::entity onServer : served) {
		const std::string where = onServer.name().c_str();
		const flecs::entity onClient = netcode::FindReplicated(client, onServer.get<netcode::NetworkId>());
		ASSERT_TRUE(onClient && onClient.has<Structure>()) << where << " never reached the Client";
		ASSERT_TRUE(onClient.has<StructurePose>() && onClient.has<PartList>()) << where;

		const auto& pose = onServer.get<StructurePose>();
		EXPECT_EQ(onClient.get<StructurePose>().origin, pose.origin) << where;
		EXPECT_EQ(onClient.get<StructurePose>().yaw, pose.yaw) << where;
		EXPECT_EQ(SortedParts(onClient), SortedParts(onServer)) << where;
		EXPECT_EQ(SortedWires(onClient), SortedWires(onServer)) << where << ": the Wire lists differ";
		EXPECT_EQ(FilledCells(onClient), FilledCells(onServer)) << where;

		int partsServed = 0;
		onServer.children([&](const flecs::entity part) {
			if (!part.has<PartType>()) {
				return;
			}
			++partsServed;
			const std::string name = part.name().c_str();
			ExpectPartMatches(part, onClient.lookup(name.c_str()), where + "/" + name);
		});
		int partsBuilt = 0;
		onClient.children([&](const flecs::entity part) { partsBuilt += part.has<PartType>() ? 1 : 0; });
		EXPECT_EQ(partsBuilt, partsServed) << where << ": the Client built other Parts";
	}
}

} // namespace trillek::building
