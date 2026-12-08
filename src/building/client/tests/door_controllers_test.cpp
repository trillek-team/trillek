// Door controllers on the Netcode Harness under the bad network: a command on a Door's controller opens and closes the
// Door in every world without respawning it, a Door wired to a Computer is Run by a Computer and refuses set_door on the
// Client and the Server until the Wire is removed, and a controller's A reads the Door's state however it got there.

#include <chrono>
#include <cstdint>
#include <format>
#include <string>

#include <device.hpp>
#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "aim/aim.hpp"
#include "aim/client/aim_client_module.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/door.hpp"
#include "building/part_state.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/client/focus_module.hpp"
#include "computers/computer_module.hpp"
#include "computers/server/computer_server_module.hpp"
#include "computers/server/door_controller_device.hpp"
#include "engine/engine.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/server_connection.hpp"
#include "netcode/client/tests/netcode_harness.hpp"

namespace trillek::building {
namespace {

using engine::physics::CollisionShape;
using engine::physics::ShapeType;
using netcode::ConditionerSettings;
using netcode::HarnessClient;
using netcode::NetworkId;
using std::chrono_literals::operator""ms;

const ConditionerSettings kBadNetwork{.lag = 50ms, .jitter = 20ms, .lossPercent = 10.0F};

// Beside alice's Spawn Point, within reach of her.
constexpr PlaceRoot kRoot{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};

// A door_2x3 on the Root Part's top fills Cells (0..1, 1..3, 0), anchored above the Root Part's Cell; a computer on its
// right face, by the cube's left Connection Point, is anchored beside it.
constexpr std::uint32_t kDoorBottomLeft = 0;
constexpr std::uint32_t kCubeLeft = 2;
constexpr Cell kDoorAnchor{0, 1, 0};
constexpr Cell kComputerAnchor{1, 0, 0};

class DoorControllersTest : public netcode::NetcodeHarness {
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

	static NetworkId IdIn(HarnessClient& client) { return StructureIn(client.World()).get<NetworkId>(); }

