// Prediction on the Netcode Harness: the Client's narrow replay lands where the Server's full fixed step does, a clean
// walk needs no Reconciliation, and a Server that disagrees wins, eased in through the Visual Offset or snapped.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "building/client/build_mode_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "engine/engine.hpp"
#include "movement/client/prediction.hpp"
#include "movement/input_command.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/tests/netcode_harness.hpp"
#include "netcode/server/netcode_server_module.hpp"

namespace trillek::movement {
namespace {

using engine::spatial::Transform;
using netcode::HarnessClient;
using netcode::NetworkId;
using std::chrono_literals::operator""ms;

// The spec's tolerance: within a centimeter.
constexpr float kSamePlace = 0.01F;

class Prediction : public netcode::NetcodeHarness {
protected:
	static NetworkId OwnId(HarnessClient& client) { return client.World().get<netcode::Welcome>().avatar; }

	// The Server's copy of `client`'s own Avatar.
	flecs::entity Served(HarnessClient& client) {
		return TheServer().World().lookup(std::format("avatar_{}", OwnId(client).value).c_str());
	}

	// The number of the last Input Command the Server applied to `client`'s Avatar.
	std::optional<std::uint64_t> LastApplied(HarnessClient& client) {
		return Served(client).get<netcode::PlayerCommands>().queue.LastApplied();
	}

	static void Hold(HarnessClient& client, const std::string& keys) {
		client.World().set<engine::input::KeyOverride>({keys});
	}

	static std::uint64_t Mispredictions(HarnessClient& client) {
		return client.Connection().OwnAvatar().get<PredictionStats>().mispredictions;
	}

	static glm::vec3 PositionOf(const flecs::entity entity) { return entity.get<Transform>().position; }

	static void ExpectSamePlace(const glm::vec3 actual, const glm::vec3 expected) {
		EXPECT_NEAR(actual.x, expected.x, kSamePlace);
		EXPECT_NEAR(actual.y, expected.y, kSamePlace);
		EXPECT_NEAR(actual.z, expected.z, kSamePlace);
	}

	// Joins one Client and lets its Avatar settle where the Server spawned it.
	HarnessClient& JoinAndSettle(netcode::HarnessClientOptions options = {}) {
		HarnessClient& client = AddClient(std::move(options));
		StepUntilAnswered(client);
		Step(60);
		return client;
	}

