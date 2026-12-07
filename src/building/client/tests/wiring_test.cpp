// Wiring Devices to a Computer over the wire, on the Netcode Harness: Wires replicate to every world, a Server plugs a
// wired Device into the lowest free slot and reboots its Computer, unplugging never reboots, and a refused Wire changes
// nothing.

#include <chrono>
#include <cstdint>
#include <optional>
#include <format>
#include <string>

#include <flecs.h>
#include <gtest/gtest.h>

#include "aim/aim.hpp"
#include "aim/client/aim_client_module.hpp"
#include "building/client/slots_panel.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/tests/structures_match.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/orientation.hpp"
#include "building/placing.hpp"
#include "building/server/wiring_server.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/client/focus_module.hpp"
#include "computers/computer_module.hpp"
#include "computers/focus.hpp"
#include "computers/screen.hpp"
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

// Beside alice's Spawn Point, within reach of her and of bob's.
constexpr PlaceRoot kRoot{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};

constexpr std::uint32_t kCubeLeft = 2;
constexpr std::uint32_t kCubeBack = 5;
constexpr std::uint32_t kOnlyPoint = 0;

constexpr Cell kScreenAnchor{0, 0, 1};
constexpr Cell kKeyboardAnchor{0, 1, 0};
constexpr Cell kComputerAnchor{1, 0, 0};
constexpr Cell kCubeAnchor{0, 0, -1};

class WiringTest : public netcode::NetcodeHarness {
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

	static flecs::entity DeviceIn(const flecs::world& world, const Cell anchor, const char* kind) {
		const flecs::entity structure = Structure0(world);
		const flecs::entity part = structure ? FindPart(structure, anchor) : flecs::entity{};
		return part ? part.lookup(kind) : flecs::entity{};
	}

	static NetworkId StructureId(HarnessClient& client) { return Structure0(client.World()).get<NetworkId>(); }

	static PlacePart Place(
		HarnessClient& client,
		const Face face,
		std::string type,
		const std::uint32_t orientation,
		const std::uint32_t connectionPoint
	) {
		return {
			.structure = StructureId(client),
			.anchor = {},
			.face = face,
			.type = std::move(type),
			.orientation = orientation,
			.connectionPoint = connectionPoint,
		};
	}

	static WireEnd End(HarnessClient& client, const Cell anchor) { return {.structure = StructureId(client), .anchor = anchor}; }

	// Alice joins beside a Root Part that carries a Screen, a Keyboard, a Computer and a plain cube.
	HarnessClient& JoinWithTerminalParts(const char* name, const ConditionerSettings& conditioner = {}) {
		HarnessClient& client = AddClient({.join = {.username = name}, .conditioner = conditioner});
		StepUntilAnswered(client);
		Step(30);
		const flecs::entity own = client.Connection().OwnAvatar();
		EXPECT_TRUE(SendPlaceRoot(own, kRoot));
		Step(60);
		const auto turned = OrientationFacing({0.0F, 0.0F, 1.0F}, Face::Back, 0);
		EXPECT_TRUE(turned.has_value());
		EXPECT_TRUE(SendPlacePart(own, Place(client, Face::Back, "screen", turned.value_or(0), kOnlyPoint)));
		Step(60);
		EXPECT_TRUE(SendPlacePart(own, Place(client, Face::Top, "keyboard", 0, kOnlyPoint)));
		Step(60);
		EXPECT_TRUE(SendPlacePart(own, Place(client, Face::Right, "computer", 0, kCubeLeft)));
		Step(60);
		EXPECT_TRUE(SendPlacePart(own, Place(client, Face::Front, "cube", 0, kCubeBack)));
		Step(90);
		return client;
	}

	bool Wire(HarnessClient& client, const Cell computer, const Cell device) {
		return SendPlaceWire(client.Connection().OwnAvatar(), {.a = End(client, computer), .b = End(client, device)});
	}

	bool Unwire(HarnessClient& client, const Cell a, const Cell b) {
		return SendRemoveWire(client.Connection().OwnAvatar(), {.a = End(client, a), .b = End(client, b)});
	}

	flecs::world ServerWorld() { return TheServer().World(); }

	flecs::entity Served(HarnessClient& client) {
		const NetworkId id = client.World().get<netcode::Welcome>().avatar;
		return TheServer().World().lookup(std::format("avatar_{}", id.value).c_str());
	}

	static const computers::ComputerRuntime* RuntimeOf(const flecs::world& world) {
		const flecs::entity computer = DeviceIn(world, kComputerAnchor, "computer");
		return computer ? computer.try_get<computers::ComputerRuntime>() : nullptr;
	}

	// The Slot a Wire of `world` says, for the Wire joining the Parts at `a` and `b`.
	static std::optional<std::uint8_t> WireSlot(const flecs::world& world, const Cell& a, const Cell& b) {
		const WireEntry wire = MakeWire(a, b);
		for (const WireEntry& entry : Structure0(world).get<WireList>().wires) {
			if (entry.a == wire.a && entry.b == wire.b) {
				return entry.slot;
			}
		}
		return std::nullopt;
	}

