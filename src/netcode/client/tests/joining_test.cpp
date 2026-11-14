// Joining through the wire, on the Netcode Harness: the handshake, the Avatar the Server spawns and the Client builds,
// level entities bound by path, and the Full Sync that follows a Welcome.

#include <chrono>
#include <format>
#include <set>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "avatar/avatar_module.hpp"
#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode_harness.hpp"

namespace trillek::netcode {
namespace {

using engine::spatial::Transform;
using movement::ViewAngles;

// The hangar's two Spawn Points, as hangar.level.json places them, both facing yaw -1.5708.
constexpr glm::vec3 kFirstSpawnPoint{-8.0F, 0.0F, -3.0F};
constexpr glm::vec3 kSecondSpawnPoint{-8.0F, 0.0F, -1.0F};
constexpr float kSpawnYaw = -1.5708F;

class Joining : public NetcodeHarness {
protected:
	// The entity a world knows by `id` under the name both worlds give a spawned Avatar.
	static flecs::entity AvatarNamed(const flecs::world& world, const NetworkId id) {
		return world.lookup(std::format("avatar_{}", id.value).c_str());
	}

	static int CountAvatars(const flecs::world& world) {
		int count = 0;
		world.query_builder().with<avatar::Avatar>().with<NetworkId>().build().each([&](flecs::entity) { ++count; });
		return count;
	}

	// Standing at `place`: on the spot across the floor, and resting on it rather than exactly at its height.
	static void ExpectStandsAt(const flecs::entity avatar, const glm::vec3 place) {
		ASSERT_TRUE(avatar);
		const auto& position = avatar.get<Transform>().position;
		EXPECT_NEAR(position.x, place.x, 0.01F);
		EXPECT_NEAR(position.z, place.z, 0.01F);
		EXPECT_NEAR(position.y, place.y, 0.2F);
	}
};

TEST_F(Joining, a_client_with_no_username_is_welcomed_as_player_1_with_its_own_avatar_at_a_spawn_point) {
	HarnessClient& client = AddClient();

	StepUntilAnswered(client);

	ASSERT_EQ(client.Connection().State(), JoinState::Joined);
	const auto& welcome = client.World().get<Welcome>();
	EXPECT_EQ(welcome.username, "Player 1");
	EXPECT_NE(welcome.avatar.value, 0U);

	const flecs::entity own = client.Connection().OwnAvatar();
	ASSERT_TRUE(own);
	EXPECT_TRUE(own.has<avatar::Avatar>());
	EXPECT_EQ(own.get<NetworkId>(), welcome.avatar);
	ExpectStandsAt(own, kFirstSpawnPoint);
	EXPECT_NEAR(own.get<ViewAngles>().yaw, kSpawnYaw, 1e-4F);

	const flecs::entity served = AvatarNamed(TheServer().World(), welcome.avatar);
	ASSERT_TRUE(served);
	EXPECT_TRUE(served.has<avatar::Avatar>());
	EXPECT_EQ(served.get<NetworkId>(), welcome.avatar);
	ExpectStandsAt(served, kFirstSpawnPoint);
}

TEST_F(Joining, only_the_clients_own_avatar_gets_the_camera_and_input) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);

	const flecs::entity own = client.Connection().OwnAvatar();
	ASSERT_TRUE(own);
	const flecs::entity camera = own.lookup("camera");
	ASSERT_TRUE(camera);
	EXPECT_TRUE(camera.has<engine::render::Camera>());

	// The Server's copy is nobody's own: it has no camera, and no world but a Client's knows the tag.
	const flecs::entity served = AvatarNamed(TheServer().World(), client.World().get<Welcome>().avatar);
	ASSERT_TRUE(served);
	EXPECT_FALSE(served.lookup("camera"));
}

TEST_F(Joining, level_entities_bind_by_their_level_path) {
	HarnessClient& client = AddClient();

	StepUntilAnswered(client);

	std::set<std::uint32_t> ids;
	for (const std::string path : {"floor", "vidstand_a::computer", "vidstand_a::keyboard", "vidstand_b::screen"}) {
		const std::string full = "HangarSceneRoot::" + path;
		const flecs::entity served = TheServer().World().lookup(full.c_str());
		const flecs::entity local = client.World().lookup(full.c_str());
		ASSERT_TRUE(served && local) << path;
		ASSERT_TRUE(served.has<NetworkId>()) << path;
		ASSERT_TRUE(local.has<NetworkId>()) << path;
		EXPECT_NE(served.get<NetworkId>().value, 0U) << path;
		EXPECT_EQ(local.get<NetworkId>(), served.get<NetworkId>()) << path;
		EXPECT_EQ(FindReplicated(client.World(), served.get<NetworkId>()), local) << path;
		ids.insert(served.get<NetworkId>().value);
	}
	EXPECT_EQ(ids.size(), 4U) << "each level entity has its own Network Id";
}

