// The Start screen on a Client world: it shows its fields and four buttons, each button starts the Session it names,
// and a Join that is refused or can't reach the Server comes back to it with the reason, the fields as typed.

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <utility>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "movement/client/input_gate.hpp"
#include "netcode/client/disconnected_overlay.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/session.hpp"
#include "netcode/client/tests/netcode_harness.hpp"
#include "netcode/in_memory_transport.hpp"
#include "start_screen/client/session_runner.hpp"
#include "start_screen/client/start_scene.hpp"

namespace trillek::start_screen {
namespace {

using netcode::PlayMode;

constexpr float kFrameSeconds = 1.0F / 60.0F;
// Clear of the Games' ports and the Session tests' 27891 and 27892, so a run beside either doesn't fight it for the
// socket.
constexpr std::uint16_t kTestHostPort = 27893;
constexpr int kLeftButton = 0;

// A network with nothing at the address: every connect fails at once, or, `silent`, is made but never answered.
class Unreachable final : public netcode::Transport {
public:
	explicit Unreachable(const bool silent) : silent(silent) {}
	std::expected<netcode::ConnectionId, std::string> Connect(std::string_view) override {
		if (silent) {
			return netcode::ConnectionId{1};
		}
		return std::unexpected("no route to host");
	}
	void Send(netcode::ConnectionId, netcode::Lane, std::span<const std::byte>) override {}
	void Disconnect(netcode::ConnectionId, std::string_view) override {}
	[[nodiscard]] std::size_t LargestUnreliableMessage() const override { return kLargestMessage; }
	[[nodiscard]] std::size_t LargestReliableMessage() const override { return kLargestMessage; }

private:
	static constexpr std::size_t kLargestMessage = netcode::kInMemoryLargestUnreliableMessage;
	bool silent;
	std::vector<netcode::TransportEvent> Poll() override { return {}; }
};

// A Client opened with no flags, on the Start screen, as its main runs it. Join reaches the harness's Server, or
// nothing once `unreachable` is set, or something that never answers once `silent` is; Host opens on kTestHostPort.
class StartScreen : public netcode::NetcodeHarness {
protected:
	StartScreen() : runner(World(), MakeSetup(), {.hostPort = kTestHostPort}) {
		runner.ShowStartScreen();
		Frame(2);
	}

	~StartScreen() override { runner.End(); }

	[[nodiscard]] flecs::world& World() { return *context->GetWorld(); }
	[[nodiscard]] netcode::ScriptedWindow& Window() { return netcode::ScriptedWindowOf(*context); }
	[[nodiscard]] engine::input::CursorLock& CursorLock() { return World().get_mut<engine::input::CursorLock>(); }

	netcode::SessionSetup MakeSetup() {
		return {
			.assetDirectory = TRILLEK_ASSET_DIR,
			.transports = {
				.remote = [this]() -> std::expected<std::unique_ptr<netcode::Transport>, std::string> {
					if (unreachable || silent) {
						return std::make_unique<Unreachable>(silent);
					}
					auto pair = netcode::MakeInMemoryPair();
					TheServer().AddTransport(std::move(pair.listening));
					return std::move(pair.connecting);
				},
				.integratedPair = []() -> std::expected<netcode::TransportPair, std::string> {
					return netcode::MakeInMemoryPair();
				},
			},
		};
	}

	// Advances the test clock as the Client's main does: the harness's Server, then the runner around the Frame.
	void Frame(const int frames = 1) {
		for (int frame = 0; frame < frames; ++frame) {
			Step();
			runner.BeforeFrame(kFrameSeconds);
			engine::window::PollWindow(World());
			engine::fixed_step::RunFrame(World(), kFrameSeconds);
			context->GetDeferredTaskQueue().ProcessTasks();
			runner.AfterFrame();
		}
	}

	// The Start screen's element `name`, or a null entity when the screen isn't up.
	flecs::entity Element(const std::string& name) { return World().lookup(("StartSceneRoot::StartScreenForm::" + name).c_str()); }

	// A left click at the middle of element `name`, as a Player's mouse makes one.
	void Click(const std::string& name) {
		const flecs::entity element = Element(name);
		ASSERT_TRUE(element) << name << " isn't on screen";
		const auto rect = element.get<engine::ui::UIRect>().rect;
		Window().mousePosition = {rect.x + rect.w / 2.0F, rect.y + rect.h / 2.0F};
		Window().buttonsDown[kLeftButton] = true;
		Frame();
		Window().buttonsDown[kLeftButton] = false;
		Frame();
	}