	static std::optional<std::uint32_t> SlotOf(const flecs::entity device) {
		const auto* slot = device ? device.try_get<computers::DeviceSlot>() : nullptr;
		return slot != nullptr ? std::optional{slot->slot} : std::nullopt;
	}
};

TEST_F(WiringTest, wiring_and_unwiring_under_loss_converge_and_plug_the_computer_without_a_reboot_on_unplugging) {
	HarnessClient& alice = JoinWithTerminalParts("alice", kBadNetwork);
	HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = kBadNetwork});
	StepUntilAnswered(bob);
	Step(120);
	const flecs::world serverWorld = ServerWorld();
	const flecs::entity screen = DeviceIn(serverWorld, kScreenAnchor, "screen");
	const flecs::entity keyboard = DeviceIn(serverWorld, kKeyboardAnchor, "keyboard");
	const flecs::entity computer = DeviceIn(serverWorld, kComputerAnchor, "computer");
	ASSERT_TRUE(screen && keyboard && computer);
	ASSERT_NE(RuntimeOf(serverWorld), nullptr);
	const std::uint64_t before = RuntimeOf(serverWorld)->baseCycles;

	ASSERT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
	Step(120);
	ASSERT_TRUE(Wire(alice, kKeyboardAnchor, kComputerAnchor)) << "either end order wires";
	Step(120);

	EXPECT_TRUE(screen.has<computers::WiredTo>(computer));
	EXPECT_TRUE(keyboard.has<computers::WiredTo>(computer));
	EXPECT_EQ(SlotOf(screen), 0U);
	EXPECT_EQ(SlotOf(keyboard), 1U);
	EXPECT_TRUE(screen.has<PluggedByWire>());
	ASSERT_NE(RuntimeOf(serverWorld), nullptr);
	const std::uint64_t rebooted = RuntimeOf(serverWorld)->baseCycles;
	EXPECT_LT(rebooted, before) << "plugging reboots the Computer, which starts counting its cycles again";
	for (HarnessClient* client : {&alice, &bob}) {
		ExpectStructuresMatch(serverWorld, client->World());
		EXPECT_EQ(Structure0(client->World()).get<WireList>().wires.size(), 2U);
	}

	// Unplugging frees the slot and doesn't reboot.
	ASSERT_TRUE(Unwire(alice, kScreenAnchor, kComputerAnchor));
	Step(120);
	EXPECT_FALSE(screen.has<computers::WiredTo>(computer));
	EXPECT_FALSE(SlotOf(screen));
	EXPECT_FALSE(screen.has<PluggedByWire>());
	EXPECT_GT(RuntimeOf(serverWorld)->baseCycles, rebooted) << "unplugging never reboots";
	ExpectStructuresMatch(serverWorld, bob.World());

	// The freed slot is the next one taken.
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
	Step(120);
	EXPECT_EQ(SlotOf(screen), 0U);
	EXPECT_EQ(Structure0(bob.World()).get<WireList>().wires.size(), 2U);
}

TEST_F(WiringTest, a_late_joiner_receives_the_wires) {
	HarnessClient& alice = JoinWithTerminalParts("alice");
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
	Step(90);
	HarnessClient& carol = AddClient({.join = {.username = "carol"}, .conditioner = kBadNetwork});
	StepUntilAnswered(carol);
	Step(150);
	ExpectStructuresMatch(ServerWorld(), carol.World());
	EXPECT_EQ(Structure0(carol.World()).get<WireList>().wires.size(), 1U);
}

TEST_F(WiringTest, a_refused_wire_changes_nothing) {
	HarnessClient& alice = JoinWithTerminalParts("alice");
	const flecs::world serverWorld = ServerWorld();
		const flecs::entity screen = DeviceIn(serverWorld, kScreenAnchor, "screen");
	const std::uint64_t before = RuntimeOf(serverWorld)->baseCycles;

	// A plain cube can't be wired, a Part can't be wired to itself, and nothing is sent for either.
	EXPECT_FALSE(Wire(alice, kComputerAnchor, kCubeAnchor));
	EXPECT_FALSE(Wire(alice, kComputerAnchor, kComputerAnchor));
	EXPECT_FALSE(Wire(alice, kComputerAnchor, Cell{5, 5, 5}));

	// The Server refuses what a Client sends anyway, through a stale or hostile Client.
	netcode::QueueActionCommand(
		alice.World(),
		alice.World().get<engine::fixed_step::FixedStepState>().tick,
		PlaceWire{.a = End(alice, kComputerAnchor), .b = End(alice, kCubeAnchor)}
	);
	Step(90);
	EXPECT_TRUE(Structure0(serverWorld).get<WireList>().wires.empty());

	// Wired once, a second Wire to the same Device and a repeat are refused.
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
	Step(90);
	EXPECT_FALSE(Wire(alice, kScreenAnchor, kComputerAnchor)) << "they are wired already";
	EXPECT_EQ(Structure0(serverWorld).get<WireList>().wires.size(), 1U);
	EXPECT_TRUE(screen.has<computers::WiredTo>(flecs::Wildcard));
	EXPECT_LT(RuntimeOf(serverWorld)->baseCycles, before);

	// Out of the Server's range, an unwire changes nothing.
	Served(alice).set<aim::InteractionRange>({.distance = 0.5F});
	netcode::QueueActionCommand(
		alice.World(),
		alice.World().get<engine::fixed_step::FixedStepState>().tick,
		RemoveWire{.a = End(alice, kComputerAnchor), .b = End(alice, kScreenAnchor)}
	);
	Step(90);
	EXPECT_EQ(Structure0(serverWorld).get<WireList>().wires.size(), 1U);
}

