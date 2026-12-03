// The Pause menu on the Netcode Harness. Seam 2: Escape cancels a picked Wire end, then leaves a mode, then opens the
// menu and then resumes; the menu's buttons follow the play mode; the cursor is freed and given back; a click behind
// the menu reaches nothing. Seam 1: Offline it pauses the world and the Integrated Server with it; Hosting and
// Connecting it pauses nothing, sends no Pause, and the Player's Avatar stands still on the Server.

#include <cstdint>
#include <format>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "building/client/build_mode_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/tests/place_terminal.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "movement/client/input_gate.hpp"
#include "netcode/client/disconnected_overlay.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/tests/netcode_harness.hpp"
#include "pause_menu/client/pause_menu.hpp"

namespace trillek::pause_menu {
namespace {

using engine::spatial::Transform;
using engine::ui::UIRect;
using netcode::HarnessClient;
using netcode::PlayMode;
namespace KeyCode = engine::input::KeyCode;

constexpr int kLeftButton = 0;

// Beside the first Player's Spawn Point, (-8, 0, -3), within reach.
constexpr building::PlaceRoot kRoot{.position = {-6.5F, 0.0F, -3.0F}, .yaw = 0.0F};

class PauseMenuTest : public netcode::NetcodeHarness {
protected:
	HarnessClient& Join(const PlayMode mode = PlayMode::Offline) {
		HarnessClient& client = AddClient({.mode = mode});
		StepUntilAnswered(client);
		EXPECT_TRUE(client.Connection().OwnAvatar()) << "the own Avatar never spawned";
		return client;
	}

	static flecs::entity Menu(HarnessClient& client) { return client.World().lookup("PauseMenuModal"); }

	static flecs::entity MenuElement(HarnessClient& client, const std::string& name) {
		return client.World().lookup(("PauseMenuModal::" + name).c_str());
	}

	// The labels of the menu's buttons, top to bottom.
	static std::vector<std::string> Buttons(HarnessClient& client) {
		std::vector<std::string> labels;
		for (const char* name : {"PauseMenuResumeButton",
			  "PauseMenuSettingsButton",
			  "PauseMenuDisconnectButton",
			  "PauseMenuStartScreenButton",
			  "PauseMenuQuitButton"}) {
			if (const flecs::entity button = MenuElement(client, name)) {
				labels.push_back(button.get<engine::ui::Button>().label);
			}
		}
		return labels;
	}

	// A press of `key` for a Frame, with `held` down throughout.
	void Tap(HarnessClient& client, const int key, const std::vector<int>& held = {}) {
		client.Platform().keysDown = held;
		client.Platform().keysDown.push_back(key);
		Step();
		client.Platform().keysDown = held;
		Step();
	}

	// A left click on the middle of `element`: the mouse moves there first, since click capture lags a Frame.
	void ClickOn(HarnessClient& client, const flecs::entity element) {
		ASSERT_TRUE(element);
		const auto& rect = element.get<UIRect>().rect;
		ClickAt(client, {rect.x + rect.w / 2.0F, rect.y + rect.h / 2.0F});
	}

	void ClickAt(HarnessClient& client, const glm::vec2 position) {
		client.Platform().mousePosition = position;
		Step(2);
		client.Platform().buttonsDown[kLeftButton] = true;
		Step();
		client.Platform().buttonsDown[kLeftButton] = false;
		Step(2);
	}

	// Looks at the ground with the cursor left free, so a click places a Root Part in Build mode.
	void AimAtGround(HarnessClient& client) {
		client.Platform().SetCursorLocked(true);
		client.Platform().mouseDelta = {0.0F, 50.0F};
		Step(5);
		client.Platform().mouseDelta = {0.0F, 0.0F};
		client.Platform().SetCursorLocked(false);
		Step(2);
	}

	[[nodiscard]] int ServerStructures() {
		int count = 0;
		TheServer().World().each(TheServer().World().id<building::Structure>(), [&](const flecs::entity structure) {
			count += structure.has(flecs::Prefab) ? 0 : 1;
		});
		return count;
	}

