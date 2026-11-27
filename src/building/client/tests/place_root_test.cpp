// Placing a Root Part over the wire, on the Netcode Harness: a PlaceRoot the Server accepts starts a Structure that
// every Client builds alike, a refused one changes nothing anywhere, and a Client that joins later receives every
// Structure.

#include <chrono>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "aim/client/aim_client_module.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/tests/structures_match.hpp"
#include "building/part.hpp"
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

// Commands and Stream messages held back for several Frames, and Snapshot messages lost.
const ConditionerSettings kBadNetwork{.lag = 50ms, .jitter = 20ms, .lossPercent = 10.0F};

// Beside the hangar's Spawn Points, (-8, 0, -3) and (-8, 0, -1), where alice and bob appear: within reach of each,
// clear of every Avatar and of each other.
constexpr PlaceRoot kBesideAlice{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};
constexpr PlaceRoot kBehindAlice{.position = {-8.0F, 0.0F, -4.5F}, .yaw = 0.5235988F};
constexpr PlaceRoot kBesideBob{.position = {-6.5F, 0.0F, -1.0F}, .yaw = -0.2617994F};

class PlaceRootTest : public netcode::NetcodeHarness {
protected:
	// Where every Root Part in `world` sits.
	static std::vector<glm::vec3> RootPositions(const flecs::world& world) {
		std::vector<glm::vec3> positions;
		world.each(world.id<Structure>(), [&](const flecs::entity structure) {
			if (structure.has(flecs::Prefab)) {
				return;
			}
			if (const flecs::entity root = FindPart(structure, {})) {
				positions.push_back(root.get<engine::spatial::WorldTransform>().position);
			}
		});
		return positions;
	}

	static bool Holds(const std::vector<glm::vec3>& positions, const glm::vec3 wanted) {
		for (const glm::vec3 position : positions) {
			if (glm::length(position - wanted) < 1e-4F) {
				return true;
			}
		}
		return false;
	}

	static void SendUnchecked(HarnessClient& client, const PlaceRoot& command) {
		const flecs::world& world = client.World();
		netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	}
};

TEST_F(PlaceRootTest, two_clients_place_root_parts_under_loss_and_every_world_matches) {
	HarnessClient& alice = AddClient({.join = {.username = "alice"}, .conditioner = kBadNetwork});
	HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = kBadNetwork});
	StepUntilAnswered(alice);
	StepUntilAnswered(bob);
	Step(30);

	EXPECT_TRUE(SendPlaceRoot(alice.Connection().OwnAvatar(), kBesideAlice));
	EXPECT_TRUE(SendPlaceRoot(bob.Connection().OwnAvatar(), kBesideBob));
	Step(10);
	EXPECT_TRUE(SendPlaceRoot(alice.Connection().OwnAvatar(), kBehindAlice));
	Step(120);

	EXPECT_EQ(CountStructures(TheServer().World()), 3);
	// A Root Part's center is a half Cell above the ground it was placed on.
	const auto roots = RootPositions(TheServer().World());
	EXPECT_TRUE(Holds(roots, {-6.5F, 0.5F, -3.0F}));
	EXPECT_TRUE(Holds(roots, {-8.0F, 0.5F, -4.5F}));
	EXPECT_TRUE(Holds(roots, {-6.5F, 0.5F, -1.0F}));
	ExpectStructuresMatch(TheServer().World(), alice.World());
	ExpectStructuresMatch(TheServer().World(), bob.World());
}

TEST_F(PlaceRootTest, a_refused_place_root_changes_nothing_anywhere) {
	HarnessClient& alice = AddClient({.join = {.username = "alice"}});
	HarnessClient& bob = AddClient({.join = {.username = "bob"}});
	StepUntilAnswered(alice);
	StepUntilAnswered(bob);
	Step(30);
	const flecs::entity own = alice.Connection().OwnAvatar();
	constexpr PlaceRoot kOutOfReach{.position = {5.0F, 0.0F, 5.0F}, .yaw = 0.0F};
	constexpr PlaceRoot kOnAlice{.position = {-8.0F, 0.0F, -3.0F}, .yaw = 0.0F};
	constexpr PlaceRoot kOnBob{.position = {-7.6F, 0.0F, -1.2F}, .yaw = 0.0F};
	constexpr PlaceRoot kAboveReach{.position = {-6.5F, 12.0F, -3.0F}, .yaw = 0.0F};

	// The Client's pre-check refuses each, so a Player never sends them; sent anyway, the Server refuses them too.
	for (const PlaceRoot& command : {kOutOfReach, kOnAlice, kOnBob, kAboveReach}) {
		EXPECT_FALSE(CheckPlaceRoot(own, command).has_value());
		SendUnchecked(alice, command);
	}
	Step(60);

	EXPECT_EQ(CountStructures(TheServer().World()), 0);
	EXPECT_EQ(CountStructures(alice.World()), 0);
	EXPECT_EQ(CountStructures(bob.World()), 0);
}