TEST_F(WiringTest, removing_a_wired_part_drops_its_wires_and_unplugs_it_without_a_reboot) {
	HarnessClient& alice = JoinWithTerminalParts("alice");
	const flecs::world serverWorld = ServerWorld();
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
	Step(60);
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kKeyboardAnchor));
	Step(90);
	const std::uint64_t running = RuntimeOf(serverWorld)->baseCycles;
	const flecs::entity keyboard = DeviceIn(serverWorld, kKeyboardAnchor, "keyboard");
	ASSERT_EQ(SlotOf(keyboard), 1U);

	EXPECT_TRUE(SendRemovePart(
		alice.Connection().OwnAvatar(), {.structure = StructureId(alice), .anchor = kScreenAnchor}
	));
	Step(120);
	EXPECT_EQ(Structure0(serverWorld).get<WireList>().wires.size(), 1U) << "the removed Part's Wire goes with it";
	EXPECT_GT(RuntimeOf(serverWorld)->baseCycles, running) << "unplugging never reboots";
	ExpectStructuresMatch(serverWorld, alice.World());

	// Removing the Computer drops its Devices' plugging.
	EXPECT_TRUE(SendRemovePart(
		alice.Connection().OwnAvatar(), {.structure = StructureId(alice), .anchor = kComputerAnchor}
	));
	Step(120);
	EXPECT_TRUE(Structure0(serverWorld).get<WireList>().wires.empty());
	EXPECT_FALSE(keyboard.has<computers::DeviceSlot>());
	EXPECT_FALSE(keyboard.has<PluggedByWire>());
	ExpectStructuresMatch(serverWorld, alice.World());
}

TEST_F(WiringTest, typing_on_a_wired_keyboard_reaches_its_screen_for_every_player) {
	HarnessClient& alice = JoinWithTerminalParts("alice", kBadNetwork);
	HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = kBadNetwork});
	StepUntilAnswered(bob);
	// The test is about typing reaching the Screen, not the Boot ROM, so the Computer echoes with no Drive: it reads
	// `type1` as its ROM (the Vidstand's), which its next boot, after the first Wire, takes.
	DeviceIn(ServerWorld(), kComputerAnchor, "computer").get_mut<computers::Computer>().rom = "roms/type1.ffi";
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
	Step(90);
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kKeyboardAnchor));
	Step(240);

	const flecs::entity own = alice.Connection().OwnAvatar();
	const flecs::entity keyboard = DeviceIn(alice.World(), kKeyboardAnchor, "keyboard");
	ASSERT_TRUE(keyboard && keyboard.has<NetworkId>());
	computers::PredictEnterFocus(own, keyboard);
	Step(60);
	ASSERT_EQ(Served(alice).target<computers::Focus>(), DeviceIn(ServerWorld(), kKeyboardAnchor, "keyboard"));
	for (const char c : std::string_view("hi")) {
		computers::SendTyping(
			alice.World(),
			{{.scancode = static_cast<std::uint16_t>(std::toupper(c)), .keycode = static_cast<std::uint8_t>(c)}}
		);
		Step(30);
	}
	Step(120);

	for (HarnessClient* client : {&alice, &bob}) {
		const flecs::entity shown = DeviceIn(client->World(), kScreenAnchor, "screen");
		ASSERT_TRUE(shown && shown.has<computers::ScreenOutput>());
		const auto& text = shown.get<computers::ScreenOutput>().text;
		EXPECT_EQ(text[0] & 0xFFU, static_cast<unsigned>('h')) << client->World().get<netcode::Welcome>().username;
		EXPECT_EQ(text[1] & 0xFFU, static_cast<unsigned>('i'));
	}
}


TEST_F(WiringTest, wires_that_arrive_together_as_in_a_loaded_save_give_each_device_its_own_slot) {
	JoinWithTerminalParts("alice");
	const flecs::world serverWorld = ServerWorld();
	// One Wire list change that wires both Devices, as loading a save does.
	Structure0(serverWorld)
		.set<WireList>({.wires = {MakeWire(kComputerAnchor, kScreenAnchor), MakeWire(kComputerAnchor, kKeyboardAnchor)}});
	Step(120);
	const auto screenSlot = SlotOf(DeviceIn(serverWorld, kScreenAnchor, "screen"));
	const auto keyboardSlot = SlotOf(DeviceIn(serverWorld, kKeyboardAnchor, "keyboard"));
	ASSERT_TRUE(screenSlot && keyboardSlot);
	EXPECT_NE(*screenSlot, *keyboardSlot);
	EXPECT_NE(RuntimeOf(serverWorld), nullptr);
}