	// The Server's copy of `client`'s own Avatar.
	flecs::entity Served(HarnessClient& client) {
		const netcode::NetworkId id = client.World().get<netcode::Welcome>().avatar;
		return TheServer().World().lookup(std::format("avatar_{}", id.value).c_str());
	}

	static std::uint64_t TickOf(const flecs::world& world) {
		return world.get<engine::fixed_step::FixedStepState>().tick;
	}

	// Walks forward with W held, then opens the menu with W still held, and lets what was in flight land.
	void WalkThenOpenMenu(HarnessClient& client) {
		client.Platform().keysDown = {KeyCode::W};
		Step(20);
		Tap(client, KeyCode::Escape, {KeyCode::W});
		Step(10);
	}

	// Asserts the Server's copy of `client`'s Avatar stays put while the Server keeps ticking.
	void ExpectStandsStillOnTheServer(HarnessClient& client) {
		const glm::vec3 before = Served(client).get<Transform>().position;
		const std::uint64_t serverTick = TickOf(TheServer().World());
		const std::uint64_t clientTick = TickOf(client.World());
		Step(30);
		EXPECT_EQ(Served(client).get<Transform>().position, before) << "the Server's Avatar walked on";
		EXPECT_GT(TickOf(TheServer().World()), serverTick) << "the Server's world stopped";
		EXPECT_GT(TickOf(client.World()), clientTick) << "the Client's world stopped";
	}
};

// --- Escape's layers ---

TEST_F(PauseMenuTest, escape_opens_the_menu_and_escape_again_resumes) {
	HarnessClient& client = Join();

	Tap(client, KeyCode::Escape);
	EXPECT_TRUE(Menu(client));

	Tap(client, KeyCode::Escape);
	EXPECT_FALSE(Menu(client));
	EXPECT_FALSE(client.World().has<engine::scene::Paused>());
}

TEST_F(PauseMenuTest, escape_leaves_build_mode_before_it_opens_the_menu) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);
	ASSERT_TRUE(client.World().get<building::BuildMode>().active);

	Tap(client, KeyCode::Escape);
	EXPECT_FALSE(client.World().get<building::BuildMode>().active);
	EXPECT_FALSE(Menu(client)) << "one press, one layer";

	Tap(client, KeyCode::Escape);
	EXPECT_TRUE(Menu(client));
	EXPECT_FALSE(client.World().get<building::BuildMode>().active) << "leaving a mode enters none";
}

TEST_F(PauseMenuTest, escape_leaves_remove_mode_before_it_opens_the_menu) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::Delete);
	ASSERT_TRUE(client.World().get<building::RemoveMode>().active);

	Tap(client, KeyCode::Escape);
	EXPECT_FALSE(client.World().get<building::RemoveMode>().active);
	EXPECT_FALSE(Menu(client));

	Tap(client, KeyCode::Escape);
	EXPECT_TRUE(Menu(client));
}

TEST_F(PauseMenuTest, escape_cancels_a_picked_wire_end_then_leaves_wire_mode_then_opens_the_menu) {
	HarnessClient& client = Join();
	const netcode::NetworkId terminal = building::PlaceTerminal(client, kRoot, [this](const int n) { Step(n); });
	Tap(client, KeyCode::V);
	ASSERT_TRUE(client.World().get<building::WireMode>().active);
	client.World().get_mut<building::WireMode>().first =
		building::WireEnd{.structure = terminal, .anchor = building::kTerminalAnchor};

	Tap(client, KeyCode::Escape);
	EXPECT_FALSE(client.World().get<building::WireMode>().first.has_value());
	EXPECT_TRUE(client.World().get<building::WireMode>().active);
	EXPECT_FALSE(Menu(client));

	Tap(client, KeyCode::Escape);
	EXPECT_FALSE(client.World().get<building::WireMode>().active);
	EXPECT_FALSE(Menu(client));

	Tap(client, KeyCode::Escape);
	EXPECT_TRUE(Menu(client));
}