	static void Send(HarnessClient& client, const SetDoor& command) {
		const flecs::world& world = client.World();
		netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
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

	// Alice in under the bad network beside a Root Part with a Door on its top and a Computer on its right.
	HarnessClient& JoinBesideADoor() {
		HarnessClient& alice = AddClient({.join = {.username = "alice"}, .conditioner = kBadNetwork});
		StepUntilAnswered(alice);
		Step(30);
		const flecs::entity own = alice.Connection().OwnAvatar();
		EXPECT_TRUE(SendPlaceRoot(own, kRoot));
		Step(60);
		EXPECT_TRUE(SendPlacePart(
			own,
			{.structure = IdIn(alice),
			 .anchor = {},
			 .face = Face::Top,
			 .type = "door_2x3",
			 .orientation = 0,
			 .connectionPoint = kDoorBottomLeft}
		));
		Step(60);
		EXPECT_TRUE(SendPlacePart(
			own,
			{.structure = IdIn(alice),
			 .anchor = {},
			 .face = Face::Right,
			 .type = "computer",
			 .orientation = 0,
			 .connectionPoint = kCubeLeft}
		));
		Step(90);
		return alice;
	}

	static PlaceWire Wire(HarnessClient& client) {
		return {.a = {.structure = IdIn(client), .anchor = kComputerAnchor},
				.b = {.structure = IdIn(client), .anchor = kDoorAnchor}};
	}

	void WireTheDoor(HarnessClient& alice) {
		ASSERT_TRUE(SendPlaceWire(alice.Connection().OwnAvatar(), Wire(alice)));
		Step(120);
	}

	static flecs::entity PartIn(const flecs::world& world) { return FindPart(StructureIn(world), kDoorAnchor); }

	static bool OpenIn(const flecs::world& world) {
		const auto entry = FindPartState(StructureIn(world), kDoorAnchor);
		return entry && ParseDoor(entry->payload) == true;
	}

	static bool OpenColliderIn(const flecs::world& world) {
		const auto* shape = PartIn(world).try_get<CollisionShape>();
		return shape != nullptr && shape->type == ShapeType::Compound;
	}

	// The Server's Door controller Device, and its library device.
	computers::DoorControllerDevice& ControllerOnServer() {
		const flecs::entity device = PartIn(TheServer().World()).lookup("controller");
		EXPECT_TRUE(device && device.has<computers::DeviceRuntime>()) << "the Server has no Door controller Device";
		return static_cast<computers::DoorControllerDevice&>(*device.get<computers::DeviceRuntime>().device);
	}
};

TEST_F(DoorControllersTest, a_door_controller_command_opens_and_closes_the_door_in_every_world_without_respawning_it) {
	HarnessClient& alice = JoinBesideADoor();
	const flecs::entity_t served = PartIn(TheServer().World()).id();
	const flecs::entity_t built = PartIn(alice.World()).id();
	ASSERT_FALSE(OpenIn(TheServer().World()));

	ControllerOnServer().SendCMD(1);
	Step(60);
	for (const flecs::world* world : {&TheServer().World(), &alice.World()}) {
		EXPECT_TRUE(OpenIn(*world));
		EXPECT_TRUE(OpenColliderIn(*world));
	}
	EXPECT_EQ(ControllerOnServer().A(), 1U);
	EXPECT_EQ(PartIn(TheServer().World()).id(), served) << "the Server respawned the Door";
	EXPECT_EQ(PartIn(alice.World()).id(), built) << "alice respawned the Door";

	ControllerOnServer().SendCMD(2);
	Step(60);
	for (const flecs::world* world : {&TheServer().World(), &alice.World()}) {
		EXPECT_FALSE(OpenIn(*world));
		EXPECT_FALSE(OpenColliderIn(*world));
	}
	EXPECT_EQ(ControllerOnServer().A(), 0U);
	EXPECT_EQ(PartIn(TheServer().World()).id(), served) << "the Server respawned the Door";
	EXPECT_EQ(PartIn(alice.World()).id(), built) << "alice respawned the Door";
}

TEST_F(DoorControllersTest, a_wired_door_refuses_set_door_until_its_wire_is_removed_and_keeps_its_state) {
	HarnessClient& alice = JoinBesideADoor();
	alice.World().import<computers::FocusModule>();
	const SetDoor open{.structure = IdIn(alice), .anchor = kDoorAnchor, .open = true};
	const SetDoor close{.structure = IdIn(alice), .anchor = kDoorAnchor, .open = false};
	Send(alice, open);
	Step(60);
	ASSERT_TRUE(OpenIn(TheServer().World()));
	ASSERT_TRUE(CheckSetDoor(Served(alice), close).has_value()) << "an unwired Door is free";

	WireTheDoor(alice);
	for (const flecs::world* world : {&TheServer().World(), &alice.World()}) {
		EXPECT_TRUE(IsRunByComputer(StructureIn(*world), kDoorAnchor));
	}
	const auto client = CheckSetDoor(alice.Connection().OwnAvatar(), close);
	ASSERT_FALSE(client.has_value()) << "the Client's check";
	EXPECT_EQ(client.error(), "Run by a Computer");
	const auto server = CheckSetDoor(Served(alice), close);
	ASSERT_FALSE(server.has_value()) << "the Server's check";
	EXPECT_EQ(server.error(), "Run by a Computer");
	Send(alice, close);
	Step(60);
	EXPECT_TRUE(OpenIn(TheServer().World())) << "the Server closed a Door a Computer runs";
	EXPECT_TRUE(OpenIn(alice.World()));

	// The hint: alice faces +X, and the Door is the first thing her eye ray meets.
	alice.Connection().OwnAvatar().set<movement::ViewAngles>({.yaw = -glm::half_pi<float>()});
	Step(5);
	ASSERT_EQ(aim::AimedEntity(alice.World()), PartIn(alice.World())) << "alice isn't aiming at the Door";
	EXPECT_EQ(Hint(alice), "Run by a Computer");

	ASSERT_TRUE(SendRemoveWire(alice.Connection().OwnAvatar(), {.a = Wire(alice).a, .b = Wire(alice).b}));
	Step(120);
	EXPECT_FALSE(IsRunByComputer(StructureIn(TheServer().World()), kDoorAnchor));
	EXPECT_TRUE(OpenIn(TheServer().World())) << "cutting the Wire changed the Door";
	EXPECT_EQ(Hint(alice), "E: close");
	Send(alice, close);
	Step(60);
	EXPECT_FALSE(OpenIn(TheServer().World()));
	EXPECT_FALSE(OpenIn(alice.World()));
}

TEST_F(DoorControllersTest, a_door_wired_to_an_unbooted_computer_still_refuses_set_door_on_the_client_and_the_server) {
	HarnessClient& alice = JoinBesideADoor();
	const SetDoor open{.structure = IdIn(alice), .anchor = kDoorAnchor, .open = true};
	// A Computer that failed to boot: no runtime, and a fault so it isn't booted again.
	const flecs::entity computer = FindPart(StructureIn(TheServer().World()), kComputerAnchor).lookup("computer");
	ASSERT_TRUE(computer);
	computer.remove<computers::ComputerRuntime>();
	computer.set<computers::ComputerFault>({"unbooted for the test"});

	WireTheDoor(alice);

	ASSERT_FALSE(computer.has<computers::ComputerRuntime>());
	const auto client = CheckSetDoor(alice.Connection().OwnAvatar(), open);
	ASSERT_FALSE(client.has_value()) << "the Client's check";
	EXPECT_EQ(client.error(), "Run by a Computer");
	const auto server = CheckSetDoor(Served(alice), open);
	ASSERT_FALSE(server.has_value()) << "the Server's check";
	EXPECT_EQ(server.error(), "Run by a Computer");
	Send(alice, open);
	Step(60);
	EXPECT_FALSE(OpenIn(TheServer().World()));
	EXPECT_FALSE(OpenIn(alice.World()));
}

TEST_F(DoorControllersTest, a_controllers_a_reads_the_doors_state_after_a_player_opened_it_unwired_and_then_wired) {
	HarnessClient& alice = JoinBesideADoor();
	Send(alice, {.structure = IdIn(alice), .anchor = kDoorAnchor, .open = true});
	Step(60);
	ASSERT_TRUE(OpenIn(TheServer().World()));

	WireTheDoor(alice);
	EXPECT_EQ(ControllerOnServer().A(), 1U);
}

} // namespace
} // namespace trillek::building