TEST_F(WiringTest, the_same_wire_sent_twice_in_one_tick_is_made_once) {
	HarnessClient& alice = JoinWithTerminalParts("alice");
	const flecs::world serverWorld = ServerWorld();
	const auto tick = alice.World().get<engine::fixed_step::FixedStepState>().tick;
	const PlaceWire wire{.a = End(alice, kComputerAnchor), .b = End(alice, kKeyboardAnchor)};
	// Two Commands for one pair, as a double click or a lagging Client sends them.
	netcode::QueueActionCommand(alice.World(), tick, wire);
	netcode::QueueActionCommand(alice.World(), tick, wire);
	Step(120);
	EXPECT_EQ(Structure0(serverWorld).get<WireList>().wires.size(), 1U);
	EXPECT_EQ(Structure0(alice.World()).get<WireList>().wires.size(), 1U);
	ExpectStructuresMatch(serverWorld, alice.World());
}

TEST_F(WiringTest, wiring_a_wired_pair_again_in_every_order_never_breaks_the_server) {
	HarnessClient& alice = JoinWithTerminalParts("alice");
	const flecs::world serverWorld = ServerWorld();
	const auto send = [&](const bool place, const Cell computer, const Cell device, const bool computerFirst) {
		const auto tick = alice.World().get<engine::fixed_step::FixedStepState>().tick;
		const WireEnd c = End(alice, computer);
		const WireEnd d = End(alice, device);
		if (place) {
			netcode::QueueActionCommand(alice.World(), tick, PlaceWire{.a = computerFirst ? c : d, .b = computerFirst ? d : c});
		}
		else {
			netcode::QueueActionCommand(alice.World(), tick, RemoveWire{.a = computerFirst ? c : d, .b = computerFirst ? d : c});
		}
	};
	for (const Cell device : {kKeyboardAnchor, kScreenAnchor}) {
		send(true, kComputerAnchor, device, true);
		Step(30);
		send(true, kComputerAnchor, device, false); // already wired, other order
		Step(30);
		send(true, kComputerAnchor, device, true);
		send(false, kComputerAnchor, device, true);
		send(true, kComputerAnchor, device, false);
		Step(60);
		send(false, kComputerAnchor, device, false);
		send(false, kComputerAnchor, device, true);
		Step(60);
	}
	const auto* runtime = RuntimeOf(serverWorld);
	EXPECT_NE(runtime, nullptr);
	ExpectStructuresMatch(serverWorld, alice.World());
	SUCCEED() << Structure0(serverWorld).get<WireList>().wires.size();
}

TEST_F(WiringTest, unwiring_a_keyboard_that_was_typed_on_and_wiring_it_again_works) {
	HarnessClient& alice = JoinWithTerminalParts("alice");
	const flecs::world serverWorld = ServerWorld();
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
	Step(60);
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kKeyboardAnchor));
	Step(200);
	const flecs::entity own = alice.Connection().OwnAvatar();
	const flecs::entity keyboard = DeviceIn(alice.World(), kKeyboardAnchor, "keyboard");
	computers::PredictEnterFocus(own, keyboard);
	Step(30);
	computers::SendTyping(alice.World(), {{.scancode = 'H', .keycode = 'h'}});
	Step(30);
	computers::PredictLeaveFocus(own);
	Step(30);

	// Picking both ends of the wired pair again unwires it, then once more wires it.
	ASSERT_TRUE(Unwire(alice, kKeyboardAnchor, kComputerAnchor));
	Step(60);
	EXPECT_FALSE(DeviceIn(serverWorld, kKeyboardAnchor, "keyboard").has<computers::WiredTo>(flecs::Wildcard));
	ASSERT_TRUE(Wire(alice, kKeyboardAnchor, kComputerAnchor));
	Step(120);
	EXPECT_TRUE(DeviceIn(serverWorld, kKeyboardAnchor, "keyboard").has<computers::WiredTo>(flecs::Wildcard));
	computers::PredictEnterFocus(own, keyboard);
	Step(30);
	computers::SendTyping(alice.World(), {{.scancode = 'I', .keycode = 'i'}});
	Step(60);
	ExpectStructuresMatch(serverWorld, alice.World());
}

TEST_F(WiringTest, wire_mode_draws_every_wire_between_its_parts_centers_and_outside_it_nothing) {
	HarnessClient& alice = JoinWithTerminalParts("alice");
	HarnessClient& bob = AddClient({.join = {.username = "bob"}});
	StepUntilAnswered(bob);
	Step(120);
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
	Step(120);

	const flecs::world world = bob.World();
	EXPECT_TRUE(WireLines(world).empty()) << "no lines outside Wire mode";

	world.get_mut<WireMode>().active = true;
	const auto lines = WireLines(world);
	ASSERT_EQ(lines.size(), 1U);
	// Each Part's center worked out from the Structure's pose and the Part's footprint, not through PartBoxOf.
	const flecs::entity structure = Structure0(world);
	const auto& pose = structure.get<StructurePose>();
	const auto centerOf = [&](const Cell& anchor, const char* type) {
		const flecs::entity part = FindPart(structure, anchor);
		const auto entry = EntryOf(part);
		const Cell footprint =
			OrientedFootprint(FindPartPrefab(world, type).get<PartType>().footprint, entry->orientation);
		return GridToWorld(pose, PartCenter(anchor, footprint));
	};
	const glm::vec3 computer = centerOf(kComputerAnchor, "computer");
	const glm::vec3 screen = centerOf(kScreenAnchor, "screen");
	// The Wire list orders its ends, so the line runs either way.
	const bool forward = lines[0].from == computer && lines[0].to == screen;
	const bool backward = lines[0].from == screen && lines[0].to == computer;
	EXPECT_TRUE(forward || backward);

	world.get_mut<WireMode>().first = End(bob, kKeyboardAnchor);
	EXPECT_EQ(WireLines(world).size(), 2U) << "the picked end gets its line from the crosshair";
}

