// Removing Parts over the wire, on the Netcode Harness: RemovePart Commands the Server accepts shrink a Structure every
// Client builds alike, a refused one changes nothing anywhere, and removing the Root Part as the last Part ends the
// Structure everywhere.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "building/client/build_mode_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/tests/structures_match.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/server_connection.hpp"
#include "netcode/client/tests/netcode_harness.hpp"

namespace trillek::building {
namespace {

using netcode::ConditionerSettings;
using netcode::HarnessClient;
using std::chrono_literals::operator""ms;

const ConditionerSettings kBadNetwork{.lag = 50ms, .jitter = 20ms, .lossPercent = 10.0F};

// Beside alice's Spawn Point, (-8, 0, -3), within reach of her and of bob's, (-8, 0, -1). Its grid runs along the
// world's axes, so Cell (x, y, z) is centered at (-6.5 + x, 0.5 + y, -3 + z).
constexpr PlaceRoot kRoot{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};

// A cube's Connection Points, in its file's order: bottom, which attaches it to a Top face, and left, to a Right face.
constexpr std::uint32_t kCubeBottom = 1;
constexpr std::uint32_t kCubeLeft = 2;

using Anchors = std::vector<Cell>;

class RemovePartTest : public netcode::NetcodeHarness {
protected:
	static flecs::entity StructureAt(const flecs::world& world, const glm::vec3 origin) {
		flecs::entity found;
		world.each(world.id<Structure>(), [&](const flecs::entity structure) {
			const auto* pose = structure.try_get<StructurePose>();
			if (pose != nullptr && glm::length(pose->origin - origin) < 1e-4F && !structure.has(flecs::Prefab)) {
				found = structure;
			}
		});
		return found;
	}

	static Anchors AnchorsOf(const flecs::entity structure) {
		Anchors anchors;
		for (const PartEntry& entry : structure.get<PartList>().parts) {
			anchors.push_back(entry.anchor);
		}
		std::ranges::sort(anchors);
		return anchors;
	}

	// A cube, in orientation 0, on the Top or Right face of the Part at `anchor` of the Structure at `origin`.
	static PlacePart CubeOn(HarnessClient& client, const glm::vec3 origin, const Cell anchor, const Face face) {
		const flecs::entity structure = StructureAt(client.World(), origin);
		EXPECT_TRUE(structure) << "the Client holds no Structure at that origin";
		return {
			.structure = structure ? structure.get<netcode::NetworkId>() : netcode::NetworkId{},
			.anchor = anchor,
			.face = face,
			.type = "cube",
			.orientation = 0,
			.connectionPoint = face == Face::Top ? kCubeBottom : kCubeLeft,
		};
	}

	static RemovePart Remove(HarnessClient& client, const glm::vec3 origin, const Cell anchor) {
		const flecs::entity structure = StructureAt(client.World(), origin);
		EXPECT_TRUE(structure) << "the Client holds no Structure at that origin";
		return {.structure = structure ? structure.get<netcode::NetworkId>() : netcode::NetworkId{}, .anchor = anchor};
	}

	static void SendUnchecked(HarnessClient& client, const RemovePart& command) {
		const flecs::world& world = client.World();
		netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	}

	// alice and bob in, with kRoot placed by alice and arrived everywhere.
	std::tuple<HarnessClient&, HarnessClient&> JoinBesideARoot(const ConditionerSettings& conditioner = {}) {
		HarnessClient& alice = AddClient({.join = {.username = "alice"}, .conditioner = conditioner});
		HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = conditioner});
		StepUntilAnswered(alice);
		StepUntilAnswered(bob);
		Step(30);
		EXPECT_TRUE(SendPlaceRoot(alice.Connection().OwnAvatar(), kRoot));
		Step(60);
		return {alice, bob};
	}

	void ExpectEveryWorldMatches(HarnessClient& alice, HarnessClient& bob) {
		ExpectStructuresMatch(TheServer().World(), alice.World());
		ExpectStructuresMatch(TheServer().World(), bob.World());
	}
};

