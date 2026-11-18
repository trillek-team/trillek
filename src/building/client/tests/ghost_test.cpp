// Ghosts over the wire, on the Netcode Harness: a SetGhost one Client sends puts a Ghost on the Server's copy of its
// Avatar and so on every other Client's, and clears it again.

#include <chrono>
#include <format>

#include <flecs.h>
#include <gtest/gtest.h>

#include "building/ghost.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/server_connection.hpp"
#include "netcode/client/tests/netcode_harness.hpp"

namespace trillek::building {
namespace {

using netcode::HarnessClient;
using std::chrono_literals::operator""ms;

class GhostTest : public netcode::NetcodeHarness {
protected:
	// `client`'s own Avatar as `viewer` holds it.
	static flecs::entity AvatarSeenBy(const flecs::world& viewer, HarnessClient& client) {
		return viewer.lookup(std::format("avatar_{}", client.World().get<netcode::Welcome>().avatar.value).c_str());
	}

	static void Send(HarnessClient& client, const SetGhost& command) {
		const flecs::world& world = client.World();
		netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	}
};

TEST_F(GhostTest, one_clients_ghost_shows_on_the_other_and_clears) {
	HarnessClient& alice = AddClient({.join = {.username = "alice"}, .conditioner = {.lag = 50ms}});
	HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = {.lag = 50ms}});
	StepUntilAnswered(alice);
	StepUntilAnswered(bob);
	Step(30);
	const flecs::entity seen = AvatarSeenBy(bob.World(), alice);
	ASSERT_TRUE(seen);
	EXPECT_FALSE(seen.has<Ghost>());

	const SetGhost part{
		.shown = true,
		.ghost = {
			.kind = GhostKind::Part,
			.part = {.structure = {7}, .anchor = {1, 2, 3}, .face = Face::Right, .type = "wedge", .orientation = 5, .connectionPoint = 1},
		},
	};
	Send(alice, part);
	Step(60);
	ASSERT_TRUE(seen.has<Ghost>());
	const Ghost& got = seen.get<Ghost>();
	EXPECT_EQ(got.kind, GhostKind::Part);
	EXPECT_EQ(got.part.structure.value, 7U);
	EXPECT_EQ(got.part.anchor, (Cell{1, 2, 3}));
	EXPECT_EQ(got.part.face, Face::Right);
	EXPECT_EQ(got.part.type, "wedge");
	EXPECT_EQ(got.part.orientation, 5U);
	EXPECT_EQ(got.part.connectionPoint, 1U);

	const SetGhost root{.shown = true, .ghost = {.kind = GhostKind::Root, .root = {.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.5F}}};
	Send(alice, root);
	Step(60);
	ASSERT_TRUE(seen.has<Ghost>());
	EXPECT_EQ(seen.get<Ghost>().kind, GhostKind::Root);
	EXPECT_EQ(seen.get<Ghost>().root.yaw, 0.5F);

	Send(alice, {.shown = false});
	Step(60);
	EXPECT_FALSE(seen.has<Ghost>());
}

TEST_F(GhostTest, a_ghost_of_a_part_type_with_no_prefab_is_not_kept) {
	HarnessClient& alice = AddClient({.join = {.username = "alice"}});
	StepUntilAnswered(alice);
	Step(30);
	Send(alice, {.shown = true, .ghost = {.kind = GhostKind::Part, .part = {.type = "nonesuch"}}});
	Step(30);
	EXPECT_FALSE(AvatarSeenBy(TheServer().World(), alice).has<Ghost>());
}

} // namespace
} // namespace trillek::building
