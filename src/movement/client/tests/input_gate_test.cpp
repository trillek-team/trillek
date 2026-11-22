// The input gate and the cursor rule on the Netcode Harness: while the Pause menu is open, the world is paused, the
// Start scene is active or a text field has focus, the Player's keys and mouse move nothing, and the Client still
// sends an Input Command every Tick; Alt frees the cursor and gives back only the lock it took.

#include <cstdint>
#include <format>
#include <memory>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "movement/client/input_gate.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/tests/netcode_harness.hpp"
#include "start_screen/client/start_scene.hpp"

namespace trillek::movement {
namespace {

using engine::spatial::Transform;
using netcode::HarnessClient;
namespace KeyCode = engine::input::KeyCode;

constexpr int kRightButton = 1;
constexpr int kLeftButton = 0;
// Within a centimeter: standing still.
constexpr float kStill = 0.01F;
// Clearly walked: a second of W covers several meters.
constexpr float kWalked = 1.0F;

class InputGate : public netcode::NetcodeHarness {
protected:
	HarnessClient& Join() {
		HarnessClient& client = AddClient();
		StepUntilAnswered(client);
		EXPECT_TRUE(client.Connection().OwnAvatar()) << "the own Avatar never spawned";
		return client;
	}

	// The Server's copy of `client`'s own Avatar.
	flecs::entity Served(HarnessClient& client) {
		const netcode::NetworkId own = client.World().get<netcode::Welcome>().avatar;
		return TheServer().World().lookup(std::format("avatar_{}", own.value).c_str());
	}

	// How far the Server's Avatar goes over `frames` Frames.
	float ServedDistanceOver(HarnessClient& client, const int frames) {
		const glm::vec3 before = Served(client).get<Transform>().position;
		Step(frames);
		const glm::vec3 after = Served(client).get<Transform>().position;
		return glm::length(glm::vec2{after.x - before.x, after.z - before.z});
	}

	static void Hold(HarnessClient& client, std::vector<int> keys) { client.Platform().keysDown = std::move(keys); }

	static glm::vec2 OwnAxes(HarnessClient& client) {
		return client.Connection().OwnAvatar().get<MoveIntent>().axes;
	}

	static float OwnYaw(HarnessClient& client) { return client.Connection().OwnAvatar().get<ViewAngles>().yaw; }

	static bool Locked(HarnessClient& client) { return client.Platform().IsCursorLocked(); }