TEST_F(PauseMenuTest, mode_keys_do_nothing_behind_the_menu_so_escape_still_resumes) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::Escape);

	Tap(client, KeyCode::B);
	Tap(client, KeyCode::V);
	Tap(client, KeyCode::Delete);
	EXPECT_FALSE(client.World().get<building::BuildMode>().active);
	EXPECT_FALSE(client.World().get<building::WireMode>().active);
	EXPECT_FALSE(client.World().get<building::RemoveMode>().active);

	Tap(client, KeyCode::Escape);
	EXPECT_FALSE(Menu(client));
}

TEST_F(PauseMenuTest, the_resume_button_resumes) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::Escape);

	ClickOn(client, MenuElement(client, "PauseMenuResumeButton"));

	EXPECT_FALSE(Menu(client));
	EXPECT_FALSE(client.World().has<engine::scene::Paused>());
}

// --- Contents ---

TEST_F(PauseMenuTest, offline_the_menu_has_resume_settings_start_screen_and_quit) {
	HarnessClient& client = Join(PlayMode::Offline);
	Tap(client, KeyCode::Escape);

	EXPECT_EQ(Buttons(client), (std::vector<std::string>{"Resume", "Settings", "Start screen", "Quit"}));
	EXPECT_FALSE(MenuElement(client, "PauseMenuGuestHint"));
}

TEST_F(PauseMenuTest, hosting_the_menu_has_resume_settings_start_screen_and_quit_and_warns_both_disconnect_the_guests) {
	HarnessClient& client = Join(PlayMode::Hosting);
	Tap(client, KeyCode::Escape);

	EXPECT_EQ(Buttons(client), (std::vector<std::string>{"Resume", "Settings", "Start screen", "Quit"}));
	const flecs::entity hint = MenuElement(client, "PauseMenuGuestHint");
	ASSERT_TRUE(hint);
	EXPECT_EQ(hint.get<engine::ui::Label>().text, "Leaving disconnects every guest");
}

TEST_F(PauseMenuTest, connected_the_menu_has_resume_settings_disconnect_and_quit) {
	HarnessClient& client = Join(PlayMode::Connecting);
	Tap(client, KeyCode::Escape);

	EXPECT_EQ(Buttons(client), (std::vector<std::string>{"Resume", "Settings", "Disconnect", "Quit"}));
	EXPECT_FALSE(MenuElement(client, "PauseMenuGuestHint"));
}

TEST_F(PauseMenuTest, the_buttons_sit_one_above_the_next_inside_the_canvas) {
	HarnessClient& client = Join(PlayMode::Connecting);
	Tap(client, KeyCode::Escape);

	const float width = static_cast<float>(client.Platform().Width());
	const float height = static_cast<float>(client.Platform().Height());
	float above = 0.0F;
	for (const char* name : {"PauseMenuResumeButton",
			  "PauseMenuSettingsButton",
			  "PauseMenuDisconnectButton",
			  "PauseMenuStartScreenButton",
			  "PauseMenuQuitButton"}) {
		const flecs::entity button = MenuElement(client, name);
		if (!button) {
			continue;
		}
		const auto rect = button.get<UIRect>().rect;
		EXPECT_GT(rect.y, above) << name << " overlaps what's above it";
		EXPECT_GE(rect.x, 0.0F) << name;
		EXPECT_LE(rect.y + rect.h, height) << name;
		EXPECT_NEAR(rect.x + rect.w / 2.0F, width / 2.0F, 1.0F) << name << " is off center";
		above = rect.y + rect.h - 1.0F;
	}
}

