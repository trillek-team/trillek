// Sessions on the Netcode Harness: one Client world starts a Session, ends it and starts another, Offline, Hosting
// and connected, and the second plays as the first did (ADR 0011).

#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "building/client/build_mode_module.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "computers/client/focus_module.hpp"
#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "movement/client/prediction.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/own_avatar_state.hpp"
#include "netcode/client/playback_clock.hpp"
#include "netcode/client/session.hpp"
#include "netcode/client/tests/netcode_harness.hpp"
#include "netcode/in_memory_transport.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::netcode {
namespace {

using engine::spatial::Transform;

constexpr float kFrameSeconds = 1.0F / 60.0F;
// Clear of the Games' ports, so a test run beside a Game doesn't fight it for the socket.
constexpr std::uint16_t kTestHostPort = 27891;
// The spec's tolerance: within a centimeter.
constexpr float kSamePlace = 0.01F;

// One Client world, as the Client's main keeps it for the whole run, playing Sessions one after another. Connecting
// joins the harness's Server; Offline and Hosting run their own Integrated Server.
class Sessions : public NetcodeHarness {
protected:
	[[nodiscard]] flecs::world& World() { return *context->GetWorld(); }

	SessionSetup MakeSetup() {
		return {
			.assetDirectory = TRILLEK_ASSET_DIR,
			.savePath = savePath,
			.transports = {
				.remote = [this]() -> std::expected<std::unique_ptr<Transport>, std::string> {
					auto pair = MakeInMemoryPair();
					TheServer().AddTransport(std::move(pair.listening));
					return std::move(pair.connecting);
				},
				.integratedPair = []() -> std::expected<TransportPair, std::string> { return MakeInMemoryPair(); },
			},
		};
	}

	Session Start(const PlayMode mode) {
		auto session = StartSession(World(), MakeSetup(), {.mode = mode, .hostPort = kTestHostPort});
		EXPECT_TRUE(session.has_value()) << session.error();
		return std::move(*session);
	}

	// Advances the test clock, stepping the harness's Server, then the Session and the Client's Frame as main does.
	void StepSession(Session& session, const int frames = 1) {
		for (int frame = 0; frame < frames; ++frame) {
			Step();
			session.BeforeFrame(kFrameSeconds);
			engine::fixed_step::RunFrame(World(), kFrameSeconds);
			context->GetDeferredTaskQueue().ProcessTasks();
			session.AfterFrame();
		}
	}

	// Steps until the Session's own Avatar has spawned and settled where the Server put it.
	void JoinAndSettle(Session& session) {
		constexpr int kPatience = 600;
		for (int frame = 0; frame < kPatience && !session.Connection().OwnAvatar(); ++frame) {
			StepSession(session);
		}
		ASSERT_TRUE(session.Connection().OwnAvatar()) << "the own Avatar never spawned";
		StepSession(session, 60);
	}

	// The Server the Session joined: its Integrated Server, or the harness's.
	Server& ServerOf(Session& session) {
		return session.IntegratedServer() != nullptr ? *session.IntegratedServer() : TheServer();
	}

	// The Server's copy of the Session's own Avatar.
	flecs::entity Served(Session& session) {
		const NetworkId own = World().get<Welcome>().avatar;
		return ServerOf(session).World().lookup(std::format("avatar_{}", own.value).c_str());
	}

	void Hold(const std::string& keys) { World().set<engine::input::KeyOverride>({keys}); }

	static glm::vec3 PositionOf(const flecs::entity entity) { return entity.get<Transform>().position; }

	// How many Structures in `world` have their Root Part where `command` puts one.
	static int RootsAt(const flecs::world& world, const building::PlaceRoot& command) {
		constexpr float kSameCell = 1e-3F;
		const glm::vec3 wanted = building::RootCellCenter(command);
		int count = 0;
		world.each(world.id<building::Structure>(), [&](const flecs::entity structure) {
			if (structure.has(flecs::Prefab)) {
				return;
			}
			const flecs::entity part = building::FindPart(structure, {});
			if (part && glm::length(part.get<engine::spatial::WorldTransform>().position - wanted) < kSameCell) {
				++count;
			}
		});
		return count;
	}