	// One right click: down for a Frame, then up.
	void RightClick(HarnessClient& client) {
		client.Platform().buttonsDown[kRightButton] = true;
		Step();
		client.Platform().buttonsDown[kRightButton] = false;
		Step();
	}
};

TEST_F(InputGate, the_pause_menu_stops_the_servers_avatar_and_closing_it_lets_it_walk) {
	HarnessClient& client = Join();
	Hold(client, {KeyCode::W});
	client.World().add<MenuOpen>();
	Step(10);

	EXPECT_LT(ServedDistanceOver(client, 60), kStill);

	client.World().remove<MenuOpen>();
	Step(10);
	EXPECT_GT(ServedDistanceOver(client, 60), kWalked);
}

TEST_F(InputGate, the_pause_menu_stops_the_mouse_turning_the_view) {
	HarnessClient& client = Join();
	client.Platform().SetCursorLocked(true);
	client.World().add<MenuOpen>();
	client.Platform().mouseDelta = {40.0F, 0.0F};
	Step();
	const float yaw = OwnYaw(client);

	Step(10);

	EXPECT_FLOAT_EQ(OwnYaw(client), yaw);
}

TEST_F(InputGate, every_tick_still_queues_an_input_command_while_the_pause_menu_is_open) {
	HarnessClient& client = Join();
	client.World().add<MenuOpen>();
	Step();
	// Nothing is acknowledged, so the newest Input Command queued stays in OutgoingCommands to read.
	client.BlockUnreliableSends(true);
	const auto& inputs = client.World().get<netcode::OutgoingCommands>().inputs;
	Step();
	ASSERT_FALSE(inputs.empty());
	std::uint64_t newest = inputs.back().tick;

	// Each Frame of the harness runs one Tick, which queues the next Input Command.
	for (int frame = 0; frame < 10; ++frame) {
		Step();
		ASSERT_FALSE(inputs.empty());
		EXPECT_EQ(inputs.back().tick, newest + 1) << "a Tick queued no Input Command";
		newest = inputs.back().tick;
	}
}

TEST_F(InputGate, the_paused_world_takes_no_movement_and_takes_it_again_once_resumed) {
	HarnessClient& client = Join();
	Hold(client, {KeyCode::W});
	client.World().add<engine::scene::Paused>();
	Step();

	EXPECT_EQ(OwnAxes(client), glm::vec2{0.0F});

	client.World().remove<engine::scene::Paused>();
	Step();
	EXPECT_EQ(OwnAxes(client), glm::vec2(0.0F, 1.0F));
}

TEST_F(InputGate, the_start_scene_takes_no_movement) {
	HarnessClient& client = Join();
	Hold(client, {KeyCode::W});
	client.World().component<start_screen::StartSceneTag>();
	engine::scene::RegisterScene<start_screen::StartSceneTag>(
		client.World(), std::make_shared<engine::scene::SceneBase>()
	);
	engine::scene::ActivateScene<start_screen::StartSceneTag>(client.World());
	Step();

	EXPECT_EQ(OwnAxes(client), glm::vec2{0.0F});

	engine::scene::ActivateScene<hangar::HangarSceneTag>(client.World());
	Step();
	EXPECT_EQ(OwnAxes(client), glm::vec2(0.0F, 1.0F));
}

TEST_F(InputGate, typing_in_a_focused_text_field_never_moves_the_avatar) {
	HarnessClient& client = Join();
	const flecs::entity field = engine::ui::CreateTextInput(client.World(), {.x = 100, .y = 100, .w = 200, .h = 30});
	client.Platform().mousePosition = {150.0F, 115.0F};
	client.Platform().buttonsDown[kLeftButton] = true;
	Step();
	client.Platform().buttonsDown[kLeftButton] = false;
	Step();
	ASSERT_EQ(client.World().get<engine::ui::UIFocus>().focused, field);

	Hold(client, {KeyCode::W, KeyCode::A});
	Step(2);
	EXPECT_EQ(OwnAxes(client), glm::vec2{0.0F});
	EXPECT_LT(ServedDistanceOver(client, 60), kStill);

	// Unfocused, the same keys walk.
	client.World().get_mut<engine::ui::UIFocus>().focused = flecs::entity{};
	Step(2);
	EXPECT_EQ(OwnAxes(client), glm::vec2(-1.0F, 1.0F));
}

TEST_F(InputGate, a_right_click_toggles_mouselook_and_escape_leaves_it_alone) {
	HarnessClient& client = Join();
	ASSERT_FALSE(Locked(client)) << "play starts with the cursor free";

	RightClick(client);
	ASSERT_TRUE(Locked(client));

	Hold(client, {KeyCode::Escape});
	Step();
	Hold(client, {});
	Step();
	EXPECT_TRUE(Locked(client));

	RightClick(client);
	EXPECT_FALSE(Locked(client));
}

TEST_F(InputGate, the_mouse_turns_the_view_only_while_the_cursor_is_locked) {
	HarnessClient& client = Join();
	client.Platform().mouseDelta = {40.0F, 0.0F};
	const float yaw = OwnYaw(client);
	Step(5);
	EXPECT_FLOAT_EQ(OwnYaw(client), yaw);

	client.Platform().SetCursorLocked(true);
	Step(5);
	EXPECT_NE(OwnYaw(client), yaw);
}

TEST_F(InputGate, holding_alt_frees_a_locked_cursor_and_releasing_it_relocks) {
	HarnessClient& client = Join();
	client.Platform().SetCursorLocked(true);

	Hold(client, {KeyCode::LeftAlt});
	Step();
	EXPECT_FALSE(Locked(client));

	Hold(client, {});
	Step();
	EXPECT_TRUE(Locked(client));
}

TEST_F(InputGate, releasing_alt_leaves_a_free_cursor_free) {
	HarnessClient& client = Join();

	Hold(client, {KeyCode::RightAlt});
	Step();
	Hold(client, {});
	Step();

	EXPECT_FALSE(Locked(client));
}

TEST_F(InputGate, the_pause_menu_frees_the_cursor_and_an_alt_held_across_it_gives_nothing_back) {
	HarnessClient& client = Join();
	client.Platform().SetCursorLocked(true);
	Hold(client, {KeyCode::LeftAlt});
	Step();

	client.World().add<MenuOpen>();
	Step();
	EXPECT_FALSE(Locked(client));
	client.World().remove<MenuOpen>();
	Step();
	Hold(client, {});
	Step();

	EXPECT_FALSE(Locked(client));
}

TEST_F(InputGate, the_pause_menu_frees_a_locked_cursor) {
	HarnessClient& client = Join();
	client.Platform().SetCursorLocked(true);

	client.World().add<MenuOpen>();
	Step();

	EXPECT_FALSE(Locked(client));
	RightClick(client);
	EXPECT_FALSE(Locked(client)) << "a right click on a menu doesn't lock the cursor";
}

} // namespace
} // namespace trillek::movement