TEST_F(WiringTest, moving_a_device_to_a_free_slot_and_to_a_taken_one_converges_and_reboots_the_computer_once) {
	HarnessClient& alice = JoinWithTerminalParts("alice", kBadNetwork);
	HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = kBadNetwork});
	StepUntilAnswered(bob);
	Step(120);
	const flecs::world serverWorld = ServerWorld();
	const flecs::entity screen = DeviceIn(serverWorld, kScreenAnchor, "screen");
	const flecs::entity keyboard = DeviceIn(serverWorld, kKeyboardAnchor, "keyboard");
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
	Step(90);
	ASSERT_TRUE(Wire(alice, kComputerAnchor, kKeyboardAnchor));
	Step(120);
	ASSERT_EQ(SlotOf(screen), 0U);
	ASSERT_EQ(SlotOf(keyboard), 1U);

	const auto move = [&](const Cell anchor, const std::uint8_t slot) {
		return SendMoveDeviceSlot(
			alice.Connection().OwnAvatar(), {.structure = StructureId(alice), .anchor = anchor, .slot = slot}
		);
	};
	// How many times the Computer started over in the next `ticks` Ticks: its cycle count falls back each time.
	const auto reboots = [&](const int ticks) {
		int count = 0;
		std::uint64_t last = RuntimeOf(serverWorld)->baseCycles;
		for (int i = 0; i < ticks; ++i) {
			Step(1);
			const auto* runtime = RuntimeOf(serverWorld);
			const std::uint64_t now = runtime != nullptr ? runtime->baseCycles : 0;
			count += now < last ? 1 : 0;
			last = now;
		}
		return count;
	};
	const auto expectSlots = [&](const std::uint8_t screenSlot, const std::uint8_t keyboardSlot) {
		EXPECT_EQ(SlotOf(screen), screenSlot);
		EXPECT_EQ(SlotOf(keyboard), keyboardSlot);
		for (const flecs::world& world : {serverWorld, alice.World(), bob.World()}) {
			EXPECT_EQ(WireSlot(world, kComputerAnchor, kScreenAnchor), screenSlot);
			EXPECT_EQ(WireSlot(world, kComputerAnchor, kKeyboardAnchor), keyboardSlot);
		}
		ExpectStructuresMatch(serverWorld, alice.World());
		ExpectStructuresMatch(serverWorld, bob.World());
	};

	// To a free Slot.
	ASSERT_TRUE(move(kKeyboardAnchor, 3));
	EXPECT_EQ(reboots(150), 1);
	expectSlots(0, 3);

	// To a taken one: the two swap, with one reboot.
	ASSERT_TRUE(move(kScreenAnchor, 3));
	EXPECT_EQ(reboots(150), 1);
	expectSlots(3, 0);
}

TEST_F(WiringTest, finishing_a_wire_into_a_slot_plugs_it_there_and_refuses_what_a_slot_may_not_hold) {
	HarnessClient& alice = JoinWithTerminalParts("alice", kBadNetwork);
	HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = kBadNetwork});
	StepUntilAnswered(bob);
	const flecs::world serverWorld = ServerWorld();
	const flecs::entity screen = DeviceIn(serverWorld, kScreenAnchor, "screen");
	const flecs::entity keyboard = DeviceIn(serverWorld, kKeyboardAnchor, "keyboard");
	const auto wireInto = [&](const Cell computer, const Cell device, const std::uint8_t slot) {
		return SendPlaceWire(
			alice.Connection().OwnAvatar(),
			{.a = End(alice, computer), .b = End(alice, device), .slot = slot}
		);
	};

	ASSERT_TRUE(wireInto(kComputerAnchor, kScreenAnchor, 4));
	Step(120);
	EXPECT_EQ(SlotOf(screen), 4U);
	EXPECT_EQ(WireSlot(bob.World(), kComputerAnchor, kScreenAnchor), 4U);

	// A taken Slot: the Wire that was there goes, and its Device unplugs.
	ASSERT_TRUE(wireInto(kKeyboardAnchor, kComputerAnchor, 4));
	Step(120);
	EXPECT_EQ(SlotOf(keyboard), 4U);
	EXPECT_FALSE(SlotOf(screen));
	EXPECT_FALSE(screen.has<computers::WiredTo>(flecs::Wildcard));
	for (const flecs::world& world : {serverWorld, alice.World(), bob.World()}) {
		EXPECT_EQ(Structure0(world).get<WireList>().wires.size(), 1U);
		EXPECT_EQ(WireSlot(world, kComputerAnchor, kKeyboardAnchor), 4U);
	}
	ExpectStructuresMatch(serverWorld, bob.World());

	// Refused: a Slot out of range, a pair that is no Computer and Device, and a Slot a bundled Device holds (a computer_small
	// carries a Screen in Slot 5).
	EXPECT_FALSE(wireInto(kComputerAnchor, kScreenAnchor, 32));
	EXPECT_FALSE(wireInto(kScreenAnchor, kKeyboardAnchor, 2));
	// On top of the plain cube, bottom down.
	const auto turned = OrientationFacing({0.0F, -1.0F, 0.0F}, Face::Top, 0);
	ASSERT_TRUE(turned.has_value());
	PlacePart onCube = Place(alice, Face::Top, "computer_small", turned.value_or(0), kOnlyPoint);
	onCube.anchor = kCubeAnchor;
	EXPECT_TRUE(SendPlacePart(alice.Connection().OwnAvatar(), onCube));
	Step(120);
	Cell small{};
	for (const PartEntry& entry : Structure0(alice.World()).get<PartList>().parts) {
		if (entry.type == "computer_small") {
			small = entry.anchor;
		}
	}
	ASSERT_NE(FindPart(Structure0(alice.World()), small), flecs::entity{});
	EXPECT_FALSE(wireInto(small, kScreenAnchor, 5));
	EXPECT_TRUE(wireInto(small, kScreenAnchor, 6));
	Step(120);
	EXPECT_EQ(SlotOf(screen), 6U);
	ExpectStructuresMatch(serverWorld, alice.World());
}