	static void ExpectSamePlace(const glm::vec3 actual, const glm::vec3 expected) {
		EXPECT_NEAR(actual.x, expected.x, kSamePlace);
		EXPECT_NEAR(actual.y, expected.y, kSamePlace);
		EXPECT_NEAR(actual.z, expected.z, kSamePlace);
	}

	// Nothing of a Session is left in the Client's world.
	void ExpectNothingLeft() {
		EXPECT_EQ(World().count<NetworkId>(), 0) << "an entity with a Network Id is left";
		EXPECT_EQ(World().count<OwnAvatarStateTaken>(), 0);
		EXPECT_FALSE(World().has<Welcome>());
		EXPECT_FALSE(World().has<ConnectionLost>());
		EXPECT_FALSE(World().has<SessionPlayMode>());
		EXPECT_TRUE(World().get<ReplicatedEntities>().byId.empty());
		EXPECT_TRUE(World().get<ReceivedReplication>().pending.empty());
		const auto& history = World().get<SnapshotHistory>();
		EXPECT_FALSE(history.levelBound);
		EXPECT_TRUE(history.received.empty());
		EXPECT_FALSE(history.newestServerTick.has_value());
		EXPECT_FALSE(history.lastInputCommand.has_value());
		const auto& outgoing = World().get<OutgoingCommands>();
		EXPECT_TRUE(outgoing.inputs.empty());
		EXPECT_TRUE(outgoing.actions.empty());
		EXPECT_FALSE(World().get<PlaybackClock>().started);
		EXPECT_FALSE(World().get<computers::LastFocusCommand>().tick.has_value());
		EXPECT_FALSE(engine::scene::FindScene<hangar::HangarSceneTag>(World()).has<engine::scene::Active>())
			<< "the hangar is still loaded";
	}

	// The own Avatar walks to where the Server has it with no Reconciliation, and a Server that disagrees wins.
	void ExpectPredictionWorks(Session& session) {
		const flecs::entity own = session.Connection().OwnAvatar();
		const glm::vec3 start = PositionOf(own);
		const std::uint64_t before = own.get<movement::PredictionStats>().mispredictions;

		Hold("W");
		StepSession(session, 30);
		Hold("");
		StepSession(session, 30);
		EXPECT_GT(glm::length(PositionOf(own) - start), 1.0F) << "the own Avatar didn't move";
		EXPECT_EQ(own.get<movement::PredictionStats>().mispredictions, before);
		ExpectSamePlace(PositionOf(own), PositionOf(Served(session)));

		Served(session).get_mut<Transform>().position += glm::vec3{0.5F, 0.0F, 0.0F};
		StepSession(session, 6);
		EXPECT_GT(own.get<movement::PredictionStats>().mispredictions, before) << "the Client never reconciled";
		ExpectSamePlace(PositionOf(own), PositionOf(Served(session)));
	}