// Settings opens the Framework's settings modal over the menu with the audio section; Back takes it down and leaves the
// menu open, and Escape still resumes past it, taking it with the menu.
TEST_F(PauseMenuTest, settings_opens_the_audio_settings_over_the_menu_and_back_returns_to_it) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::Escape);

	ClickOn(client, MenuElement(client, "PauseMenuSettingsButton"));
	const flecs::entity settings = MenuElement(client, "SettingsModal");
	ASSERT_TRUE(settings);
	EXPECT_TRUE(settings.get<engine::ui::Modal>().open);
	EXPECT_TRUE(settings.lookup("audio_music_volume")) << "the music volume slider";
	EXPECT_TRUE(settings.lookup("audio_effects_volume")) << "the effects volume slider";

	ClickOn(client, settings.lookup("SettingsBackButton"));
	EXPECT_FALSE(settings.get<engine::ui::Modal>().open);
	EXPECT_TRUE(Menu(client)) << "Back returns to the menu";

	ClickOn(client, MenuElement(client, "PauseMenuSettingsButton"));
	EXPECT_TRUE(settings.get<engine::ui::Modal>().open) << "the same modal opens again";
	Tap(client, KeyCode::Escape);
	EXPECT_FALSE(Menu(client));
	EXPECT_FALSE(client.World().has<engine::scene::Paused>());
}

TEST_F(PauseMenuTest, disconnect_asks_for_the_start_screen) {
	HarnessClient& client = Join(PlayMode::Connecting);
	Tap(client, KeyCode::Escape);

	ClickOn(client, MenuElement(client, "PauseMenuDisconnectButton"));

	EXPECT_TRUE(client.World().has<netcode::StartScreenRequested>());
}

TEST_F(PauseMenuTest, offline_and_hosting_start_screen_asks_for_the_start_screen) {
	for (const PlayMode mode : {PlayMode::Offline, PlayMode::Hosting}) {
		HarnessClient& client = Join(mode);
		Tap(client, KeyCode::Escape);

		ClickOn(client, MenuElement(client, "PauseMenuStartScreenButton"));

		EXPECT_TRUE(client.World().has<netcode::StartScreenRequested>());
		client.World().remove<netcode::StartScreenRequested>();
		Tap(client, KeyCode::Escape);
	}
}

TEST_F(PauseMenuTest, quit_asks_the_client_to_quit) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::Escape);

	ClickOn(client, MenuElement(client, "PauseMenuQuitButton"));

	EXPECT_TRUE(client.World().has<netcode::QuitRequested>());
}

TEST_F(PauseMenuTest, the_menu_goes_once_the_session_is_lost) {
	HarnessClient& client = Join(PlayMode::Connecting);
	Tap(client, KeyCode::Escape);
	ASSERT_TRUE(Menu(client));

	ShutDownServer();
	for (int frame = 0; frame < 600 && !client.World().has<netcode::ConnectionLost>(); ++frame) {
		Step();
	}
	ASSERT_TRUE(client.World().has<netcode::ConnectionLost>());
	Step(2);

	EXPECT_FALSE(Menu(client));
	EXPECT_FALSE(client.World().has<movement::MenuOpen>());
}

// --- The cursor ---

TEST_F(PauseMenuTest, opening_frees_the_cursor_and_resuming_relocks_it) {
	HarnessClient& client = Join();
	client.Platform().SetCursorLocked(true);
	Step();

	Tap(client, KeyCode::Escape);
	EXPECT_FALSE(client.Platform().IsCursorLocked());

	Tap(client, KeyCode::Escape);
	EXPECT_TRUE(client.Platform().IsCursorLocked());
}

TEST_F(PauseMenuTest, resuming_leaves_a_cursor_free_that_was_free_when_the_menu_opened) {
	HarnessClient& client = Join();
	client.Platform().SetCursorLocked(false);
	Step();

	Tap(client, KeyCode::Escape);
	ClickOn(client, MenuElement(client, "PauseMenuResumeButton"));

	EXPECT_FALSE(client.Platform().IsCursorLocked());
}

// --- Clicks behind the menu ---