	// Clicks field `name` and types `text` at its end.
	void Type(const std::string& name, const std::string& text) {
		Click(name);
		Window().textTyped = text;
		Frame();
	}

	std::string FieldText(const std::string& name) { return Element(name).get<engine::ui::TextInput>().text; }
	std::string Reason() { return Element("StartScreenReason").get<engine::ui::Label>().text; }

	bool OnStartScreen() {
		return engine::scene::FindScene<StartSceneTag>(World()).has<engine::scene::Active>() && !runner.Current();
	}

	bool InHangar() { return engine::scene::FindScene<hangar::HangarSceneTag>(World()).has<engine::scene::Active>(); }

	// Frames until the Session has its answer from the Server, or the runner has given it up.
	void FrameUntilAnswered() {
		constexpr int kPatience = 600;
		for (int frame = 0; frame < kPatience && runner.Current() != nullptr
			 && runner.Current()->Connection().State() == netcode::JoinState::Joining;
			 ++frame) {
			Frame();
		}
		Frame(2);
	}

	// Declared first so it outlives the runner, which ends its Session in it.
	std::unique_ptr<engine::EngineContext> context = netcode::MakeClientWorld();
	bool unreachable = false;
	bool silent = false;
	SessionRunner runner;
};

TEST_F(StartScreen, shows_the_username_and_address_fields_and_five_buttons) {
	EXPECT_TRUE(OnStartScreen());
	EXPECT_FALSE(InHangar()) << "no Server and no Avatar behind it";
	EXPECT_EQ(FieldText("UsernameField"), "");
	EXPECT_EQ(FieldText("AddressField"), "localhost:27800");
	EXPECT_EQ(Element("PlayOfflineButton").get<engine::ui::Button>().label, "Play offline");
	EXPECT_EQ(Element("HostButton").get<engine::ui::Button>().label, "Host");
	EXPECT_EQ(Element("JoinButton").get<engine::ui::Button>().label, "Join");
	EXPECT_EQ(Element("SettingsButton").get<engine::ui::Button>().label, "Settings");
	EXPECT_EQ(Element("QuitButton").get<engine::ui::Button>().label, "Quit");
	EXPECT_EQ(Reason(), "");
}

TEST_F(StartScreen, sits_inside_the_canvas_with_its_buttons_one_above_the_next) {
	const auto& canvas = World().get<engine::window::Canvas>();
	const float width = static_cast<float>(canvas.width);
	const float height = static_cast<float>(canvas.height);
	float above = 0.0F;
	for (const char* name :
		 {"UsernameField", "AddressField", "PlayOfflineButton", "HostButton", "JoinButton", "SettingsButton", "QuitButton"}) {
		const auto rect = Element(name).get<engine::ui::UIRect>().rect;
		EXPECT_GE(rect.x, 0.0F) << name;
		EXPECT_LE(rect.x + rect.w, width) << name;
		EXPECT_GT(rect.y, above) << name << " overlaps what's above it";
		EXPECT_LE(rect.y + rect.h, height) << name;
		EXPECT_NEAR(rect.x + rect.w / 2.0F, width / 2.0F, 1.0F) << name << " is off center";
		above = rect.y + rect.h - 1.0F;
	}
}

TEST_F(StartScreen, frees_the_cursor) {
	CursorLock().wanted = true;
	Frame();
	EXPECT_FALSE(CursorLock().wanted);
}

TEST_F(StartScreen, play_offline_starts_an_offline_session_in_the_hangar) {
	Click("PlayOfflineButton");
	FrameUntilAnswered();

	ASSERT_NE(runner.Current(), nullptr);
	EXPECT_EQ(runner.Current()->Mode(), PlayMode::Offline);
	EXPECT_EQ(runner.Current()->Connection().State(), netcode::JoinState::Joined);
	EXPECT_TRUE(InHangar());
	EXPECT_FALSE(Element("PlayOfflineButton")) << "the Start screen is gone";
}

TEST_F(StartScreen, host_starts_a_hosting_session_on_the_launch_port) {
	Click("HostButton");
	FrameUntilAnswered();

	ASSERT_NE(runner.Current(), nullptr);
	EXPECT_EQ(runner.Current()->Mode(), PlayMode::Hosting);
	EXPECT_EQ(runner.Current()->Connection().State(), netcode::JoinState::Joined);
	EXPECT_TRUE(InHangar());
}

TEST_F(StartScreen, join_joins_the_server_as_the_username_typed) {
	Type("UsernameField", "alice");
	Click("JoinButton");
	FrameUntilAnswered();

	ASSERT_NE(runner.Current(), nullptr);
	EXPECT_EQ(runner.Current()->Mode(), PlayMode::Connecting);
	EXPECT_EQ(runner.Current()->Connection().State(), netcode::JoinState::Joined);
	EXPECT_EQ(World().get<netcode::Welcome>().username, "alice");
	EXPECT_TRUE(InHangar());
	EXPECT_FALSE(World().lookup("ConnectingOverlay")) << "Welcome takes the Connecting overlay down";
}

TEST_F(StartScreen, a_join_waiting_for_its_server_says_so_and_can_be_cancelled) {
	silent = true;
	Click("JoinButton");
	Frame();

	ASSERT_TRUE(World().lookup("ConnectingOverlay"));
	EXPECT_EQ(World().lookup("ConnectingOverlayText").get<engine::ui::Label>().text, "Connecting to localhost:27800...");

	const flecs::entity cancel = World().lookup("ConnectingCancelButton");
	ASSERT_TRUE(cancel);
	const auto rect = cancel.get<engine::ui::UIRect>().rect;
	Window().mousePosition = {rect.x + rect.w / 2.0F, rect.y + rect.h / 2.0F};
	Window().buttonsDown[kLeftButton] = true;
	Frame();
	Window().buttonsDown[kLeftButton] = false;
	Frame(2);

	EXPECT_TRUE(OnStartScreen());
	EXPECT_FALSE(World().lookup("ConnectingOverlay"));
	EXPECT_FALSE(World().lookup("ConnectingCancelButton"));
	EXPECT_EQ(Reason(), "");
}

TEST_F(StartScreen, an_empty_username_takes_a_name_from_the_server) {
	Click("JoinButton");
	FrameUntilAnswered();

	ASSERT_TRUE(World().has<netcode::Welcome>());
	EXPECT_FALSE(World().get<netcode::Welcome>().username.empty());
}

// Settings opens the Framework's settings modal over the Start screen with the audio section, and Back closes it.
TEST_F(StartScreen, settings_opens_the_audio_settings_and_back_closes_them) {
	Click("SettingsButton");
	const flecs::entity settings = World().lookup("StartSceneRoot::SettingsModal");
	ASSERT_TRUE(settings);
	EXPECT_TRUE(settings.get<engine::ui::Modal>().open);
	EXPECT_TRUE(settings.lookup("audio_music_volume")) << "the music volume slider";
	EXPECT_TRUE(settings.lookup("audio_effects_muted")) << "the effects mute check box";

	const auto rect = settings.lookup("SettingsBackButton").get<engine::ui::UIRect>().rect;
	Window().mousePosition = {rect.x + rect.w / 2.0F, rect.y + rect.h / 2.0F};
	Frame();
	Window().buttonsDown[kLeftButton] = true;
	Frame();
	Window().buttonsDown[kLeftButton] = false;
	Frame();

	EXPECT_FALSE(settings.get<engine::ui::Modal>().open);
	EXPECT_TRUE(OnStartScreen());
}

TEST_F(StartScreen, quit_asks_the_client_to_quit) {
	Click("QuitButton");

	EXPECT_TRUE(World().has<netcode::QuitRequested>());
	EXPECT_EQ(runner.Current(), nullptr);
}

TEST_F(StartScreen, the_pause_menus_disconnect_returns_to_a_clean_start_screen) {
	Click("JoinButton");
	FrameUntilAnswered();
	Window().keysDown = {engine::input::KeyCode::Escape};
	Frame();
	Window().keysDown = {};
	Frame();
	const flecs::entity disconnect = World().lookup("PauseMenuModal::PauseMenuDisconnectButton");
	ASSERT_TRUE(disconnect) << "the Pause menu isn't up";
	const auto rect = disconnect.get<engine::ui::UIRect>().rect;
	Window().mousePosition = {rect.x + rect.w / 2.0F, rect.y + rect.h / 2.0F};
	Frame();
	Window().buttonsDown[kLeftButton] = true;
	Frame();
	Window().buttonsDown[kLeftButton] = false;
	Frame(2);

	EXPECT_TRUE(OnStartScreen());
	EXPECT_FALSE(World().lookup("PauseMenuModal")) << "the menu went with the Session";
	EXPECT_FALSE(World().has<movement::MenuOpen>());
	EXPECT_FALSE(World().has<netcode::SessionPlayMode>());
	EXPECT_EQ(Reason(), "");
}

TEST_F(StartScreen, a_refused_join_returns_with_the_reason_and_keeps_the_fields) {
	UseMaxPlayers(1);
	AddClient();
	Step(10);
	Type("UsernameField", "alice");

	Click("JoinButton");
	FrameUntilAnswered();

	ASSERT_TRUE(OnStartScreen());
	EXPECT_NE(Reason().find("refused"), std::string::npos) << Reason();
	EXPECT_NE(Reason().find("server full"), std::string::npos) << Reason();
	EXPECT_EQ(FieldText("UsernameField"), "alice");
	EXPECT_EQ(FieldText("AddressField"), "localhost:27800");
	EXPECT_FALSE(World().has<netcode::ConnectionLost>()) << "the Disconnected overlay has nothing to show";
	EXPECT_EQ(World().count<netcode::NetworkId>(), 0);
}

TEST_F(StartScreen, an_unreachable_join_returns_with_the_reason_and_keeps_the_fields) {
	unreachable = true;
	Type("UsernameField", "alice");

	Click("JoinButton");
	FrameUntilAnswered();

	ASSERT_TRUE(OnStartScreen());
	EXPECT_NE(Reason().find("Couldn't reach"), std::string::npos) << Reason();
	EXPECT_NE(Reason().find("no route to host"), std::string::npos) << Reason();
	EXPECT_EQ(FieldText("UsernameField"), "alice");
	EXPECT_FALSE(World().has<netcode::ConnectionLost>());
}

TEST_F(StartScreen, after_a_failed_join_the_next_try_starts_clean) {
	unreachable = true;
	Click("JoinButton");
	FrameUntilAnswered();
	ASSERT_TRUE(OnStartScreen());

	unreachable = false;
	Click("JoinButton");
	FrameUntilAnswered();

	ASSERT_NE(runner.Current(), nullptr);
	EXPECT_EQ(runner.Current()->Connection().State(), netcode::JoinState::Joined);
}

TEST_F(StartScreen, a_bad_address_stays_on_the_start_screen_with_the_reason) {
	Type("AddressField", "9");

	Click("JoinButton");
	Frame();

	ASSERT_TRUE(OnStartScreen());
	EXPECT_NE(Reason().find("localhost:278009"), std::string::npos) << Reason();
	EXPECT_EQ(FieldText("AddressField"), "localhost:278009");
}

// A Session joined, then lost after Welcome because the Server shut down: the Disconnected overlay is up.
class LostSession : public StartScreen {
protected:
	LostSession() {
		Click("JoinButton");
		FrameUntilAnswered();
		ShutDownServer();
		Frame(10);
	}