TEST_F(RemovePartTest, two_clients_remove_parts_under_loss_and_every_world_matches) {
	auto [alice, bob] = JoinBesideARoot(kBadNetwork);
	const glm::vec3 origin = RootCellCenter(kRoot);
	const flecs::entity aliceOwn = alice.Connection().OwnAvatar();
	const flecs::entity bobOwn = bob.Connection().OwnAvatar();

	// A 2x2 ring in the X-Y plane on the Root Part: (0,0,0), (1,0,0), (0,1,0), (1,1,0).
	EXPECT_TRUE(SendPlacePart(aliceOwn, CubeOn(alice, origin, {}, Face::Right)));
	Step(40);
	EXPECT_TRUE(SendPlacePart(aliceOwn, CubeOn(alice, origin, {}, Face::Top)));
	Step(40);
	EXPECT_TRUE(SendPlacePart(bobOwn, CubeOn(bob, origin, {1, 0, 0}, Face::Top)));
	Step(80);
	ASSERT_EQ(AnchorsOf(StructureAt(TheServer().World(), origin)), (Anchors{{0, 0, 0}, {0, 1, 0}, {1, 0, 0}, {1, 1, 0}}));

	// A Part inside the loop goes, then a leaf, one from each Player.
	EXPECT_TRUE(SendRemovePart(aliceOwn, Remove(alice, origin, {1, 0, 0})));
	Step(80);
	EXPECT_TRUE(SendRemovePart(bobOwn, Remove(bob, origin, {1, 1, 0})));
	Step(120);

	const flecs::entity served = StructureAt(TheServer().World(), origin);
	ASSERT_TRUE(served);
	EXPECT_EQ(AnchorsOf(served), (Anchors{{0, 0, 0}, {0, 1, 0}}));
	ExpectEveryWorldMatches(alice, bob);
}

TEST_F(RemovePartTest, a_refused_remove_part_changes_nothing_anywhere) {
	auto [alice, bob] = JoinBesideARoot();
	const glm::vec3 origin = RootCellCenter(kRoot);
	const flecs::entity own = alice.Connection().OwnAvatar();
	// A tower of cubes on the Root Part, up to Cell (0, 12, 0), past alice's reach.
	for (std::int32_t y = 0; y < 12; ++y) {
		ASSERT_TRUE(SendPlacePart(own, CubeOn(alice, origin, {0, y, 0}, Face::Top))) << "cube " << y;
		Step(10);
	}
	Step(30);
	const flecs::entity served = StructureAt(TheServer().World(), origin);
	ASSERT_TRUE(served);
	const Anchors before = AnchorsOf(served);
	ASSERT_EQ(before.size(), 13U) << "the setup didn't build";

	RemovePart unknownStructure = Remove(alice, origin, {0, 1, 0});
	unknownStructure.structure = {9999};
	const std::vector<RemovePart> refused{
		unknownStructure,
		// No Part there.
		Remove(alice, origin, {3, 0, 0}),
		// Cutting off the Parts above it.
		Remove(alice, origin, {0, 1, 0}),
		// The Root Part, while others remain.
		Remove(alice, origin, {0, 0, 0}),
		// Out of reach: the top of the tower.
		Remove(alice, origin, {0, 12, 0}),
	};
	// The Client's pre-check refuses each, so a Player never sends them; sent anyway, the Server refuses them too.
	for (const RemovePart& command : refused) {
		EXPECT_FALSE(CheckRemovePart(own, command).has_value()) << PartName(command.anchor);
		SendUnchecked(alice, command);
	}
	Step(60);

	EXPECT_EQ(AnchorsOf(served), before);
	ExpectEveryWorldMatches(alice, bob);
}

TEST_F(RemovePartTest, removing_the_last_part_ends_the_structure_on_every_client_and_a_late_command_fails) {
	auto [alice, bob] = JoinBesideARoot(kBadNetwork);
	const glm::vec3 origin = RootCellCenter(kRoot);
	const flecs::entity own = alice.Connection().OwnAvatar();
	ASSERT_TRUE(SendPlacePart(own, CubeOn(alice, origin, {}, Face::Top)));
	Step(60);
	const RemovePart cube = Remove(alice, origin, {0, 1, 0});
	const netcode::NetworkId id = cube.structure;

	EXPECT_TRUE(SendRemovePart(own, cube));
	Step(60);
	// The Root Part goes only last, and then the Structure ends.
	EXPECT_TRUE(SendRemovePart(own, Remove(alice, origin, {})));
	Step(120);

	EXPECT_EQ(CountStructures(TheServer().World()), 0);
	EXPECT_EQ(CountStructures(alice.World()), 0);
	EXPECT_EQ(CountStructures(bob.World()), 0);

	// A Command naming the ended Structure fails validation on the Server.
	SendUnchecked(alice, {.structure = id, .anchor = {}});
	Step(30);
	EXPECT_EQ(CountStructures(TheServer().World()), 0);

	// A new Structure gets a Network Id of its own.
	ASSERT_TRUE(SendPlaceRoot(own, kRoot));
	Step(60);
	const flecs::entity again = StructureAt(TheServer().World(), origin);
	ASSERT_TRUE(again);
	EXPECT_NE(again.get<netcode::NetworkId>().value, id.value);
	ExpectEveryWorldMatches(alice, bob);
}

} // namespace
} // namespace trillek::building