// Picking a Wire up from a Computer with a number key, as UpdateWireMode does with the Aim on the Computer.
class PickUpTest : public WiringTest {
protected:
	static WireMode& Mode(HarnessClient& client) { return client.World().get_mut<WireMode>(); }

	static void PressKey(HarnessClient& client, const std::uint8_t slot, const Cell& aimed) {
		PressWireSlot(client.Connection().OwnAvatar(), Mode(client), slot, End(client, aimed));
	}

	static bool NothingQueued(HarnessClient& client) {
		return client.World().get<netcode::OutgoingCommands>().actions.empty();
	}

	// How many times the Computer started over in the next `ticks` Ticks.
	int Reboots(const int ticks) {
		const flecs::world serverWorld = ServerWorld();
		int count = 0;
		std::uint64_t last = RuntimeOf(serverWorld)->baseCycles;
		for (int i = 0; i < ticks; ++i) {
			Step(1);
			const auto* runtime = RuntimeOf(serverWorld);
			const std::uint64_t now = runtime != nullptr ? runtime->baseCycles : 0;
			count += now < last ? 1 : 0;
			last = now;
		}
		return count;
	}

	// Alice (and bob) with the Screen in Slot 0 and the Keyboard in Slot 1.
	HarnessClient& JoinWired(HarnessClient*& bob) {
		HarnessClient& alice = JoinWithTerminalParts("alice", kBadNetwork);
		bob = &AddClient({.join = {.username = "bob"}, .conditioner = kBadNetwork});
		StepUntilAnswered(*bob);
		Step(120);
		EXPECT_TRUE(Wire(alice, kComputerAnchor, kScreenAnchor));
		Step(90);
		EXPECT_TRUE(Wire(alice, kComputerAnchor, kKeyboardAnchor));
		Step(120);
		return alice;
	}
};

TEST_F(PickUpTest, a_number_key_on_a_computer_unplugs_without_a_reboot_and_the_device_in_hand_plugs_into_another_slot) {
	HarnessClient* bob = nullptr;
	HarnessClient& alice = JoinWired(bob);
	const flecs::world serverWorld = ServerWorld();
	const flecs::entity keyboard = DeviceIn(serverWorld, kKeyboardAnchor, "keyboard");
	ASSERT_EQ(SlotOf(keyboard), 1U);
	Mode(alice).active = true;

	PressKey(alice, 1, kComputerAnchor);
	ASSERT_TRUE(Mode(alice).first.has_value());
	EXPECT_EQ(*Mode(alice).first, End(alice, kKeyboardAnchor));
	EXPECT_EQ(Reboots(150), 0);
	for (const flecs::world& world : {serverWorld, alice.World(), bob->World()}) {
		EXPECT_FALSE(WireSlot(world, kComputerAnchor, kKeyboardAnchor).has_value());
		EXPECT_EQ(WireSlot(world, kComputerAnchor, kScreenAnchor), 0U);
	}
	EXPECT_FALSE(keyboard.has<computers::WiredTo>(flecs::Wildcard));
	EXPECT_TRUE(Mode(alice).first.has_value()) << "still in hand";

	PressKey(alice, 6, kComputerAnchor);
	EXPECT_FALSE(Mode(alice).first.has_value());
	Step(150);
	EXPECT_EQ(SlotOf(keyboard), 6U);
	for (const flecs::world& world : {serverWorld, alice.World(), bob->World()}) {
		EXPECT_EQ(WireSlot(world, kComputerAnchor, kKeyboardAnchor), 6U);
	}
	ExpectStructuresMatch(serverWorld, bob->World());
}

