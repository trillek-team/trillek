#include "building/client/tests/place_terminal.hpp"

#include <algorithm>
#include <vector>

#include <gtest/gtest.h>

#include "building/client/build_mode_module.hpp"
#include "building/structure.hpp"
#include "netcode/client/server_connection.hpp"

namespace trillek::building {

netcode::NetworkId PlaceTerminal(
	netcode::HarnessClient& client,
	const PlaceRoot& root,
	const std::function<void(int)>& step
) {
	const flecs::entity avatar = client.Connection().OwnAvatar();
	const flecs::world known = client.World();
	std::vector<netcode::NetworkId> before;
	known.each(known.id<Structure>(), [&](const flecs::entity s) {
		if (!s.has(flecs::Prefab) && s.has<netcode::NetworkId>()) {
			before.push_back(s.get<netcode::NetworkId>());
		}
	});
	EXPECT_TRUE(SendPlaceRoot(avatar, root));
	step(60);

	flecs::entity structure;
	known.each(known.id<Structure>(), [&](const flecs::entity s) {
		if (s.has(flecs::Prefab) || !s.has<netcode::NetworkId>()) {
			return;
		}
		if (std::ranges::find(before, s.get<netcode::NetworkId>()) == before.end()) {
			structure = s;
		}
	});
	EXPECT_TRUE(structure) << "the Root Part started no Structure";
	if (!structure) {
		return {};
	}
	const netcode::NetworkId id = structure.get<netcode::NetworkId>();
	EXPECT_TRUE(SendPlacePart(
		avatar,
		{.structure = id, .anchor = {}, .face = Face::Top, .type = "vidstand", .orientation = 0, .connectionPoint = 0}
	));
	step(90);
	return id;
}

flecs::entity TerminalDevice(const flecs::world& world, const netcode::NetworkId structure, const char* kind) {
	const flecs::entity found = FindStructure(world, structure);
	const flecs::entity part = found ? FindPart(found, kTerminalAnchor) : flecs::entity{};
	return part ? part.lookup(kind) : flecs::entity{};
}

} // namespace trillek::building