	// Moves the Server's copy of `client`'s Avatar by `shift`, as the Server disagreeing with the Client would.
	void ShiftServed(HarnessClient& client, const glm::vec3 shift) {
		Served(client).get_mut<Transform>().position += shift;
	}
};

TEST_F(Prediction, the_replay_lands_where_the_servers_full_fixed_step_does) {
	HarnessClient& client = JoinAndSettle();
	const flecs::entity own = client.Connection().OwnAvatar();

	Hold(client, "W");
	Step(20);
	// The Server's state mid-run, and the command it is the result of.
	const glm::vec3 midPosition = PositionOf(Served(client));
	const glm::vec3 midVelocity = Served(client).get<AvatarVelocity>().velocity;
	const std::uint64_t midCommand = LastApplied(client).value();

	own.set<ViewAngles>({.yaw = 0.8F, .pitch = 0.0F});
	Hold(client, "W D");
	Step(15);
	Hold(client, "D");
	Step(10);
	const glm::vec3 serverEnd = PositionOf(Served(client));
	const std::uint64_t endCommand = LastApplied(client).value();
	ASSERT_GT(glm::length(serverEnd - midPosition), 2.0F) << "the walk after the mid-run state goes somewhere";

	std::vector<InputCommand> commands;
	for (const auto& predicted : own.get<PredictionHistory>().ticks) {
		if (predicted.tick > midCommand && predicted.tick <= endCommand) {
			commands.push_back(predicted.command);
		}
	}
	ASSERT_EQ(commands.size(), endCommand - midCommand) << "the Client's history holds every command since";

	ReplayOwnAvatar(own, midPosition, midVelocity, commands);

	ExpectSamePlace(PositionOf(own), serverEnd);
}

TEST_F(Prediction, with_no_loss_a_walk_needs_no_reconciliation) {
	HarnessClient& client = JoinAndSettle();
	const std::uint64_t before = Mispredictions(client);

	Hold(client, "W");
	Step(30);
	client.Connection().OwnAvatar().set<ViewAngles>({.yaw = -0.6F, .pitch = 0.3F});
	Hold(client, "W A");
	Step(30);
	Hold(client, "");
	Step(30);

	EXPECT_EQ(Mispredictions(client), before);
	ExpectSamePlace(PositionOf(client.Connection().OwnAvatar()), PositionOf(Served(client)));
}

// A jump goes in the Input Command, so the Client's Avatar leaves the floor on the Tick the Server's does and lands
// with it: hopping along with Space held needs no reconciliation.
TEST_F(Prediction, a_held_jump_needs_no_reconciliation) {
	HarnessClient& client = JoinAndSettle();
	const std::uint64_t before = Mispredictions(client);
	const float floorY = PositionOf(Served(client)).y;

	Hold(client, "W Space");
	float peak = floorY;
	for (int frame = 0; frame < 90; ++frame) {
		Step(1);
		peak = std::max(peak, PositionOf(Served(client)).y);
	}
	Hold(client, "");
	Step(60);

	EXPECT_GT(peak - floorY, 1.0F) << "the Server's Avatar jumped";
	EXPECT_EQ(Mispredictions(client), before);
	ExpectSamePlace(PositionOf(client.Connection().OwnAvatar()), PositionOf(Served(client)));
}

// A replay from mid-jump carries on the arc the Server's character took, from the position and velocity it
// acknowledged.
TEST_F(Prediction, a_replay_from_mid_jump_lands_where_the_server_does) {
	HarnessClient& client = JoinAndSettle();
	const flecs::entity own = client.Connection().OwnAvatar();

	Hold(client, "W Space");
	Step(8);
	const glm::vec3 midPosition = PositionOf(Served(client));
	const glm::vec3 midVelocity = Served(client).get<AvatarVelocity>().velocity;
	const std::uint64_t midCommand = LastApplied(client).value();
	ASSERT_GT(midVelocity.y, 0.5F) << "the mid-run state is in the air, rising";

	Hold(client, "W");
	Step(60);
	const glm::vec3 serverEnd = PositionOf(Served(client));
	const std::uint64_t endCommand = LastApplied(client).value();

	std::vector<InputCommand> commands;
	for (const auto& predicted : own.get<PredictionHistory>().ticks) {
		if (predicted.tick > midCommand && predicted.tick <= endCommand) {
			commands.push_back(predicted.command);
		}
	}
	ASSERT_EQ(commands.size(), endCommand - midCommand);

	ReplayOwnAvatar(own, midPosition, midVelocity, commands);

	ExpectSamePlace(PositionOf(own), serverEnd);
}

// Build mode has the Avatar Flying on both sides: the Server's climbs where the Client looks, and the Client's
// prediction of it agrees, through leaving Build mode and falling back down.
TEST_F(Prediction, a_flying_climb_in_build_mode_needs_no_reconciliation) {
	HarnessClient& client = JoinAndSettle();
	const flecs::entity own = client.Connection().OwnAvatar();
	const std::uint64_t before = Mispredictions(client);
	const float startY = PositionOf(Served(client)).y;

	building::SetBuildMode(client.World(), true);
	own.set<ViewAngles>({.yaw = 0.4F, .pitch = 0.6F});
	Hold(client, "W");
	Step(30);
	Hold(client, "");
	Step(10);
	EXPECT_GT(PositionOf(Served(client)).y - startY, 2.0F) << "the Server's Avatar climbed along the view";
	EXPECT_EQ(Mispredictions(client), before);
	ExpectSamePlace(PositionOf(own), PositionOf(Served(client)));

	// Space rises and Ctrl sinks, straight up and down at the strafe speed (5 m/s).
	const float hoverY = PositionOf(Served(client)).y;
	Hold(client, "Space");
	Step(30);
	Hold(client, "");
	Step(10);
	EXPECT_NEAR(PositionOf(Served(client)).y - hoverY, 2.5F, 0.1F) << "Space rose for half a second";
	Hold(client, "LeftCtrl");
	Step(12);
	Hold(client, "");
	Step(10);
	EXPECT_NEAR(PositionOf(Served(client)).y - hoverY, 1.5F, 0.1F) << "Ctrl sank for a fifth of a second";
	EXPECT_EQ(Mispredictions(client), before);
	ExpectSamePlace(PositionOf(own), PositionOf(Served(client)));

	building::SetBuildMode(client.World(), false);
	Step(90);
	EXPECT_NEAR(PositionOf(Served(client)).y, startY, 0.05F) << "out of Build mode it falls back to the floor";
	ExpectSamePlace(PositionOf(own), PositionOf(Served(client)));
}

// Remove and Wire mode have the Avatar Flying too, and leaving either drops it back down.
TEST_F(Prediction, the_avatar_flies_in_remove_and_wire_mode_too) {
	HarnessClient& client = JoinAndSettle();
	const flecs::entity own = client.Connection().OwnAvatar();
	const std::uint64_t before = Mispredictions(client);
	const float startY = PositionOf(Served(client)).y;
	const flecs::world& world = client.World();

	for (const bool wire : {false, true}) {
		const char* mode = wire ? "Wire" : "Remove";
		if (wire) {
			building::SetWireMode(world, true);
		}
		else {
			world.get_mut<building::RemoveMode>().active = true;
		}
		Hold(client, "Space");
		Step(30);
		Hold(client, "");
		Step(10);
		EXPECT_GT(PositionOf(Served(client)).y - startY, 2.0F) << mode << " mode: Space rose";
		EXPECT_EQ(Mispredictions(client), before) << mode;

		if (wire) {
			building::SetWireMode(world, false);
		}
		else {
			world.get_mut<building::RemoveMode>().active = false;
		}
		Step(90);
		EXPECT_NEAR(PositionOf(Served(client)).y, startY, 0.05F) << "out of " << mode << " mode it falls to the floor";
		ExpectSamePlace(PositionOf(own), PositionOf(Served(client)));
	}
}

TEST_F(Prediction, under_loss_and_jitter_the_own_avatar_ends_where_the_servers_does) {
	HarnessClient& client = JoinAndSettle({.conditioner = {.lag = 50ms, .jitter = 20ms, .lossPercent = 10.0F}});

	Hold(client, "W");
	Step(30);
	client.Connection().OwnAvatar().set<ViewAngles>({.yaw = 1.2F, .pitch = 0.0F});
	Hold(client, "W D");
	Step(30);
	Hold(client, "");
	Step(90);

	ExpectSamePlace(PositionOf(client.Connection().OwnAvatar()), PositionOf(Served(client)));
}

TEST_F(Prediction, the_server_wins_and_a_small_reconciliation_eases_into_view) {
	HarnessClient& client = JoinAndSettle();
	const flecs::entity own = client.Connection().OwnAvatar();
	const std::uint64_t before = Mispredictions(client);

	ShiftServed(client, {0.5F, 0.0F, 0.0F});
	Step(6);

	EXPECT_GT(Mispredictions(client), before);
	ExpectSamePlace(PositionOf(own), PositionOf(Served(client)));
	// The simulation took the Server's state at once; the view still shows most of the old place.
	const float shown = glm::length(own.get<VisualOffset>().offset);
	EXPECT_GT(shown, 0.2F);
	EXPECT_LT(shown, 0.5F);

	// A 100 ms half-life: half a second later the offset is all but gone.
	Step(30);
	EXPECT_LT(glm::length(own.get<VisualOffset>().offset), 0.02F);
}

TEST_F(Prediction, a_reconciliation_past_the_snap_distance_jumps) {
	HarnessClient& client = JoinAndSettle();
	const flecs::entity own = client.Connection().OwnAvatar();

	ShiftServed(client, {3.0F, 0.0F, 0.0F});
	Step(6);

	ExpectSamePlace(PositionOf(own), PositionOf(Served(client)));
	EXPECT_EQ(own.get<VisualOffset>().offset, glm::vec3{0.0F});
}

TEST_F(Prediction, the_offset_moves_what_is_drawn_and_never_the_simulation) {
	HarnessClient& client = JoinAndSettle();
	const flecs::entity own = client.Connection().OwnAvatar();

	ShiftServed(client, {0.5F, 0.0F, 0.0F});
	Step(4);

	const glm::vec3 offset = own.get<VisualOffset>().offset;
	ASSERT_GT(glm::length(offset), 0.1F);
	const flecs::entity camera = own.lookup("camera");
	ASSERT_TRUE(camera);
	const glm::vec3 drawn = camera.get<engine::spatial::WorldTransform>().position;
	const glm::vec3 eye = PositionOf(own) + camera.get<Transform>().position;
	ExpectSamePlace(drawn, eye + offset);
}

} // namespace
} // namespace trillek::movement