TEST_F(PauseMenuTest, a_click_behind_the_menu_places_nothing) {
	HarnessClient& client = Join(PlayMode::Hosting);
	AimAtGround(client);
	Tap(client, KeyCode::Escape);
	ASSERT_TRUE(Menu(client));
	// Build mode on behind the menu, the Root Part chosen, aimed at the ground.
	building::SetBuildMode(client.World(), true);

	// On the backdrop, clear of the menu's panel.
	ClickAt(client, {100.0F, 100.0F});
	Step(30);
	EXPECT_EQ(ServerStructures(), 0);

	// The same click with the menu gone places one, so the menu is what stopped it.
	ClickOn(client, MenuElement(client, "PauseMenuResumeButton"));
	ClickAt(client, {100.0F, 100.0F});
	Step(30);
	EXPECT_EQ(ServerStructures(), 1);
}

TEST_F(PauseMenuTest, offline_a_click_behind_the_menu_places_nothing) {
	HarnessClient& client = Join(PlayMode::Offline);
	AimAtGround(client);
	Tap(client, KeyCode::Escape);
	ASSERT_TRUE(client.World().has<engine::scene::Paused>());
	building::SetBuildMode(client.World(), true);

	ClickAt(client, {100.0F, 100.0F});
	ClickOn(client, MenuElement(client, "PauseMenuResumeButton"));
	Step(30);

	EXPECT_EQ(ServerStructures(), 0) << "nothing the click queued under the pause went out on resuming";
}

// --- What pauses (Seam 1) ---

TEST_F(PauseMenuTest, offline_the_menu_pauses_the_world_and_the_integrated_server) {
	HarnessClient& client = Join(PlayMode::Offline);

	Tap(client, KeyCode::Escape);
	Step(2);
	EXPECT_TRUE(client.World().has<engine::scene::Paused>());
	EXPECT_TRUE(TheServer().World().has<engine::scene::Paused>()) << "Pause reached the Integrated Server";
	const std::uint64_t serverTick = TickOf(TheServer().World());
	Step(10);
	EXPECT_EQ(TickOf(TheServer().World()), serverTick);

	Tap(client, KeyCode::Escape);
	Step(10);
	EXPECT_FALSE(client.World().has<engine::scene::Paused>());
	EXPECT_FALSE(TheServer().World().has<engine::scene::Paused>()) << "Resume reached it too";
	EXPECT_GT(TickOf(TheServer().World()), serverTick);
}

TEST_F(PauseMenuTest, hosting_the_menu_pauses_nothing_and_the_avatar_stands_still_on_the_server) {
	HarnessClient& client = Join(PlayMode::Hosting);

	WalkThenOpenMenu(client);

	ASSERT_TRUE(Menu(client));
	EXPECT_TRUE(client.World().has<movement::MenuOpen>());
	EXPECT_FALSE(client.World().has<engine::scene::Paused>());
	// The harness's Server isn't open to outside connections, so a Pause would have paused it.
	EXPECT_FALSE(TheServer().World().has<engine::scene::Paused>()) << "the Client sent Pause";
	ExpectStandsStillOnTheServer(client);

	Tap(client, KeyCode::Escape, {KeyCode::W});
	Step(10);
	EXPECT_FALSE(client.World().has<movement::MenuOpen>());
	EXPECT_FALSE(TheServer().World().has<engine::scene::Paused>());
	const glm::vec3 resumed = Served(client).get<Transform>().position;
	Step(20);
	EXPECT_NE(Served(client).get<Transform>().position, resumed) << "walks again once resumed";
}

TEST_F(PauseMenuTest, connected_the_menu_pauses_nothing_and_the_avatar_stands_still_on_the_server) {
	HarnessClient& client = Join(PlayMode::Connecting);

	WalkThenOpenMenu(client);

	ASSERT_TRUE(Menu(client));
	EXPECT_FALSE(client.World().has<engine::scene::Paused>());
	EXPECT_FALSE(TheServer().World().has<engine::scene::Paused>()) << "the Client sent Pause";
	ExpectStandsStillOnTheServer(client);
}

} // namespace
} // namespace trillek::pause_menu
