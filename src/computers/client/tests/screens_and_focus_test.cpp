// Screens and Focus over the wire, on the Netcode Harness: Computers run only on the Server and every Client shows its
// Screens, Focus is entered at once on the Client while the Server has the final word, and keystrokes reach the
// Server's Computer exactly once and in order.

#include <cctype>
#include <chrono>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "aim/aim.hpp"
#include "building/client/tests/place_terminal.hpp"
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
#include "netcode/in_memory_transport.hpp"
#include "netcode/netcode_module.hpp"

namespace trillek::computers {
namespace {

using aim::InteractionRange;
using netcode::ConditionerSettings;
using netcode::HarnessClient;
using netcode::NetworkId;
using std::chrono_literals::operator""ms;

// A connection bad enough that Commands and Stream messages are held back for several Frames, and Snapshot messages
// lost.
const ConditionerSettings kBadNetwork{.lag = 50ms, .jitter = 20ms, .lossPercent = 10.0F};

// Beside alice's Spawn Point, (-8, 0, -3), and bob's, (-8, 0, -1): each Player's own terminal is within reach of them.
constexpr building::PlaceRoot kAliceRoot{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};
constexpr building::PlaceRoot kBobRoot{.position = {-6.5F, 0.0F, -1.0F}, .yaw = 0.0F};

// type1.asm, on a Vidstand, echoes each printable keycode at its cursor, which starts at row 0, column 0.
class ScreensAndFocus : public netcode::NetcodeHarness {
protected:
	// Builds `client`'s terminal through Commands; the Network Id of its Structure.
	NetworkId Build(HarnessClient& client, const building::PlaceRoot& root) {
		return building::PlaceTerminal(client, root, [this](const int frames) { Step(frames); });
	}

	static flecs::entity KeyboardOf(const flecs::world& world, const NetworkId terminal) {
		return building::TerminalDevice(world, terminal, "keyboard");
	}

	static flecs::entity ScreenOf(const flecs::world& world, const NetworkId terminal) {
		return building::TerminalDevice(world, terminal, "screen");
	}

	// The Server's copy of `client`'s own Avatar.
	flecs::entity Served(HarnessClient& client) {
		const NetworkId id = client.World().get<netcode::Welcome>().avatar;
		return TheServer().World().lookup(std::format("avatar_{}", id.value).c_str());
	}

	// Gives the Server's copy of `client`'s Avatar an Interaction Range long enough for every Keyboard in the hangar
	// from where it spawned, so the tests can enter Focus without walking there.
	void LengthenServedInteractionRange(HarnessClient& client) {
		Served(client).set<InteractionRange>({.distance = 100.0F});
		Step(30);
	}

	static flecs::entity FocusTarget(const flecs::entity avatar) { return avatar.target<Focus>(); }

	static std::vector<Keystroke> Keystrokes(const std::string_view text) {
		std::vector<Keystroke> keystrokes;
		for (const char c : text) {
			keystrokes.push_back({
				.scancode = static_cast<std::uint16_t>(std::toupper(static_cast<unsigned char>(c))),
				.keycode = static_cast<std::uint8_t>(c),
			});
		}
		return keystrokes;
	}

	// The glyphs of the first `count` cells of `screen`'s row 0.
	static std::string FirstRow(const flecs::entity screen, const std::size_t count) {
		std::string row;
		const auto& output = screen.get<ScreenOutput>();
		for (std::size_t i = 0; i < count; ++i) {
			row.push_back(static_cast<char>(output.text[i] & 0xFFU));
		}
		return row;
	}

	static std::uint64_t TickOf(const flecs::world& world) {
		return world.get<engine::fixed_step::FixedStepState>().tick;
	}
};

TEST_F(ScreensAndFocus, the_client_runs_no_computer_and_shows_the_servers_screens) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);
	Step(30);
	EXPECT_FALSE(TheServer().World().query_builder().with<ComputerRuntime>().build().is_true())
		<< "the hangar starts with no terminals";
	const NetworkId terminal = Build(client, kAliceRoot);