	std::unique_ptr<engine::EngineContext> context = MakeClientWorld();
	std::optional<std::filesystem::path> savePath;
};

class EachPlayMode : public Sessions, public testing::WithParamInterface<PlayMode> {};

TEST_P(EachPlayMode, ending_a_session_leaves_nothing_of_it_in_the_clients_world) {
	Session session = Start(GetParam());
	JoinAndSettle(session);
	ASSERT_GT(World().count<NetworkId>(), 0);

	EndSession(World(), std::move(session));

	ExpectNothingLeft();
}

TEST_P(EachPlayMode, a_second_session_plays_as_the_first_did) {
	Session first = Start(GetParam());
	JoinAndSettle(first);
	ExpectPredictionWorks(first);
	EndSession(World(), std::move(first));

	Session second = Start(GetParam());
	JoinAndSettle(second);
	ASSERT_EQ(second.Connection().State(), JoinState::Joined);
	EXPECT_TRUE(engine::scene::FindScene<hangar::HangarSceneTag>(World()).has<engine::scene::Active>());
	ExpectPredictionWorks(second);
	EndSession(World(), std::move(second));
	ExpectNothingLeft();
}

INSTANTIATE_TEST_SUITE_P(
	Sessions,
	EachPlayMode,
	testing::Values(PlayMode::Offline, PlayMode::Hosting, PlayMode::Connecting),
	[](const testing::TestParamInfo<PlayMode>& info) {
		switch (info.param) {
		case PlayMode::Offline:
			return std::string{"offline"};
		case PlayMode::Hosting:
			return std::string{"hosting"};
		case PlayMode::Connecting:
			return std::string{"connected"};
		}
		return std::string{"unknown"};
	}
);

TEST_F(Sessions, a_refused_session_ends_clean_and_the_next_joins) {
	UseMaxPlayers(0);
	Session refused = Start(PlayMode::Connecting);
	for (int frame = 0; frame < 60 && refused.Connection().State() == JoinState::Joining; ++frame) {
		StepSession(refused);
	}
	ASSERT_EQ(refused.Connection().State(), JoinState::Rejected);
	ASSERT_TRUE(World().has<ConnectionLost>());

	EndSession(World(), std::move(refused));
	ExpectNothingLeft();

	UseMaxPlayers(4);
	Session next = Start(PlayMode::Connecting);
	JoinAndSettle(next);
	EXPECT_EQ(next.Connection().State(), JoinState::Joined);
	EndSession(World(), std::move(next));
}

TEST_F(Sessions, an_offline_session_is_saved_as_it_ends_and_the_next_one_loads_it) {
	savePath = std::filesystem::temp_directory_path() / "trillek_session_test" / "save.json";
	std::filesystem::remove_all(savePath->parent_path());
	std::filesystem::create_directories(savePath->parent_path());

	Session first = Start(PlayMode::Offline);
	JoinAndSettle(first);
	const glm::vec3 spawn = PositionOf(first.Connection().OwnAvatar());
	Hold("W");
	StepSession(first, 40);
	Hold("");
	StepSession(first, 30);
	const glm::vec3 walkedTo = PositionOf(Served(first));
	ASSERT_GT(glm::length(walkedTo - spawn), 1.0F) << "the walk went nowhere";
	EndSession(World(), std::move(first));
	ASSERT_TRUE(std::filesystem::exists(*savePath));

	Session second = Start(PlayMode::Offline);
	JoinAndSettle(second);
	ExpectSamePlace(PositionOf(second.Connection().OwnAvatar()), walkedTo);
	EndSession(World(), std::move(second));
	std::filesystem::remove_all(savePath->parent_path());
}

TEST_F(Sessions, a_part_placed_in_one_session_is_there_in_the_next) {
	savePath = std::filesystem::temp_directory_path() / "trillek_session_part_test" / "save.json";
	std::filesystem::remove_all(savePath->parent_path());
	std::filesystem::create_directories(savePath->parent_path());

	Session first = Start(PlayMode::Offline);
	JoinAndSettle(first);
	const glm::vec3 spawn = PositionOf(first.Connection().OwnAvatar());
	// Beside the Avatar, on the floor it stands on, as the Root Part tests place one beside a Spawn Point.
	const building::PlaceRoot root{.position = spawn + glm::vec3{1.5F, 0.0F, 0.0F}, .yaw = 0.0F};
	const int before = RootsAt(ServerOf(first).World(), root);
	ASSERT_TRUE(building::SendPlaceRoot(first.Connection().OwnAvatar(), root));
	StepSession(first, 30);
	ASSERT_EQ(RootsAt(ServerOf(first).World(), root), before + 1) << "the Server never placed the Root Part";
	EndSession(World(), std::move(first));

	Session second = Start(PlayMode::Offline);
	JoinAndSettle(second);
	EXPECT_EQ(RootsAt(ServerOf(second).World(), root), before + 1) << "the Part wasn't saved, or wasn't loaded";
	EXPECT_EQ(RootsAt(World(), root), before + 1) << "the Part was loaded but never replicated";
	EndSession(World(), std::move(second));
	std::filesystem::remove_all(savePath->parent_path());
}

} // namespace
} // namespace trillek::netcode
