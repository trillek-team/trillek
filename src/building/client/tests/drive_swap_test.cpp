// Swapping a Drive's Disk over the wire, on the Netcode Harness under the bad network: a set_drive_disk in reach changes
// the Drive's `drive` Part state in every world, one out of reach or naming a Disk that doesn't ship is refused on the
// Client and the Server, and the hint on an aimed Drive names its Disk and the next one.

#include <chrono>
#include <cstdint>
#include <format>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "aim/aim.hpp"
#include "aim/client/aim_client_module.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/drive.hpp"
#include "building/orientation.hpp"
#include "building/part_state.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "computers/client/focus_module.hpp"
#include "engine/engine.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/server_connection.hpp"
#include "netcode/client/tests/netcode_harness.hpp"

namespace trillek::building {
namespace {

using netcode::ConditionerSettings;
using netcode::HarnessClient;
using netcode::NetworkId;
using std::chrono_literals::operator""ms;

const ConditionerSettings kBadNetwork{.lag = 50ms, .jitter = 20ms, .lossPercent = 10.0F};

// Beside alice's Spawn Point, within reach of her.
constexpr PlaceRoot kRoot{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};

constexpr Cell kDriveAnchor{0, 1, 0};
constexpr std::uint32_t kOnlyPoint = 0;

class DriveSwapTest : public netcode::NetcodeHarness {
protected:
	static flecs::entity StructureIn(const flecs::world& world) {
		flecs::entity found;
		world.each(world.id<Structure>(), [&](const flecs::entity structure) {
			if (!structure.has(flecs::Prefab)) {
				found = structure;
			}
		});
		return found;
	}

	static SetDriveDisk Set(HarnessClient& client, std::string disk) {
		return {.structure = StructureIn(client.World()).get<NetworkId>(), .anchor = kDriveAnchor, .disk = std::move(disk)};
	}

	static void Send(HarnessClient& client, const SetDriveDisk& command) {
		const flecs::world& world = client.World();
		netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	}

	static std::string DiskIn(const flecs::world& world) {
		const auto entry = FindPartState(StructureIn(world), kDriveAnchor);
		return entry ? ParseDrive(entry->payload).value_or("?") : "none";
	}

	static std::string Hint(HarnessClient& client) {
		std::string text;
		client.World().query_builder<const engine::ui::Label>().with<computers::FocusHint>().build().each(
			[&](const engine::ui::Label& label) { text = label.text; }
		);
		return text;
	}

	flecs::entity Served(HarnessClient& client) {
		const NetworkId id = client.World().get<netcode::Welcome>().avatar;
		return TheServer().World().lookup(std::format("avatar_{}", id.value).c_str());
	}

	// Alice in under the bad network beside a Root Part with a Drive on its top.
	HarnessClient& JoinBesideADrive() {
		HarnessClient& alice = AddClient({.join = {.username = "alice"}, .conditioner = kBadNetwork});
		StepUntilAnswered(alice);
		Step(30);
		const flecs::entity own = alice.Connection().OwnAvatar();
		EXPECT_TRUE(SendPlaceRoot(own, kRoot));
		Step(60);
		EXPECT_TRUE(SendPlacePart(
			own,
			{.structure = StructureIn(alice.World()).get<NetworkId>(),
			 .anchor = {},
			 .face = Face::Top,
			 .type = "drive",
			 .orientation = 0,
			 .connectionPoint = kOnlyPoint}
		));
		Step(90);
		return alice;
	}
};

TEST_F(DriveSwapTest, a_swap_in_reach_changes_the_drives_state_in_every_world_and_a_refused_one_changes_nothing) {
	HarnessClient& alice = JoinBesideADrive();
	ASSERT_EQ(DiskIn(TheServer().World()), "airlock");

	Send(alice, Set(alice, "type1"));
	Step(60);
	EXPECT_EQ(DiskIn(TheServer().World()), "type1");
	EXPECT_EQ(DiskIn(alice.World()), "type1");

	// A Disk that doesn't ship.
	EXPECT_FALSE(CheckSetDriveDisk(alice.Connection().OwnAvatar(), Set(alice, "gone")).has_value()) << "the Client's check";
	EXPECT_FALSE(CheckSetDriveDisk(Served(alice), Set(alice, "gone")).has_value()) << "the Server's check";
	Send(alice, Set(alice, "gone"));
	Step(60);
	EXPECT_EQ(DiskIn(TheServer().World()), "type1");
	EXPECT_EQ(DiskIn(alice.World()), "type1");

	// Out of reach.
	Served(alice).set<aim::InteractionRange>({.distance = 0.5F});
	alice.Connection().OwnAvatar().set<aim::InteractionRange>({.distance = 0.5F});
	Step(5);
	EXPECT_FALSE(CheckSetDriveDisk(alice.Connection().OwnAvatar(), Set(alice, "airlock")).has_value())
		<< "the Client's check";
	EXPECT_FALSE(CheckSetDriveDisk(Served(alice), Set(alice, "airlock")).has_value()) << "the Server's check";
	Send(alice, Set(alice, "airlock"));
	Step(60);
	EXPECT_EQ(DiskIn(TheServer().World()), "type1");
	EXPECT_EQ(DiskIn(alice.World()), "type1");
}

TEST_F(DriveSwapTest, the_hint_names_the_disk_and_the_next_one_or_says_the_disk_is_missing) {
	HarnessClient& alice = JoinBesideADrive();
	alice.World().import<computers::FocusModule>();
	// alice faces +X and looks a little down, onto the Drive on the cube.
	alice.Connection().OwnAvatar().set<movement::ViewAngles>({.yaw = -glm::half_pi<float>(), .pitch = -0.3F});
	Step(5);
	ASSERT_EQ(aim::AimedEntity(alice.World()), FindPart(StructureIn(alice.World()), kDriveAnchor))
		<< "alice isn't aiming at the Drive";
	EXPECT_EQ(Hint(alice), "(airlock)\nE: next (type1)");

	// A Disk that ships no more: the Server's state is what replicates.
	const flecs::entity structure = StructureIn(TheServer().World());
	PartStates states = structure.get<PartStates>();
	FindStateEntry(states.entries, kDriveAnchor)->payload = DrivePayload("gone");
	structure.set<PartStates>(std::move(states));
	Step(60);
	ASSERT_EQ(DiskIn(alice.World()), "gone");
	EXPECT_EQ(Hint(alice), "(gone, missing)\nE: next (airlock)");
}

} // namespace
} // namespace trillek::building