TEST_F(Joining, a_protocol_version_mismatch_is_rejected_with_a_reason_and_no_avatar) {
	HarnessClient& client = AddClient({.join = {.protocolVersion = kProtocolVersion + 1}});

	StepUntilAnswered(client);

	EXPECT_EQ(client.Connection().State(), JoinState::Rejected);
	EXPECT_NE(client.Connection().Reason().find("protocol version mismatch"), std::string::npos)
		<< client.Connection().Reason();
	EXPECT_FALSE(client.Connection().OwnAvatar());
	EXPECT_FALSE(client.World().has<Welcome>());
	EXPECT_EQ(CountAvatars(TheServer().World()), 0);
}

TEST_F(Joining, two_clients_get_different_spawn_points_and_each_others_avatars) {
	HarnessClient& first = AddClient();
	StepUntilAnswered(first);
	HarnessClient& second = AddClient();
	StepUntilAnswered(second);

	ASSERT_EQ(second.Connection().State(), JoinState::Joined);
	const NetworkId firstId = first.World().get<Welcome>().avatar;
	const NetworkId secondId = second.World().get<Welcome>().avatar;
	EXPECT_NE(firstId, secondId);
	EXPECT_EQ(first.World().get<Welcome>().username, "Player 1");
	EXPECT_EQ(second.World().get<Welcome>().username, "Player 2");

	ExpectStandsAt(first.Connection().OwnAvatar(), kFirstSpawnPoint);
	ExpectStandsAt(second.Connection().OwnAvatar(), kSecondSpawnPoint);

	// Each world holds both Avatars, and each Client's copy of the other's stands where the Server put it.
	EXPECT_EQ(CountAvatars(TheServer().World()), 2);
	EXPECT_EQ(CountAvatars(first.World()), 2);
	EXPECT_EQ(CountAvatars(second.World()), 2);
	const flecs::entity secondSeenByFirst = AvatarNamed(first.World(), secondId);
	const flecs::entity firstSeenBySecond = AvatarNamed(second.World(), firstId);
	ExpectStandsAt(secondSeenByFirst, kSecondSpawnPoint);
	ExpectStandsAt(firstSeenBySecond, kFirstSpawnPoint);
	EXPECT_FALSE(secondSeenByFirst.has<movement::OwnAvatar>());
	EXPECT_FALSE(secondSeenByFirst.lookup("camera"));
}

TEST_F(Joining, another_players_avatar_follows_the_servers_state) {
	HarnessClient& first = AddClient();
	StepUntilAnswered(first);
	HarnessClient& second = AddClient();
	StepUntilAnswered(second);
	const NetworkId secondId = second.World().get<Welcome>().avatar;

	// Where it stands is the Server's to say; where it looks comes from its Player's Input Commands.
	const glm::vec3 moved{-6.0F, 0.0F, 2.0F};
	const flecs::entity served = AvatarNamed(TheServer().World(), secondId);
	ASSERT_TRUE(served);
	served.set<Transform>({.position = moved});
	second.Connection().OwnAvatar().set<ViewAngles>({.yaw = 0.5F, .pitch = -0.25F});
	Step(10);

	const flecs::entity seen = AvatarNamed(first.World(), secondId);
	ExpectStandsAt(seen, moved);
	EXPECT_NEAR(seen.get<ViewAngles>().yaw, 0.5F, 1e-4F);
	EXPECT_NEAR(seen.get<ViewAngles>().pitch, -0.25F, 1e-4F);
}

TEST_F(Joining, a_full_sync_is_split_so_no_message_exceeds_the_transports_largest_unreliable_message) {
	// Room for one Avatar's state but not two, so two Players force a split.
	constexpr std::size_t kLargest = 500;
	HarnessClient& first = AddClient({.largestUnreliableMessage = kLargest});
	StepUntilAnswered(first);
	HarnessClient& second = AddClient({.largestUnreliableMessage = kLargest});
	StepUntilAnswered(second);
	const std::size_t oneAvatar = first.LargestUnreliableReceived();
	Step(10);

	EXPECT_GT(first.LargestUnreliableReceived(), 0U);
	EXPECT_LE(first.LargestUnreliableReceived(), kLargest);
	EXPECT_LE(second.LargestUnreliableReceived(), kLargest);
	EXPECT_GT(oneAvatar * 2, kLargest) << "two Avatars fit one message, so this test no longer forces a split";

	// Both halves of the split arrived: each Client has state for the other's Avatar as well as its own.
	ExpectStandsAt(AvatarNamed(first.World(), second.World().get<Welcome>().avatar), kSecondSpawnPoint);
	ExpectStandsAt(AvatarNamed(second.World(), first.World().get<Welcome>().avatar), kFirstSpawnPoint);
}

TEST_F(Joining, a_client_joins_over_a_laggy_lossy_network) {
	using std::chrono_literals::operator""ms;
	HarnessClient& client = AddClient({.conditioner = {.lag = 100ms, .jitter = 20ms, .lossPercent = 10.0F}});

	StepUntilAnswered(client);
	Step(30);

	ASSERT_EQ(client.Connection().State(), JoinState::Joined);
	ExpectStandsAt(client.Connection().OwnAvatar(), kFirstSpawnPoint);
}

} // namespace
} // namespace trillek::netcode