	// The Client never registers ComputerRuntime, the Server's alone: no Computer can run there.
	EXPECT_FALSE(engine::ecs::IsRegistered<ComputerRuntime>(client.World()));
	EXPECT_TRUE(TheServer().World().query_builder().with<ComputerRuntime>().build().is_true());
	const flecs::entity shown = ScreenOf(client.World(), terminal);
	ASSERT_TRUE(shown && shown.has<ScreenOutput>());
	EXPECT_TRUE(shown.get<ScreenOutput>().driven) << "the terminal came up with its Screen wired";
}

TEST_F(ScreensAndFocus, a_screen_matches_on_two_clients_under_loss) {
	HarnessClient& alice = AddClient({.join = {.username = "alice"}, .conditioner = kBadNetwork});
	HarnessClient& bob = AddClient({.join = {.username = "bob"}, .conditioner = kBadNetwork});
	StepUntilAnswered(alice);
	StepUntilAnswered(bob);
	const NetworkId aliceStand = Build(alice, kAliceRoot);
	const NetworkId bobStand = Build(bob, kBobRoot);
	Step(120);
	LengthenServedInteractionRange(alice);

	// Alice types over the wire while the Screens keep changing (the cursor blinks) and bob watches.
	PredictEnterFocus(alice.Connection().OwnAvatar(), KeyboardOf(alice.World(), aliceStand));
	for (const char c : std::string_view("over the wire")) {
		SendTyping(alice.World(), Keystrokes(std::string(1, c)));
		Step(3);
	}
	Step(60);
	// Holding the Server still lets every Stream message in flight arrive, so both Clients must show exactly its
	// Screens.
	TheServer().World().add<engine::scene::Paused>();
	Step(60);

	for (const NetworkId stand : {aliceStand, bobStand}) {
		const ScreenOutput& served = ScreenOf(TheServer().World(), stand).get<ScreenOutput>();
		for (HarnessClient* client : {&alice, &bob}) {
			const flecs::entity shown = ScreenOf(client->World(), stand);
			ASSERT_TRUE(shown && shown.has<ScreenOutput>()) << stand.value;
			EXPECT_TRUE(shown.get<ScreenOutput>() == served)
				<< stand.value << " on " << client->World().get<netcode::Welcome>().username;
		}
	}
	EXPECT_EQ(FirstRow(ScreenOf(bob.World(), aliceStand), 13), "over the wire");
}

TEST_F(ScreensAndFocus, an_out_of_range_enter_focus_is_rejected_and_the_client_leaves_focus) {
	HarnessClient& client = AddClient({.conditioner = kBadNetwork});
	StepUntilAnswered(client);
	const NetworkId terminal = Build(client, kAliceRoot);
	LengthenServedInteractionRange(client);
	// The Server measures a shorter Interaction Range than the Client, so the Client believes the Keyboard in range
	// and the Server doesn't, as when the two disagree on where the Avatar stands.
	Served(client).set<InteractionRange>({.distance = 0.5F});

	const flecs::entity own = client.Connection().OwnAvatar();
	const flecs::entity keyboard = KeyboardOf(client.World(), terminal);
	PredictEnterFocus(own, keyboard);
	Step();
	EXPECT_EQ(FocusTarget(own), keyboard) << "Focus is entered at once";

	Step(60);

	EXPECT_FALSE(FocusTarget(own)) << "the rejection took the Client out of Focus";
	EXPECT_FALSE(FocusTarget(Served(client)));
	EXPECT_EQ(Served(client).get<ServerFocus>().keyboard, NetworkId{});
}