	flecs::entity OverlayButton(const char* name) { return World().lookup(name); }

	void ClickOverlay(const char* name) {
		const flecs::entity button = OverlayButton(name);
		ASSERT_TRUE(button) << name << " isn't on screen";
		const auto rect = button.get<engine::ui::UIRect>().rect;
		Window().mousePosition = {rect.x + rect.w / 2.0F, rect.y + rect.h / 2.0F};
		Window().buttonsDown[kLeftButton] = true;
		Frame();
		Window().buttonsDown[kLeftButton] = false;
		Frame(2);
	}
};

TEST_F(LostSession, shows_the_disconnected_overlay_with_the_reason_and_two_buttons) {
	ASSERT_TRUE(World().has<netcode::ConnectionLost>());
	EXPECT_TRUE(World().lookup("DisconnectedOverlay"));
	EXPECT_TRUE(OverlayButton("DisconnectedStartScreenButton"));
	EXPECT_TRUE(OverlayButton("DisconnectedQuitButton"));
	const auto text = World().lookup("DisconnectedOverlayText").get<engine::ui::Label>().text;
	EXPECT_NE(text.find("Disconnected: the Server shut down"), std::string::npos) << text;
	EXPECT_FALSE(CursorLock().wanted);
}

TEST_F(LostSession, start_screen_returns_to_a_clean_start_screen) {
	ClickOverlay("DisconnectedStartScreenButton");

	EXPECT_TRUE(OnStartScreen());
	EXPECT_FALSE(World().has<netcode::ConnectionLost>());
	EXPECT_FALSE(World().has<netcode::Welcome>());
	EXPECT_FALSE(World().has<netcode::StartScreenRequested>());
	EXPECT_FALSE(World().lookup("DisconnectedOverlay"));
	EXPECT_FALSE(OverlayButton("DisconnectedStartScreenButton"));
	EXPECT_EQ(World().count<netcode::NetworkId>(), 0);
	EXPECT_TRUE(Element("JoinButton"));
}

TEST_F(LostSession, quit_asks_the_client_to_quit) {
	ClickOverlay("DisconnectedQuitButton");

	EXPECT_TRUE(World().has<netcode::QuitRequested>());
}

} // namespace
} // namespace trillek::start_screen
