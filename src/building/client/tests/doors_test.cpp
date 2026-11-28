// Doors over the wire, on the Netcode Harness: a set_door the Server accepts changes the Door's PartStates entry and
// its collider in every world without respawning its Part, a refused one changes nothing anywhere, and a Door's entry
// comes and goes with the Door.

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "aim/aim.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/door_slide_module.hpp"
#include "aim/client/aim_client_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "computers/client/focus_module.hpp"
#include "movement/movement_module.hpp"
#include "building/door.hpp"
#include "building/part_state.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/server_connection.hpp"
#include "netcode/client/tests/netcode_harness.hpp"

namespace trillek::building {
namespace {

using engine::physics::CollisionShape;
using engine::physics::ShapeType;
using netcode::HarnessClient;

// Beside alice's Spawn Point, (-8, 0, -3), within reach of her and of bob's, (-8, 0, -1). Its grid runs along the
// world's axes, so Cell (x, y, z) is centered at (-6.5 + x, 0.5 + y, -3 + z).
constexpr PlaceRoot kRoot{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};

// A door_2x3 on the Root Part's top by its first bottom Connection Point, at x = -0.5 of its 2 Cell width, fills
// Cells (0..1, 1..3, 0): its anchor is the Cell above the Root Part's.
constexpr std::uint32_t kDoorBottomLeft = 0;
constexpr Cell kDoorAnchor{0, 1, 0};

class DoorsTest : public netcode::NetcodeHarness {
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

	static netcode::NetworkId IdIn(HarnessClient& client) {
		const flecs::entity structure = StructureIn(client.World());
		EXPECT_TRUE(structure) << "the Client holds no Structure";
		return structure ? structure.get<netcode::NetworkId>() : netcode::NetworkId{};
	}

	static void Send(HarnessClient& client, const SetDoor& command) {
		const flecs::world& world = client.World();
		netcode::QueueActionCommand(world, world.get<engine::fixed_step::FixedStepState>().tick, command);
	}

	// The Server's copy of `client`'s own Avatar.
	flecs::entity Served(HarnessClient& client) {
		const netcode::NetworkId id = client.World().get<netcode::Welcome>().avatar;
		return TheServer().World().lookup(std::format("avatar_{}", id.value).c_str());
	}

	// alice and bob in, with kRoot placed by alice and a door_2x3 on its top, arrived everywhere.
	std::tuple<HarnessClient&, HarnessClient&> JoinBesideADoor() {
		HarnessClient& alice = AddClient({.join = {.username = "alice"}});
		HarnessClient& bob = AddClient({.join = {.username = "bob"}});
		StepUntilAnswered(alice);
		StepUntilAnswered(bob);
		Step(30);
		const flecs::entity own = alice.Connection().OwnAvatar();
		EXPECT_TRUE(SendPlaceRoot(own, kRoot));
		Step(60);
		EXPECT_TRUE(SendPlacePart(
			own,
			{
				.structure = IdIn(alice),
				.anchor = {},
				.face = Face::Top,
				.type = "door_2x3",
				.orientation = 0,
				.connectionPoint = kDoorBottomLeft,
			}
		));
		Step(60);
		return {alice, bob};
	}

	// What `world`'s only Structure says of the Door: its entry, whether its Part has the open collider, and the Part.
	struct DoorSeen {
		std::optional<bool> open;
		bool openCollider{false};
		flecs::entity part;
	};
	static DoorSeen Seen(const flecs::world& world) {
		const flecs::entity structure = StructureIn(world);
		const auto entry = FindPartState(structure, kDoorAnchor);
		const flecs::entity part = structure ? FindPart(structure, kDoorAnchor) : flecs::entity{};
		const auto* shape = part ? part.try_get<CollisionShape>() : nullptr;
		return {
			.open = entry ? ParseDoor(entry->payload) : std::nullopt,
			.openCollider = shape != nullptr && shape->type == ShapeType::Compound,
			.part = part,
		};
	}