TEST_F(ScreensAndFocus, a_stale_not_in_focus_does_not_end_a_just_entered_focus) {
	HarnessClient& client = AddClient({.conditioner = kBadNetwork});
	StepUntilAnswered(client);
	const NetworkId terminal = Build(client, kAliceRoot);
	LengthenServedInteractionRange(client);
	const flecs::entity own = client.Connection().OwnAvatar();
	const flecs::entity keyboard = KeyboardOf(client.World(), terminal);

	// In Focus, out, and back in a few Frames later: long enough that the Server handles the leave and sends its "not
	// in Focus" before the new EnterFocus reaches it, and short enough (under the round trip) that the "not in Focus"
	// arrives after the Client has entered again.
	PredictEnterFocus(own, keyboard);
	Step(60);
	PredictLeaveFocus(own);
	Step(3);
	const std::uint64_t entered = TickOf(client.World());
	PredictEnterFocus(own, keyboard);
	for (int frame = 0; frame < 60; ++frame) {
		Step();
		ASSERT_EQ(FocusTarget(own), keyboard) << "Frame " << frame;
	}

	EXPECT_EQ(FocusTarget(Served(client)), KeyboardOf(TheServer().World(), terminal));
	EXPECT_EQ(Served(client).get<ServerFocus>().command, entered);
	EXPECT_EQ(own.get<ServerFocus>().command, entered);
}

TEST_F(ScreensAndFocus, keystrokes_arrive_once_and_in_order) {
	HarnessClient& client = AddClient({.conditioner = kBadNetwork});
	StepUntilAnswered(client);
	const NetworkId terminal = Build(client, kAliceRoot);
	LengthenServedInteractionRange(client);
	PredictEnterFocus(client.Connection().OwnAvatar(), KeyboardOf(client.World(), terminal));
	const std::string blank = FirstRow(ScreenOf(TheServer().World(), terminal), 14);

	// A Type per Frame, some carrying several keystrokes.
	for (const std::string_view batch : {"h", "el", "lo", "", " w", "o", "rld!"}) {
		SendTyping(client.World(), Keystrokes(batch));
		Step();
	}
	Step(90);

	EXPECT_EQ(FirstRow(ScreenOf(TheServer().World(), terminal), 14), "hello world!" + blank.substr(12));
	EXPECT_EQ(FirstRow(ScreenOf(client.World(), terminal), 12), "hello world!");
}

TEST_F(ScreensAndFocus, typing_out_of_focus_reaches_no_computer) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);
	const NetworkId terminal = Build(client, kAliceRoot);
	const std::string before = FirstRow(ScreenOf(TheServer().World(), terminal), 5);

	SendTyping(client.World(), Keystrokes("oops"));
	Step(30);

	EXPECT_EQ(FirstRow(ScreenOf(TheServer().World(), terminal), 5), before);
}

TEST_F(ScreensAndFocus, leaving_the_game_ends_the_players_focus_on_the_server) {
	HarnessClient& client = AddClient();
	StepUntilAnswered(client);
	const NetworkId terminal = Build(client, kAliceRoot);
	LengthenServedInteractionRange(client);
	PredictEnterFocus(client.Connection().OwnAvatar(), KeyboardOf(client.World(), terminal));
	Step(10);
	ASSERT_TRUE(FocusTarget(Served(client)));

	Leave(client);
	Step(10);

	const flecs::entity keyboard = KeyboardOf(TheServer().World(), terminal);
	EXPECT_FALSE(TheServer().World().query_builder().with<Focus>(keyboard).build().is_true());
}

TEST(FocusNumbering, a_new_connection_forgets_the_last_focus_command_sent) {
	const auto context = netcode::MakeClientWorld();
	flecs::world& world = *context->GetWorld();
	world.set<LastFocusCommand>({.tick = 999});

	auto pair = netcode::MakeInMemoryPair();
	const netcode::ServerConnection connection(world, std::move(pair.connecting), {});

	EXPECT_FALSE(world.get<LastFocusCommand>().tick.has_value());
}

} // namespace
} // namespace trillek::computers