TEST_F(PlaceRootTest, a_root_part_is_refused_where_it_would_overlap_another_structure) {
	HarnessClient& alice = AddClient({.join = {.username = "alice"}});
	StepUntilAnswered(alice);
	Step(30);
	ASSERT_TRUE(SendPlaceRoot(alice.Connection().OwnAvatar(), kBesideAlice));
	Step(10);

	PlaceRoot overlapping = kBesideAlice;
	overlapping.position.z += 0.5F;
	EXPECT_FALSE(CheckPlaceRoot(alice.Connection().OwnAvatar(), overlapping).has_value());
	SendUnchecked(alice, overlapping);
	// On top of it touches, which is no overlap.
	PlaceRoot stacked = kBesideAlice;
	stacked.position.y += 1.0F;
	EXPECT_TRUE(SendPlaceRoot(alice.Connection().OwnAvatar(), stacked));
	Step(10);

	EXPECT_EQ(CountStructures(TheServer().World()), 2);
	ExpectStructuresMatch(TheServer().World(), alice.World());
}

TEST_F(PlaceRootTest, a_root_part_aimed_at_another_structures_side_is_held_and_nudged_clear_of_it_then_placed) {
	HarnessClient& alice = AddClient({.join = {.username = "alice"}});
	StepUntilAnswered(alice);
	Step(30);
	const flecs::entity own = alice.Connection().OwnAvatar();
	ASSERT_TRUE(SendPlaceRoot(own, kBesideAlice));
	Step(10);
	const flecs::world& world = alice.World();
	flecs::entity structure;
	world.each(world.id<Structure>(), [&](const flecs::entity found) {
		if (!found.has(flecs::Prefab)) {
			structure = found;
		}
	});
	const flecs::entity part = structure ? FindPart(structure, {}) : flecs::entity{};
	ASSERT_TRUE(part);

	// Aimed at the middle of its left face, the Root Part would stand half inside it.
	SetBuildMode(world, true);
	world.get_mut<BuildMode>().heightOffset = 0.0F;
	world.set<aim::Aim>({.entity = part.id(), .point = {-7.0F, 0.5F, -3.0F}, .normal = {-1.0F, 0.0F, 0.0F}});
	const auto aimed = AimedRootPlacement(world, world.get<BuildMode>(), 0.0F);
	ASSERT_TRUE(aimed.has_value());
	EXPECT_FALSE(CheckPlaceRoot(own, *aimed).has_value());

	// Held and nudged up a meter, it clears the old Structure.
	ASSERT_TRUE(HoldPlacement(own));
	for (int i = 0; i < 4; ++i) {
		NudgeHold(own, Nudge::Up);
	}
	const auto held = RootPlacement(world, world.get<BuildMode>(), 0.0F);
	ASSERT_TRUE(held.has_value());
	EXPECT_TRUE(SendPlaceRoot(own, *held));
	Step(10);

	EXPECT_EQ(CountStructures(TheServer().World()), 2);
	ExpectStructuresMatch(TheServer().World(), alice.World());
}

TEST_F(PlaceRootTest, a_client_that_joins_later_receives_every_structure) {
	HarnessClient& alice = AddClient({.join = {.username = "alice"}});
	StepUntilAnswered(alice);
	Step(30);
	ASSERT_TRUE(SendPlaceRoot(alice.Connection().OwnAvatar(), kBesideAlice));
	ASSERT_TRUE(SendPlaceRoot(alice.Connection().OwnAvatar(), kBehindAlice));
	Step(10);

	HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = kBadNetwork});
	StepUntilAnswered(bob);
	Step(60);

	EXPECT_EQ(CountStructures(TheServer().World()), 2);
	ExpectStructuresMatch(TheServer().World(), bob.World());
}

} // namespace
} // namespace trillek::building