	void ExpectEveryWorld(HarnessClient& alice, HarnessClient& bob, const bool open, const std::string& when) {
		for (const auto& [name, world] : {
				 std::pair<const char*, const flecs::world*>{"Server", &TheServer().World()},
				 {"alice", &alice.World()},
				 {"bob", &bob.World()},
			 }) {
			const DoorSeen seen = Seen(*world);
			ASSERT_TRUE(seen.part) << name << " " << when << ": no Door Part";
			EXPECT_EQ(seen.open, std::optional{open}) << name << " " << when << ": its entry";
			EXPECT_EQ(seen.openCollider, open) << name << " " << when << ": its collider";
		}
	}
};

TEST_F(DoorsTest, set_door_opens_and_closes_a_door_in_every_world_without_respawning_it) {
	auto [alice, bob] = JoinBesideADoor();
	ExpectEveryWorld(alice, bob, false, "placed");
	const flecs::entity_t served = Seen(TheServer().World()).part.id();
	const flecs::entity_t aliceBuilt = Seen(alice.World()).part.id();
	const flecs::entity_t bobBuilt = Seen(bob.World()).part.id();

	Send(alice, {.structure = IdIn(alice), .anchor = kDoorAnchor, .open = true});
	Step(30);
	ExpectEveryWorld(alice, bob, true, "opened");
	EXPECT_EQ(Seen(TheServer().World()).part.id(), served) << "the Server respawned the Door";
	EXPECT_EQ(Seen(alice.World()).part.id(), aliceBuilt) << "alice respawned the Door";
	EXPECT_EQ(Seen(bob.World()).part.id(), bobBuilt) << "bob respawned the Door";

	// Asking for the state it has changes nothing.
	Send(bob, {.structure = IdIn(bob), .anchor = kDoorAnchor, .open = true});
	Step(30);
	ExpectEveryWorld(alice, bob, true, "opened again");

	Send(bob, {.structure = IdIn(bob), .anchor = kDoorAnchor, .open = false});
	Step(30);
	ExpectEveryWorld(alice, bob, false, "closed");
	EXPECT_EQ(Seen(TheServer().World()).part.id(), served) << "the Server respawned the Door";
	EXPECT_EQ(Seen(bob.World()).part.id(), bobBuilt) << "bob respawned the Door";
}

TEST_F(DoorsTest, e_on_the_aimed_door_opens_it_and_e_again_closes_it_in_every_world) {
	auto [alice, bob] = JoinBesideADoor();
	alice.World().import<computers::FocusModule>();
	// From the Spawn Point the Door is straight along +X, 1 m off. Its end is the first thing alice's eye ray meets,
	// open or closed (the open collider keeps its jambs).
	alice.Connection().OwnAvatar().set<movement::ViewAngles>({.yaw = -glm::half_pi<float>()});
	Step(5);
	ASSERT_EQ(aim::AimedEntity(alice.World()), Seen(alice.World()).part) << "alice isn't aiming at the Door";
	const auto hint = [&] {
		std::string text;
		alice.World().query_builder<const engine::ui::Label>().with<computers::FocusHint>().build().each(
			[&](const engine::ui::Label& label) { text = label.text; }
		);
		return text;
	};
	EXPECT_EQ(hint(), "E: open");

	const auto pressE = [&] {
		alice.Platform().keysDown = {engine::input::KeyCode::E};
		Step();
		alice.Platform().keysDown = {};
		Step(30);
	};
	pressE();
	ExpectEveryWorld(alice, bob, true, "after E");
	ASSERT_EQ(aim::AimedEntity(alice.World()), Seen(alice.World()).part) << "alice isn't aiming at the open Door";
	EXPECT_EQ(hint(), "E: close");

	pressE();
	ExpectEveryWorld(alice, bob, false, "after E again");
}

TEST_F(DoorsTest, a_refused_set_door_changes_nothing_anywhere) {
	auto [alice, bob] = JoinBesideADoor();
	const netcode::NetworkId id = IdIn(alice);

	// Not a Door: the Root Part.
	Send(alice, {.structure = id, .anchor = {}, .open = true});
	Step(30);
	ExpectEveryWorld(alice, bob, false, "after a set_door on the Root Part");
	EXPECT_FALSE(FindPartState(StructureIn(TheServer().World()), {}).has_value()) << "the Root Part got an entry";

	// Beyond Interaction Range: the Server measures a range shorter than the Door is away.
	Served(alice).set<aim::InteractionRange>({.distance = 0.5F});
	Step(5);
	EXPECT_FALSE(CheckSetDoor(Served(alice), {.structure = id, .anchor = kDoorAnchor, .open = true}).has_value());
	Send(alice, {.structure = id, .anchor = kDoorAnchor, .open = true});
	Step(30);
	ExpectEveryWorld(alice, bob, false, "after a set_door beyond Interaction Range");
}

TEST_F(DoorsTest, placing_a_door_adds_its_closed_entry_and_removing_it_drops_the_entry) {
	auto [alice, bob] = JoinBesideADoor();
	for (HarnessClient* client : {&alice, &bob}) {
		EXPECT_EQ(StructureIn(client->World()).get<PartStates>().entries.size(), 1U);
	}
	const auto& placed = StructureIn(TheServer().World()).get<PartStates>().entries;
	ASSERT_EQ(placed.size(), 1U) << "only the Door has state";
	EXPECT_EQ(placed.front().anchor, kDoorAnchor);
	EXPECT_EQ(ParseDoor(placed.front().payload), std::optional{false}) << "a placed Door starts closed";

	EXPECT_TRUE(SendRemovePart(alice.Connection().OwnAvatar(), {.structure = IdIn(alice), .anchor = kDoorAnchor}));
	Step(60);
	for (const flecs::world* world : {&TheServer().World(), &alice.World(), &bob.World()}) {
		const flecs::entity structure = StructureIn(*world);
		ASSERT_TRUE(structure);
		EXPECT_FALSE(FindPart(structure, kDoorAnchor)) << "the Door is still there";
		EXPECT_TRUE(structure.get<PartStates>().entries.empty()) << "the Door's entry outlived it";
	}
}

TEST_F(DoorsTest, removing_an_open_door_takes_its_sliding_panel_with_it) {
	auto [alice, bob] = JoinBesideADoor();
	alice.World().import<DoorSlideModule>();
	bob.World().import<DoorSlideModule>();
	Send(alice, {.structure = IdIn(alice), .anchor = kDoorAnchor, .open = true});
	Step(60);
	ExpectEveryWorld(alice, bob, true, "opened");
	const flecs::entity panel = Seen(alice.World()).part.lookup("panel_left");
	ASSERT_TRUE(panel) << "the Door has no panel";
	const flecs::entity_t panelId = panel.id();
	const flecs::entity_t bobPanelId = Seen(bob.World()).part.lookup("panel_left").id();

	// As a Player removes it: aimed at in Remove mode, so it is tinted, then clicked.
	alice.Connection().OwnAvatar().set<movement::ViewAngles>({.yaw = -glm::half_pi<float>()});
	SetRemoveMode(alice.World(), true);
	Step(5);
	ASSERT_EQ(aim::AimedEntity(alice.World()), Seen(alice.World()).part) << "alice isn't aiming at the Door";
	alice.Platform().buttonsDown[0] = true;
	Step();
	alice.Platform().buttonsDown[0] = false;
	Step(60);
	EXPECT_FALSE(Seen(alice.World()).part) << "the Door is still there";
	EXPECT_FALSE(alice.World().is_alive(panelId)) << "the panel outlived its Door";
	EXPECT_EQ(alice.World().count<DoorPanelSlide>(), 0) << "a slid panel outlived its Door";
	EXPECT_FALSE(bob.World().is_alive(bobPanelId)) << "bob's panel outlived its Door";
	EXPECT_EQ(bob.World().count<DoorPanelSlide>(), 0) << "a slid panel outlived its Door for bob";
}

// Each of a Door's panels slides by its own open offset, from where the prefab puts it, and back.
TEST_F(DoorsTest, opening_a_door_slides_each_panel_by_its_open_offset_and_closing_it_slides_them_back) {
	auto [alice, bob] = JoinBesideADoor();
	alice.World().import<DoorSlideModule>();
	Step();
	std::vector<std::pair<flecs::entity, glm::vec3>> panels;
	Seen(alice.World()).part.children([&](const flecs::entity child) {
		if (child.has<DoorPanel>()) {
			panels.emplace_back(child, child.get<engine::spatial::Transform>().position);
		}
	});
	ASSERT_EQ(panels.size(), 2U) << "the Door doesn't have two panels";

	const auto expectPanelsAt = [&](const float openness, const char* when) {
		for (const auto& [panel, closed] : panels) {
			const glm::vec3 want = closed + panel.get<DoorPanel>().openOffset * openness;
			const glm::vec3 at = panel.get<engine::spatial::Transform>().position;
			for (int axis = 0; axis < 3; ++axis) {
				EXPECT_NEAR(at[axis], want[axis], 1e-4F) << panel.name().c_str() << " " << when;
			}
		}
	};
	Send(alice, {.structure = IdIn(alice), .anchor = kDoorAnchor, .open = true});
	Step(60);
	expectPanelsAt(1.0F, "opened");
	EXPECT_LT(panels[0].first.get<DoorPanel>().openOffset.x * panels[1].first.get<DoorPanel>().openOffset.x, 0.0F)
		<< "the panels don't slide apart";
	Send(alice, {.structure = IdIn(alice), .anchor = kDoorAnchor, .open = false});
	Step(60);
	expectPanelsAt(0.0F, "closed");
}

} // namespace
} // namespace trillek::building
