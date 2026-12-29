// Commands and Snapshot Replication on the Netcode Harness: a Client's input reaches the Server only as Commands,
// the Server's Avatar walks in step with the Client's, Delta Updates converge under loss, and Pause stops both worlds.

#include <algorithm>
#include <chrono>
#include <format>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "engine/engine.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/own_avatar_state.hpp"
#include "netcode/server/replication.hpp"
#include "netcode_harness.hpp"

namespace trillek::netcode {
namespace {

using engine::spatial::Transform;
using movement::ViewAngles;
using std::chrono_literals::operator""ms;

// Within a centimeter: the same Commands through the same simulation.
constexpr float kSamePlace = 0.01F;

class Commands : public NetcodeHarness {
protected:
	static flecs::entity AvatarNamed(const flecs::world& world, const NetworkId id) {
		return world.lookup(std::format("avatar_{}", id.value).c_str());
	}

	static NetworkId OwnId(HarnessClient& client) { return client.World().get<Welcome>().avatar; }

	// The Server's copy of `client`'s own Avatar.
	flecs::entity Served(HarnessClient& client) { return AvatarNamed(TheServer().World(), OwnId(client)); }

	// Holds `keys` (KeyCode names, as KeyOverride takes them) on `client`, as a Player would.
	static void Hold(HarnessClient& client, const std::string& keys) {
		client.World().set<engine::input::KeyOverride>({keys});
	}

	static std::uint64_t TickOf(const flecs::world& world) {
		return world.get<engine::fixed_step::FixedStepState>().tick;
	}

	static void ExpectSamePlace(const flecs::entity actual, const flecs::entity expected) {
		ASSERT_TRUE(actual);
		ASSERT_TRUE(expected);
		const glm::vec3 a = actual.get<Transform>().position;
		const glm::vec3 e = expected.get<Transform>().position;
		EXPECT_NEAR(a.x, e.x, kSamePlace);
		EXPECT_NEAR(a.y, e.y, kSamePlace);
		EXPECT_NEAR(a.z, e.z, kSamePlace);
	}
};

TEST_F(Commands, with_no_loss_the_servers_avatar_ends_where_the_clients_does) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);
	const flecs::entity own = client.Connection().OwnAvatar();
	ASSERT_TRUE(own);
	const glm::vec3 start = own.get<Transform>().position;

	// Walk forward, turn, strafe, then stop and let both come to rest.
	Hold(client, "W");
	Step(40);
	own.set<ViewAngles>({.yaw = 0.7F, .pitch = 0.2F});
	Hold(client, "W D");
	Step(40);
	Hold(client, "");
	Step(30);

	const flecs::entity served = Served(client);
	EXPECT_GT(glm::length(own.get<Transform>().position - start), 5.0F) << "the Client's Avatar walked";
	ExpectSamePlace(served, own);
	EXPECT_NEAR(served.get<ViewAngles>().yaw, 0.7F, 1e-4F);
	EXPECT_NEAR(served.get<ViewAngles>().pitch, 0.2F, 1e-4F);
}

TEST_F(Commands, the_servers_avatar_only_moves_when_its_client_says_so) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);
	const glm::vec3 before = Served(client).get<Transform>().position;

	Step(30);

	const glm::vec3 after = Served(client).get<Transform>().position;
	EXPECT_NEAR(after.x, before.x, 1e-4F);
	EXPECT_NEAR(after.z, before.z, 1e-4F);
}

// The spawn comes reliably and the state behind it unreliably, so the Client can hold its Avatar before it knows
// where the Avatar faces. Its Input Commands wait for that, or they would turn the Server's Avatar to the prefab's.
TEST_F(Commands, the_servers_avatar_keeps_its_spawn_points_facing_when_the_first_state_is_lost) {
	HarnessClient& client = AddClient({.conditioner = {.lossPercent = 90.0F}});
	StepUntilAnswered(client);
	Step(120);
	ASSERT_TRUE(client.Connection().OwnAvatar().has<OwnAvatarStateTaken>()) << "no state got through";

	EXPECT_NEAR(Served(client).get<ViewAngles>().yaw, -1.5708F, 1e-4F);
	EXPECT_NEAR(client.Connection().OwnAvatar().get<ViewAngles>().yaw, -1.5708F, 1e-4F);
}

