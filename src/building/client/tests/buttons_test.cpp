// Buttons over the wire, on the Netcode Harness under the bad network: a press_button the Server accepts for a wired
// Button adds one to its Device's A, a refused one (out of reach) changes nothing on the Client or the Server, and an
// unwired Button's press changes nothing.

#include <chrono>
#include <cstdint>
#include <format>
#include <string>

#include <device.hpp>
#include <flecs.h>
#include <gtest/gtest.h>

#include "aim/aim.hpp"
#include "building/button.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/orientation.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/button.hpp"
#include "computers/computer_module.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/engine.hpp"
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

constexpr std::uint32_t kCubeLeft = 2;
constexpr std::uint32_t kOnlyPoint = 0;

constexpr Cell kButtonAnchor{0, 0, 1};
constexpr Cell kComputerAnchor{1, 0, 0};

class ButtonsTest : public netcode::NetcodeHarness {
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

	static flecs::entity DeviceIn(const flecs::world& world, const Cell anchor, const char* kind) {
		const flecs::entity structure = StructureIn(world);
		const flecs::entity part = structure ? FindPart(structure, anchor) : flecs::entity{};
		return part ? part.lookup(kind) : flecs::entity{};
	}

	static PressButton Press(HarnessClient& client) {
		return {.structure = StructureIn(client.World()).get<NetworkId>(), .anchor = kButtonAnchor};
	}

	static void Send(HarnessClient& client, const PressButton& command) {
		const flecs::world& world = client.World();
		netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	}

	flecs::entity Served(HarnessClient& client) {
		const NetworkId id = client.World().get<netcode::Welcome>().avatar;
		return TheServer().World().lookup(std::format("avatar_{}", id.value).c_str());
	}

	// What the Server's Button Device reads in A.
	std::uint16_t PressesOnServer() {
		const flecs::entity device = DeviceIn(TheServer().World(), kButtonAnchor, "button");
		EXPECT_TRUE(device && device.has<computers::DeviceRuntime>()) << "the Server has no Button Device";
		return device ? device.get<computers::DeviceRuntime>().device->A() : 0;
	}

	// Alice in under the bad network beside a Root Part with a Computer and a Button on it, the two wired when `wired`.
	HarnessClient& JoinBesideAButton(const bool wired) {
		HarnessClient& alice = AddClient({.join = {.username = "alice"}, .conditioner = kBadNetwork});
		StepUntilAnswered(alice);
		Step(30);
		const flecs::entity own = alice.Connection().OwnAvatar();
		EXPECT_TRUE(SendPlaceRoot(own, kRoot));
		Step(60);
		const auto structure = StructureIn(alice.World()).get<NetworkId>();
		const auto turned = OrientationFacing({0.0F, 0.0F, 1.0F}, Face::Back, 0);
		EXPECT_TRUE(turned.has_value());
		EXPECT_TRUE(SendPlacePart(
			own,
			{.structure = structure,
			 .anchor = {},
			 .face = Face::Back,
			 .type = "button",
			 .orientation = turned.value_or(0),
			 .connectionPoint = kOnlyPoint}
		));
		Step(60);
		EXPECT_TRUE(SendPlacePart(
			own,
			{.structure = structure,
			 .anchor = {},
			 .face = Face::Right,
			 .type = "computer",
			 .orientation = 0,
			 .connectionPoint = kCubeLeft}
		));
		Step(90);
		if (wired) {
			EXPECT_TRUE(SendPlaceWire(
				own,
				{.a = {.structure = structure, .anchor = kComputerAnchor},
				 .b = {.structure = structure, .anchor = kButtonAnchor}}
			));
			Step(120);
		}
		return alice;
	}
};

TEST_F(ButtonsTest, a_press_in_reach_adds_one_to_a_wired_buttons_a_and_one_out_of_reach_is_refused) {
	HarnessClient& alice = JoinBesideAButton(true);
	const flecs::entity device = DeviceIn(TheServer().World(), kButtonAnchor, "button");
	ASSERT_TRUE(device.has<computers::WiredTo>(flecs::Wildcard)) << "the Button isn't wired";
	ASSERT_EQ(PressesOnServer(), 0U);

	Send(alice, Press(alice));
	Step(60);
	EXPECT_EQ(PressesOnServer(), 1U);

	// Out of reach: the Client's pre-check refuses it, and the Server, asked anyway, does too.
	Served(alice).set<aim::InteractionRange>({.distance = 0.5F});
	alice.Connection().OwnAvatar().set<aim::InteractionRange>({.distance = 0.5F});
	Step(5);
	EXPECT_FALSE(CheckPressButton(alice.Connection().OwnAvatar(), Press(alice)).has_value()) << "the Client's check";
	EXPECT_FALSE(CheckPressButton(Served(alice), Press(alice)).has_value()) << "the Server's check";
	Send(alice, Press(alice));
	Step(60);
	EXPECT_EQ(PressesOnServer(), 1U) << "a press out of reach counted";
}

TEST_F(ButtonsTest, an_unwired_buttons_press_changes_nothing) {
	HarnessClient& alice = JoinBesideAButton(false);
	const flecs::entity device = DeviceIn(TheServer().World(), kButtonAnchor, "button");
	ASSERT_TRUE(device);
	ASSERT_FALSE(device.has<computers::WiredTo>(flecs::Wildcard));
	EXPECT_TRUE(CheckPressButton(Served(alice), Press(alice)).has_value()) << "an unwired Button's press is accepted";

	Send(alice, Press(alice));
	Step(60);
	EXPECT_EQ(PressesOnServer(), 0U);
}

} // namespace
} // namespace trillek::building
