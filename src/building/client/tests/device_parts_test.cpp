// Device Parts over the wire, on the Netcode Harness: a Screen or Keyboard Part's Device has the same Network Id in
// every world, including a late joiner's, and its binding goes with the Part; a Computer runs only on the Server; E on
// a Keyboard Part enters Focus within the Server's range check, and removing the Keyboard ends the Focus.

#include <chrono>
#include <cstdint>
#include <format>
#include <string>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "aim/aim.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/tests/structures_match.hpp"
#include "building/orientation.hpp"
#include "building/placing.hpp"
#include "building/structure.hpp"
#include "computers/client/focus_module.hpp"
#include "computers/focus.hpp"
#include "computers/keyboard.hpp"
#include "computers/screen.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/ecs/registration.hpp"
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

// Beside alice's Spawn Point, (-8, 0, -3), within reach of her and of bob's, (-8, 0, -1).
constexpr PlaceRoot kRoot{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};

// Each Device Part type has the one Connection Point it is placed by: the Computer's, as a cube's, are top, bottom, left,
// right, front, back; the Screen's is its back; the Keyboard's its bottom.
constexpr std::uint32_t kCubeLeft = 2;
constexpr std::uint32_t kOnlyPoint = 0;

constexpr Cell kScreenAnchor{0, 0, 1};
constexpr Cell kKeyboardAnchor{0, 1, 0};
constexpr Cell kComputerAnchor{1, 0, 0};

class DevicePartsTest : public netcode::NetcodeHarness {
protected:
	static flecs::entity Structure0(const flecs::world& world) {
		flecs::entity found;
		world.each(world.id<Structure>(), [&](const flecs::entity structure) {
			if (!structure.has(flecs::Prefab)) {
				found = structure;
			}
		});
		return found;
	}

	// The Device `kind` inside the Part anchored at `anchor` of the only Structure in `world`, or a null entity.
	static flecs::entity DeviceIn(const flecs::world& world, const Cell anchor, const char* kind) {
		const flecs::entity structure = Structure0(world);
		const flecs::entity part = structure ? FindPart(structure, anchor) : flecs::entity{};
		return part ? part.lookup(kind) : flecs::entity{};
	}

	// The Part of type `type` placed by `client` on `face` of the Part anchored at `onAnchor`.
	static PlacePart Place(
		HarnessClient& client,
		const Cell onAnchor,
		const Face face,
		std::string type,
		const std::uint32_t orientation,
		const std::uint32_t connectionPoint
	) {
		const flecs::entity structure = Structure0(client.World());
		EXPECT_TRUE(structure) << "the Client holds no Structure";
		return {
			.structure = structure ? structure.get<NetworkId>() : NetworkId{},
			.anchor = onAnchor,
			.face = face,
			.type = std::move(type),
			.orientation = orientation,
			.connectionPoint = connectionPoint,
		};
	}

	static PlacePart PlaceScreen(HarnessClient& client) {
		const auto turned = OrientationFacing({0.0F, 0.0F, 1.0F}, Face::Back, 0);
		EXPECT_TRUE(turned.has_value());
		return Place(client, {}, Face::Back, "screen", turned.value_or(0), kOnlyPoint);
	}

	static PlacePart PlaceKeyboard(HarnessClient& client) { return Place(client, {}, Face::Top, "keyboard", 0, kOnlyPoint); }

	static PlacePart PlaceComputer(HarnessClient& client) {
		return Place(client, {}, Face::Right, "computer", 0, kCubeLeft);
	}

	flecs::entity Served(HarnessClient& client) {
		const NetworkId id = client.World().get<netcode::Welcome>().avatar;
		return TheServer().World().lookup(std::format("avatar_{}", id.value).c_str());
	}

	HarnessClient& JoinBesideARoot(const char* name, const ConditionerSettings& conditioner = {}) {
		HarnessClient& client = AddClient({.join = {.username = name}, .conditioner = conditioner});
		StepUntilAnswered(client);
		Step(30);
		EXPECT_TRUE(SendPlaceRoot(client.Connection().OwnAvatar(), kRoot));
		Step(60);
		return client;
	}
};

