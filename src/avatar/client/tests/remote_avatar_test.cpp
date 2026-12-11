// Remote Avatars on the Netcode Harness: each Client sees the other Players' Avatars as `botplay` bodies with no
// physics of their own, following the Server and tilting where their Player looks, and its own body hidden.

#include <format>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "avatar/avatar_module.hpp"
#include "avatar/client/avatar_body.hpp"
#include "engine/engine.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/tests/netcode_harness.hpp"

namespace trillek::avatar {
namespace {

using engine::spatial::Transform;
using netcode::HarnessClient;
using netcode::NetworkId;

// Within a centimeter.
constexpr float kSamePlace = 0.01F;

class RemoteAvatars : public netcode::NetcodeHarness {
protected:
	static NetworkId OwnId(HarnessClient& client) { return client.World().get<netcode::Welcome>().avatar; }

	static flecs::entity AvatarIn(const flecs::world& world, const NetworkId id) {
		return world.lookup(std::format("avatar_{}", id.value).c_str());
	}

	// `viewer`'s copy of `player`'s Avatar.
	static flecs::entity CopyOf(HarnessClient& viewer, HarnessClient& player) {
		return AvatarIn(viewer.World(), OwnId(player));
	}

	HarnessClient& Join(const std::string& username) {
		HarnessClient& client = AddClient({.join = {.username = username}});
		StepUntilAnswered(client);
		return client;
	}

	static void Hold(HarnessClient& client, const std::string& keys) {
		client.World().set<engine::input::KeyOverride>({keys});
	}
};

TEST_F(RemoteAvatars, the_own_body_is_there_but_hidden) {
	HarnessClient& alice = Join("alice");
	Step(10);

	const flecs::entity body = FindAvatarBody(alice.Connection().OwnAvatar());
	ASSERT_TRUE(body) << "hidden, not removed";
	EXPECT_TRUE(body.has(flecs::Disabled));
}

TEST_F(RemoteAvatars, another_players_avatar_is_a_botplay_body_centered_on_its_eye) {
	HarnessClient& alice = Join("alice");
	HarnessClient& bob = Join("bob");
	Step(30);

	const flecs::entity copy = CopyOf(bob, alice);
	ASSERT_TRUE(copy);
	const flecs::entity body = FindAvatarBody(copy);
	ASSERT_TRUE(body);
	EXPECT_FALSE(body.has(flecs::Disabled));
	EXPECT_TRUE(engine::assets::PathOf<engine::render::UseMesh>(body).ends_with("models/botplay.glb"));
	const auto& fit = body.get<Transform>();
	EXPECT_EQ(fit.position, glm::vec3(0.0F, 1.65F, 0.0F)) << "centered on the eye";
	EXPECT_EQ(fit.scale, glm::vec3(1.1F)) << "as wide as the capsule";
}

TEST_F(RemoteAvatars, only_avatars_draw_a_body) {
	HarnessClient& alice = Join("alice");
	HarnessClient& bob = Join("bob");
	Step(30);

	// The prefab's own body is a prefab too, so nothing draws a body where no Avatar is.
	int drawn = 0;
	bob.World()
		.query_builder()
		.with<AvatarBody>()
		.with<engine::render::UseMesh>(flecs::Wildcard)
		.build()
		.each([&drawn](const flecs::entity body) {
			EXPECT_TRUE(body.parent().has<Avatar>());
			EXPECT_FALSE(body.parent().has(flecs::Prefab));
			++drawn;
		});
	EXPECT_EQ(drawn, 1) << "alice's, and bob's own is disabled";
	EXPECT_TRUE(CopyOf(alice, bob));
}

TEST_F(RemoteAvatars, the_servers_avatar_has_no_body) {
	HarnessClient& alice = Join("alice");
	Step(10);

	const flecs::entity served = AvatarIn(TheServer().World(), OwnId(alice));
	ASSERT_TRUE(served);
	int children = 0;
	served.children([&children](flecs::entity) { ++children; });
	EXPECT_EQ(children, 0);
}

TEST_F(RemoteAvatars, a_remote_avatar_has_no_character_and_follows_the_server) {
	HarnessClient& alice = Join("alice");
	HarnessClient& bob = Join("bob");
	Step(30);
	const flecs::entity copy = CopyOf(bob, alice);
	ASSERT_TRUE(copy);
	EXPECT_FALSE(copy.has<engine::physics::CharacterBody>());
	EXPECT_FALSE(copy.has<movement::MoveIntent>());

	const glm::vec3 start = copy.get<Transform>().position;
	Hold(alice, "W");
	Step(40);
	Hold(alice, "");
	// Long enough for the Server's last state to reach bob and his Playback Clock to catch up with it.
	Step(40);

	const glm::vec3 served = AvatarIn(TheServer().World(), OwnId(alice)).get<Transform>().position;
	const glm::vec3 shown = copy.get<Transform>().position;
	EXPECT_GT(glm::distance(shown, start), 2.0F) << "bob saw alice walk";
	EXPECT_NEAR(shown.x, served.x, kSamePlace);
	EXPECT_NEAR(shown.y, served.y, kSamePlace);
	EXPECT_NEAR(shown.z, served.z, kSamePlace);
}

TEST_F(RemoteAvatars, a_remote_body_tilts_where_its_player_looks) {
	HarnessClient& alice = Join("alice");
	HarnessClient& bob = Join("bob");
	Step(30);

	constexpr float lookingUp = 0.6F;
	alice.Connection().OwnAvatar().get_mut<movement::ViewAngles>().pitch = lookingUp;
	Step(40);

	const flecs::entity copy = CopyOf(bob, alice);
	EXPECT_NEAR(copy.get<movement::ViewAngles>().pitch, lookingUp, 1e-4F);
	EXPECT_NEAR(FindAvatarBody(copy).get<Transform>().rotation.x, lookingUp, 1e-4F);
	EXPECT_EQ(copy.get<Transform>().rotation.x, 0.0F) << "the Avatar itself stays upright";
}

} // namespace
} // namespace trillek::avatar