TEST_F(Commands, under_loss_and_jitter_a_clients_replicated_state_converges_to_the_servers) {
	const ConditionerSettings bad{.lag = 50ms, .jitter = 20ms, .lossPercent = 10.0F};
	HarnessClient& walker = AddClient({.conditioner = bad});
	StepUntilAnswered(walker);
	HarnessClient& watcher = AddClient({.conditioner = bad});
	StepUntilAnswered(watcher);

	Hold(walker, "W");
	Step(30);
	walker.Connection().OwnAvatar().set<ViewAngles>({.yaw = -0.4F, .pitch = 0.1F});
	Hold(walker, "W A");
	Step(30);
	Hold(walker, "");
	Step(60);

	// The watcher's copy of the walker is pure Replication: no Prediction stands in the way.
	const flecs::entity served = Served(walker);
	const flecs::entity seen = AvatarNamed(watcher.World(), OwnId(walker));
	ExpectSamePlace(seen, served);
	EXPECT_NEAR(seen.get<ViewAngles>().yaw, served.get<ViewAngles>().yaw, 1e-4F);
	EXPECT_NEAR(seen.get<ViewAngles>().pitch, served.get<ViewAngles>().pitch, 1e-4F);
	EXPECT_NE(served.get<ViewAngles>().yaw, -1.5708F) << "the walker turned, so this compares a changed value";
}

// A send split across messages shares one Tick, so a Client that acknowledged a Tick after only some parts would get
// later Delta Updates against state it never had. It acknowledges a send only once it is whole.
TEST_F(Commands, under_loss_sends_split_across_messages_still_converge) {
	// Room for one Avatar's state but not two, so every Full Sync and many Delta Updates split.
	const HarnessClientOptions options{
		.conditioner = {.lag = 30ms, .jitter = 20ms, .lossPercent = 20.0F},
		.largestUnreliableMessage = 520,
	};
	HarnessClient& walker = AddClient(options);
	StepUntilAnswered(walker);
	HarnessClient& watcher = AddClient(options);
	StepUntilAnswered(watcher);

	Hold(walker, "W");
	Hold(watcher, "S");
	Step(40);
	Hold(walker, "");
	Hold(watcher, "");
	Step(60);

	EXPECT_LE(walker.LargestUnreliableReceived(), 520U);
	EXPECT_LE(walker.LargestUnreliableSent(), 520U);
	ExpectSamePlace(AvatarNamed(watcher.World(), OwnId(walker)), Served(walker));
	ExpectSamePlace(AvatarNamed(walker.World(), OwnId(watcher)), Served(watcher));
}

// 200 ms of lag leaves more Input Commands unacknowledged than one message holds.
TEST_F(Commands, more_unacknowledged_input_than_one_message_holds_still_reaches_the_server) {
	HarnessClient& client = AddClient({.conditioner = {.lag = 200ms}});
	client.World().get_mut<CommandConfig>().redundancy = 60;
	StepUntilAnswered(client);
	Step(30);
	const flecs::entity own = client.Connection().OwnAvatar();
	ASSERT_TRUE(own);
	const glm::vec3 start = own.get<Transform>().position;

	Hold(client, "W");
	Step(40);
	Hold(client, "");
	Step(60);

	EXPECT_LE(client.LargestUnreliableSent(), kInMemoryLargestUnreliableMessage);
	EXPECT_GT(client.LargestUnreliableSent(), kInMemoryLargestUnreliableMessage * 3 / 4)
		<< "the input fits one message with room to spare, so this test no longer fills one";
	EXPECT_GT(glm::length(own.get<Transform>().position - start), 2.0F) << "the Client's Avatar walked";
	ExpectSamePlace(Served(client), own);
}

