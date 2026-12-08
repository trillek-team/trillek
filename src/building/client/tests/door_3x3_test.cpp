// The octagonal Door, door_3x3, on the Netcode Harness under the bad network: it places, E opens and closes it in every
// world with its two panels sliding sideways, and wired to a Computer it is Run by a Computer.

#include <chrono>
#include <cstdint>
#include <optional>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "aim/aim.hpp"
#include "aim/client/aim_client_module.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/door_slide_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/door.hpp"
#include "building/part_state.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/client/focus_module.hpp"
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
using std::chrono_literals::operator""ms;

const ConditionerSettings kBadNetwork{.lag = 50ms, .jitter = 20ms, .lossPercent = 10.0F};

// Two Cells further from alice's Spawn Point, (-8, 0, -3), than the other Doors' tests', so the 3 Cell wide Door's end
// isn't on her.
constexpr PlaceRoot kRoot{.position = {-5.5F, 0.0F, -3.0F}, .yaw = 0.0F};

// A door_3x3 on the Root Part's top by its middle bottom Connection Point fills Cells (-1..1, 1..3, 0): its anchor is
// its lowest corner. A computer on the Root Part's right face, by the cube's left Connection Point, is anchored beside it.
constexpr std::uint32_t kDoorBottomMiddle = 1;
constexpr std::uint32_t kCubeLeft = 2;
constexpr Cell kDoorAnchor{-1, 1, 0};
constexpr Cell kComputerAnchor{1, 0, 0};

class Door3x3Test : public netcode::NetcodeHarness {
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

	static netcode::NetworkId IdIn(HarnessClient& client) { return StructureIn(client.World()).get<netcode::NetworkId>(); }

	static flecs::entity PartIn(const flecs::world& world) { return FindPart(StructureIn(world), kDoorAnchor); }

	static bool OpenIn(const flecs::world& world) {
		const auto entry = FindPartState(StructureIn(world), kDoorAnchor);
		return entry && ParseDoor(entry->payload) == true;
	}

	static bool OpenColliderIn(const flecs::world& world) {
		const auto* shape = PartIn(world).try_get<CollisionShape>();
		return shape != nullptr && shape->type == ShapeType::Compound;
	}

	// Alice in, beside a Root Part with a door_3x3 on its top and a Computer on its right, arrived everywhere.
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
			 .type = "door_3x3",
			 .orientation = 0,
			 .connectionPoint = kDoorBottomMiddle}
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
};

TEST_F(Door3x3Test, e_opens_and_closes_it_in_every_world_its_panels_sliding_sideways) {
	HarnessClient& alice = JoinBesideADoor();
	alice.World().import<computers::FocusModule>();
	alice.World().import<DoorSlideModule>();
	for (const flecs::world* world : {&TheServer().World(), &alice.World()}) {
		ASSERT_TRUE(PartIn(*world)) << "the door_3x3 didn't place";
		EXPECT_FALSE(OpenIn(*world));
	}

	// From the Spawn Point the Door's end is straight along +X, below its middle: the first thing alice's eye ray meets,
	// open or closed (the open collider keeps its corners).
	alice.Connection().OwnAvatar().set<movement::ViewAngles>({.yaw = -glm::half_pi<float>()});
	Step(5);
	ASSERT_EQ(aim::AimedEntity(alice.World()), PartIn(alice.World())) << "alice isn't aiming at the Door";

	const auto pressE = [&] {
		alice.Platform().keysDown = {engine::input::KeyCode::E};
		Step();
		alice.Platform().keysDown = {};
		Step(60);
	};
	pressE();
	for (const flecs::world* world : {&TheServer().World(), &alice.World()}) {
		EXPECT_TRUE(OpenIn(*world));
		EXPECT_TRUE(OpenColliderIn(*world));
	}
	std::vector<glm::vec3> offsets;
	PartIn(alice.World()).children([&](const flecs::entity child) {
		if (child.has<DoorPanel>()) {
			const glm::vec3 slid = child.get<DoorPanel>().openOffset;
			EXPECT_NEAR(child.get<engine::spatial::Transform>().position.x, slid.x, 1e-3F) << child.name().c_str();
			offsets.push_back(slid);
		}
	});
	ASSERT_EQ(offsets.size(), 2U) << "the Door doesn't have two panels";
	EXPECT_LT(offsets[0].x * offsets[1].x, 0.0F) << "the panels don't slide apart";
	for (const glm::vec3& slid : offsets) {
		EXPECT_EQ(slid.y, 0.0F);
		EXPECT_EQ(slid.z, 0.0F);
	}

	ASSERT_EQ(aim::AimedEntity(alice.World()), PartIn(alice.World())) << "alice isn't aiming at the open Door";
	pressE();
	for (const flecs::world* world : {&TheServer().World(), &alice.World()}) {
		EXPECT_FALSE(OpenIn(*world));
		EXPECT_FALSE(OpenColliderIn(*world));
	}
	PartIn(alice.World()).children([&](const flecs::entity child) {
		if (child.has<DoorPanel>()) {
			EXPECT_NEAR(child.get<engine::spatial::Transform>().position.x, 0.0F, 1e-3F) << child.name().c_str();
		}
	});
}

TEST_F(Door3x3Test, wired_to_a_computer_it_is_run_by_a_computer) {
	HarnessClient& alice = JoinBesideADoor();
	for (const flecs::world* world : {&TheServer().World(), &alice.World()}) {
		EXPECT_FALSE(IsRunByComputer(StructureIn(*world), kDoorAnchor));
	}

	ASSERT_TRUE(SendPlaceWire(
		alice.Connection().OwnAvatar(),
		{.a = {.structure = IdIn(alice), .anchor = kComputerAnchor}, .b = {.structure = IdIn(alice), .anchor = kDoorAnchor}}
	));
	Step(120);
	for (const flecs::world* world : {&TheServer().World(), &alice.World()}) {
		EXPECT_TRUE(IsRunByComputer(StructureIn(*world), kDoorAnchor));
	}
	const auto refused =
		CheckSetDoor(alice.Connection().OwnAvatar(), {.structure = IdIn(alice), .anchor = kDoorAnchor, .open = true});
	ASSERT_FALSE(refused.has_value());
	EXPECT_EQ(refused.error(), "Run by a Computer");
}

} // namespace
} // namespace trillek::building