TEST_F(PickUpTest, a_wire_comes_up_from_a_computer_in_reach_though_its_device_is_out_of_reach) {
	HarnessClient* bob = nullptr;
	HarnessClient& alice = JoinWired(bob);
	const flecs::entity avatar = alice.Connection().OwnAvatar();
	const auto computerBox = PartBoxOf(FindPart(Structure0(alice.World()), kComputerAnchor));
	ASSERT_TRUE(computerBox.has_value());
	// The eye inside the Computer's box and a reach that stops short of the Keyboard a Cell away.
	auto& range = avatar.get_mut<aim::InteractionRange>();
	range.distance = 0.2F;
	avatar.get_mut<engine::spatial::Transform>().position = computerBox->center - glm::vec3{0.0F, range.eyeHeight, 0.0F};
	Mode(alice).active = true;

	PressKey(alice, 1, kComputerAnchor);

	EXPECT_FALSE(NothingQueued(alice)) << "the Keyboard's distance was checked, not the Computer's";
	ASSERT_TRUE(Mode(alice).first.has_value());
	EXPECT_EQ(*Mode(alice).first, End(alice, kKeyboardAnchor));
}

TEST_F(PickUpTest, finishing_into_a_taken_slot_leaves_the_displaced_device_in_hand) {
	HarnessClient* bob = nullptr;
	HarnessClient& alice = JoinWired(bob);
	const flecs::world serverWorld = ServerWorld();
	const flecs::entity screen = DeviceIn(serverWorld, kScreenAnchor, "screen");
	const flecs::entity keyboard = DeviceIn(serverWorld, kKeyboardAnchor, "keyboard");
	Mode(alice).active = true;

	// Take the Keyboard off, then plug it into the Screen's Slot 0.
	PressKey(alice, 1, kComputerAnchor);
	Step(90);
	PressKey(alice, 0, kComputerAnchor);
	ASSERT_TRUE(Mode(alice).first.has_value());
	EXPECT_EQ(*Mode(alice).first, End(alice, kScreenAnchor));
	Step(150);
	EXPECT_EQ(SlotOf(keyboard), 0U);
	EXPECT_FALSE(SlotOf(screen).has_value());
	for (const flecs::world& world : {serverWorld, alice.World(), bob->World()}) {
		EXPECT_EQ(WireSlot(world, kComputerAnchor, kKeyboardAnchor), 0U);
		EXPECT_FALSE(WireSlot(world, kComputerAnchor, kScreenAnchor).has_value());
	}
}

TEST_F(PickUpTest, a_bundled_device_or_an_empty_slot_cant_be_picked_up) {
	HarnessClient* bob = nullptr;
	HarnessClient& alice = JoinWired(bob);
	Mode(alice).active = true;
	// A computer_small on top of the plain cube, bottom down, bundles a Screen in Slot 5.
	const auto turned = OrientationFacing({0.0F, -1.0F, 0.0F}, Face::Top, 0);
	ASSERT_TRUE(turned.has_value());
	PlacePart onCube = Place(alice, Face::Top, "computer_small", turned.value_or(0), kOnlyPoint);
	onCube.anchor = kCubeAnchor;
	ASSERT_TRUE(SendPlacePart(alice.Connection().OwnAvatar(), onCube));
	Step(120);
	Cell small{};
	for (const PartEntry& entry : Structure0(alice.World()).get<PartList>().parts) {
		if (entry.type == "computer_small") {
			small = entry.anchor;
		}
	}
	ASSERT_NE(FindPart(Structure0(alice.World()), small), flecs::entity{});

	PressKey(alice, 5, small);
	EXPECT_FALSE(Mode(alice).first.has_value());
	EXPECT_TRUE(NothingQueued(alice));
	PressKey(alice, 9, kComputerAnchor);
	EXPECT_FALSE(Mode(alice).first.has_value());
	EXPECT_TRUE(NothingQueued(alice));
}

TEST_F(PickUpTest, escape_and_leaving_wire_mode_drop_a_held_wire_and_send_nothing) {
	HarnessClient* bob = nullptr;
	HarnessClient& alice = JoinWired(bob);
	Mode(alice).active = true;
	PressKey(alice, 1, kComputerAnchor);
	ASSERT_TRUE(Mode(alice).first.has_value());
	Step(90);
	ASSERT_TRUE(NothingQueued(alice));

	alice.Platform().keysDown = {engine::input::KeyCode::Escape};
	Step();
	alice.Platform().keysDown = {};
	EXPECT_FALSE(Mode(alice).first.has_value());
	EXPECT_TRUE(Mode(alice).active) << "the first Escape only drops the Wire";
	EXPECT_TRUE(NothingQueued(alice));

	PressKey(alice, 1, kComputerAnchor);
	EXPECT_FALSE(Mode(alice).first.has_value()) << "its slot is empty now";
	Mode(alice).first = End(alice, kKeyboardAnchor);
	SetWireMode(alice.World(), false);
	EXPECT_FALSE(Mode(alice).first.has_value());
	Step(30);
	EXPECT_TRUE(NothingQueued(alice));
	for (const flecs::world& world : {ServerWorld(), alice.World(), bob->World()}) {
		EXPECT_FALSE(WireSlot(world, kComputerAnchor, kKeyboardAnchor).has_value());
		EXPECT_EQ(WireSlot(world, kComputerAnchor, kScreenAnchor), 0U);
	}
}