TEST_F(Commands, after_the_first_acknowledgement_snapshots_are_delta_updates) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);
	Step(10);

	const auto& snapshots = client.SnapshotsReceived();
	ASSERT_FALSE(snapshots.empty());
	EXPECT_TRUE(snapshots.front().fullSync) << "nothing acknowledged yet";
	EXPECT_FALSE(snapshots.back().fullSync);
}

TEST_F(Commands, an_acknowledgement_older_than_the_ring_triggers_a_full_sync) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);
	Step(10);
	const auto& config = TheServer().World().get<ReplicationConfig>();
	const std::uint64_t ringTicks = std::uint64_t{config.ringSize} * config.sendIntervalTicks;

	// The last acknowledgement that reaches the Server stays in its ring for ringSize more sends.
	client.BlockUnreliableSends(true);
	const std::size_t blockedFrom = client.SnapshotsReceived().size();
	Step(static_cast<int>(ringTicks) - 4);
	const auto& whileHeld = client.SnapshotsReceived();
	EXPECT_TRUE(std::none_of(whileHeld.begin() + static_cast<std::ptrdiff_t>(blockedFrom), whileHeld.end(), [](auto s) {
		return s.fullSync;
	})) << "Delta Updates while the acknowledged send is still in the ring";

	Step(10);
	EXPECT_TRUE(client.SnapshotsReceived().back().fullSync) << "a Full Sync once it has left";

	client.BlockUnreliableSends(false);
	Step(10);
	EXPECT_FALSE(client.SnapshotsReceived().back().fullSync) << "Delta Updates again once acknowledgements arrive";
}

TEST_F(Commands, pausing_offline_stops_the_servers_tick_and_resuming_restarts_it) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);
	Hold(client, "W");
	Step(10);

	client.World().add<engine::scene::Paused>();
	Step(5);
	const std::uint64_t serverPaused = TickOf(TheServer().World());
	const std::uint64_t clientPaused = TickOf(client.World());
	const glm::vec3 servedPaused = Served(client).get<Transform>().position;
	Step(30);

	EXPECT_EQ(TickOf(TheServer().World()), serverPaused);
	EXPECT_EQ(TickOf(client.World()), clientPaused);
	EXPECT_EQ(Served(client).get<Transform>().position, servedPaused) << "the Server's Avatar stands still";

	client.World().remove<engine::scene::Paused>();
	Step(10);
	EXPECT_GT(TickOf(TheServer().World()), serverPaused);
	EXPECT_GT(TickOf(client.World()), clientPaused);

	// Pausing lost no Input Command and repeated none: both Avatars still agree once at rest.
	Hold(client, "");
	Step(30);
	ExpectSamePlace(Served(client), client.Connection().OwnAvatar());
}

TEST_F(Commands, a_server_open_to_outside_connections_ignores_pause_so_nobody_stops_the_others) {
	// A port of its own, clear of the Games' 27800 and the transport contract suite's.
	ASSERT_TRUE(TheServer().Open(27840).has_value());
	HarnessClient& host = AddClient();
	StepUntilAnswered(host);
	HarnessClient& friendClient = AddClient();
	StepUntilAnswered(friendClient);
	Hold(friendClient, "W");
	Step(5);

	host.World().add<engine::scene::Paused>();
	Step(10);
	const std::uint64_t serverPaused = TickOf(TheServer().World());
	const glm::vec3 friendPaused = Served(friendClient).get<Transform>().position;
	Step(20);

	EXPECT_FALSE(TheServer().World().has<engine::scene::Paused>());
	EXPECT_GT(TickOf(TheServer().World()), serverPaused);
	EXPECT_NE(Served(friendClient).get<Transform>().position, friendPaused) << "the friend still walks";
}

} // namespace
} // namespace trillek::netcode