TEST_F(DevicePartsTest, a_screen_part_binds_its_device_everywhere_including_a_late_joiner_and_removal_forgets_it) {
	HarnessClient& alice = JoinBesideARoot("alice", kBadNetwork);
	HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = kBadNetwork});
	StepUntilAnswered(bob);
	const auto checked = CheckPlacePart(alice.Connection().OwnAvatar(), PlaceScreen(alice));
	ASSERT_TRUE(checked.has_value()) << checked.error();
	ASSERT_TRUE(SendPlacePart(alice.Connection().OwnAvatar(), PlaceScreen(alice)));
	Step(120);

	const flecs::entity served = DeviceIn(TheServer().World(), kScreenAnchor, "screen");
	ASSERT_TRUE(served && served.has<computers::ScreenOutput>()) << "the Server built no Screen Device";
	ASSERT_TRUE(served.has<NetworkId>()) << "the Server didn't bind the Screen Device";
	const NetworkId id = served.get<NetworkId>();
	for (HarnessClient* client : {&alice, &bob}) {
		const flecs::entity shown = netcode::FindReplicated(client->World(), id);
		ASSERT_TRUE(shown) << "a Client holds no Screen under that Network Id";
		EXPECT_EQ(shown, DeviceIn(client->World(), kScreenAnchor, "screen"));
		EXPECT_TRUE(shown.has<computers::ScreenOutput>());
	}

	HarnessClient& carol = AddClient({.join = {.username = "carol"}, .conditioner = kBadNetwork});
	StepUntilAnswered(carol);
	Step(120);
	const flecs::entity late = netcode::FindReplicated(carol.World(), id);
	ASSERT_TRUE(late) << "the late joiner never got the Screen's binding";
	EXPECT_EQ(late, DeviceIn(carol.World(), kScreenAnchor, "screen"));
	ExpectStructuresMatch(TheServer().World(), carol.World());

	// Removing the Part forgets the binding, so no world keeps the id.
	const PlacePart screen = PlaceScreen(alice);
	EXPECT_TRUE(SendRemovePart(alice.Connection().OwnAvatar(), {.structure = screen.structure, .anchor = kScreenAnchor}));
	Step(120);
	EXPECT_FALSE(DeviceIn(TheServer().World(), kScreenAnchor, "screen"));
	for (HarnessClient* client : {&alice, &bob, &carol}) {
		EXPECT_FALSE(netcode::FindReplicated(client->World(), id));
	}
	ExpectStructuresMatch(TheServer().World(), bob.World());
}

TEST_F(DevicePartsTest, a_computer_part_runs_only_on_the_server_and_removing_it_drops_its_state) {
	HarnessClient& alice = JoinBesideARoot("alice");
	const auto runningOnServer = [this] { return TheServer().World().query_builder().with<computers::ComputerRuntime>().build().count(); };
	const int inTheHangar = runningOnServer();
	ASSERT_TRUE(SendPlacePart(alice.Connection().OwnAvatar(), PlaceComputer(alice)));
	Step(90);

	const flecs::entity served = DeviceIn(TheServer().World(), kComputerAnchor, "computer");
	ASSERT_TRUE(served);
	EXPECT_TRUE(served.has<computers::ComputerRuntime>()) << "a placed Computer boots at once";
	EXPECT_EQ(runningOnServer(), inTheHangar + 1);
	// The Client never registers ComputerRuntime, the Server's alone: no Computer can run there.
	EXPECT_FALSE(engine::ecs::IsRegistered<computers::ComputerRuntime>(alice.World()));
	EXPECT_FALSE(served.has<NetworkId>()) << "the Computer entity gets no Network Id";

	const PlacePart computer = PlaceComputer(alice);
	EXPECT_TRUE(SendRemovePart(alice.Connection().OwnAvatar(), {.structure = computer.structure, .anchor = kComputerAnchor}));
	Step(90);
	EXPECT_EQ(runningOnServer(), inTheHangar) << "the removed Computer is still running";
}

TEST_F(DevicePartsTest, enter_focus_on_a_keyboard_part_is_accepted_in_range_and_rejected_out_of_it) {
	HarnessClient& alice = JoinBesideARoot("alice");
	const flecs::entity own = alice.Connection().OwnAvatar();
	ASSERT_TRUE(SendPlacePart(own, PlaceKeyboard(alice)));
	Step(90);
	const flecs::entity keyboard = DeviceIn(alice.World(), kKeyboardAnchor, "keyboard");
	ASSERT_TRUE(keyboard && keyboard.has<NetworkId>()) << "the Client holds no bound Keyboard";

	computers::PredictEnterFocus(own, keyboard);
	Step(60);
	EXPECT_EQ(Served(alice).target<computers::Focus>(), DeviceIn(TheServer().World(), kKeyboardAnchor, "keyboard"));
	EXPECT_EQ(Served(alice).get<computers::ServerFocus>().keyboard, keyboard.get<NetworkId>());

	// A shorter range on the Server, so it measures the Keyboard Part's Cell out of reach.
	computers::PredictLeaveFocus(own);
	Step(60);
	Served(alice).set<aim::InteractionRange>({.distance = 0.5F});
	computers::PredictEnterFocus(own, keyboard);
	Step(60);
	EXPECT_FALSE(Served(alice).target<computers::Focus>());
	EXPECT_FALSE(own.target<computers::Focus>());
}

TEST_F(DevicePartsTest, removing_a_keyboard_part_ends_the_focus_on_it) {
	HarnessClient& alice = JoinBesideARoot("alice");
	const flecs::entity own = alice.Connection().OwnAvatar();
	ASSERT_TRUE(SendPlacePart(own, PlaceKeyboard(alice)));
	Step(90);
	const flecs::entity keyboard = DeviceIn(alice.World(), kKeyboardAnchor, "keyboard");
	ASSERT_TRUE(keyboard);
	computers::PredictEnterFocus(own, keyboard);
	Step(60);
	ASSERT_TRUE(Served(alice).target<computers::Focus>());

	const PlacePart part = PlaceKeyboard(alice);
	EXPECT_TRUE(SendRemovePart(own, {.structure = part.structure, .anchor = kKeyboardAnchor}));
	Step(120);

	EXPECT_FALSE(Served(alice).target<computers::Focus>());
	EXPECT_EQ(Served(alice).get<computers::ServerFocus>().keyboard, NetworkId{});
	EXPECT_FALSE(own.target<computers::Focus>());
}

} // namespace
} // namespace trillek::building