TEST_F(PickUpTest, picking_both_ends_of_a_computer_device_wire_keeps_it_but_a_device_to_device_wire_still_goes) {
	HarnessClient* bob = nullptr;
	HarnessClient& alice = JoinWired(bob);
	const flecs::entity avatar = alice.Connection().OwnAvatar();
	ASSERT_TRUE(Wire(alice, kScreenAnchor, kKeyboardAnchor));
	Step(120);
	ASSERT_EQ(Structure0(ServerWorld()).get<WireList>().wires.size(), 3U);

	EXPECT_FALSE(CompleteWire(avatar, End(alice, kComputerAnchor), End(alice, kScreenAnchor), true));
	EXPECT_FALSE(CompleteWire(avatar, End(alice, kKeyboardAnchor), End(alice, kComputerAnchor), true));
	EXPECT_TRUE(NothingQueued(alice));
	Step(60);
	EXPECT_EQ(Structure0(ServerWorld()).get<WireList>().wires.size(), 3U);

	EXPECT_TRUE(CompleteWire(avatar, End(alice, kScreenAnchor), End(alice, kKeyboardAnchor), true));
	Step(150);
	for (const flecs::world& world : {ServerWorld(), alice.World(), bob->World()}) {
		EXPECT_EQ(Structure0(world).get<WireList>().wires.size(), 2U);
	}
}


TEST_F(PickUpTest, the_slots_panel_shows_for_a_wired_device_a_computer_and_a_valid_pair_and_lists_the_slots) {
	HarnessClient* bob = nullptr;
	HarnessClient& alice = JoinWired(bob);
	const flecs::world world = alice.World();
	const flecs::entity avatar = alice.Connection().OwnAvatar();
	const flecs::entity structure = Structure0(world);
	const auto aimAt = [&](const std::optional<Cell> anchor) {
		world.get_mut<aim::Aim>().entity = anchor ? FindPart(structure, *anchor).id() : 0;
	};

	aimAt(kKeyboardAnchor);
	EXPECT_FALSE(SlotsPanelTargetFor(avatar).has_value()) << "outside Wire mode";
	world.get_mut<WireMode>().active = true;
	aimAt(std::nullopt);
	EXPECT_FALSE(SlotsPanelTargetFor(avatar).has_value());
	aimAt(kCubeAnchor);
	EXPECT_FALSE(SlotsPanelTargetFor(avatar).has_value()) << "a plain block";

	aimAt(kKeyboardAnchor);
	auto target = SlotsPanelTargetFor(avatar);
	ASSERT_TRUE(target.has_value());
	EXPECT_EQ(target->computer, kComputerAnchor);
	EXPECT_EQ(target->device, kKeyboardAnchor);
	const SlotsPanel panel = SlotsPanelOf(target->structure, target->computer, target->device);
	EXPECT_EQ(panel.lines[0], "0: screen");
	EXPECT_EQ(panel.lines[1], "1: keyboard");
	EXPECT_EQ(panel.lines[2], "2: free");
	EXPECT_EQ(panel.lines[9], "9: free");
	EXPECT_EQ(panel.aimed, 1U);
	EXPECT_EQ(panel.beyond, 0U);
	const std::string text = SlotsPanelText(panel);
	EXPECT_NE(text.find("\n> 1: keyboard\n"), std::string::npos);
	EXPECT_EQ(text.find("Slots 10+"), std::string::npos);

	aimAt(kComputerAnchor);
	target = SlotsPanelTargetFor(avatar);
	ASSERT_TRUE(target.has_value());
	EXPECT_EQ(target->computer, kComputerAnchor);
	EXPECT_FALSE(target->device.has_value());

	// Unplug the Keyboard: aimed alone it shows nothing, but with the Computer picked it is a valid pair.
	ASSERT_TRUE(Unwire(alice, kComputerAnchor, kKeyboardAnchor));
	Step(120);
	aimAt(kKeyboardAnchor);
	EXPECT_FALSE(SlotsPanelTargetFor(avatar).has_value());
	auto& mode = world.get_mut<WireMode>();
	mode.active = true;
	mode.first = End(alice, kComputerAnchor);
	target = SlotsPanelTargetFor(avatar);
	ASSERT_TRUE(target.has_value());
	EXPECT_EQ(target->computer, kComputerAnchor);
	aimAt(kCubeAnchor);
	EXPECT_FALSE(SlotsPanelTargetFor(avatar).has_value()) << "not a pair";
	mode.first.reset();

	// A Device in Slot 12 isn't listed but counted.
	ASSERT_TRUE(SendPlaceWire(avatar, {.a = End(alice, kComputerAnchor), .b = End(alice, kKeyboardAnchor), .slot = 12}));
	Step(120);
	const SlotsPanel beyond = SlotsPanelOf(structure, kComputerAnchor, std::nullopt);
	EXPECT_EQ(beyond.beyond, 1U);
	EXPECT_EQ(beyond.lines[1], "1: free");
	EXPECT_FALSE(beyond.aimed.has_value());
	EXPECT_TRUE(SlotsPanelText(beyond).ends_with("\n+1 in Slots 10+"));
}

} // namespace
} // namespace trillek::building
