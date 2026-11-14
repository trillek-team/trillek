#include <gtest/gtest.h>

#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "computers/client/focus_module.hpp"
#include "computers/keyboard.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/fixed_step/fixed_step.hpp"
#include "engine/input/input_components.hpp"
#include "engine/platform/headless_platform.hpp"
#include "engine/platform/platform.hpp"
#include "engine/render/render_components.hpp"
#include "engine/spatial/spatial_components.hpp"
#include "engine/ui/ui_components.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/movement_module.hpp"

using engine::input::InputState;
using engine::input::TypedText;
using engine::spatial::Transform;
using trillek::computers::Focus;
using trillek::computers::FocusHint;
using trillek::computers::InteractionRange;
using trillek::computers::Keyboard;
using trillek::computers::KeyboardInput;
using trillek::computers::Keystroke;
using trillek::movement::MoveIntent;
using trillek::movement::ViewAngles;
namespace KeyCode = engine::input::KeyCode;

namespace {

// A headless Client world: movement, both Computer halves, and the Client's avatar input and Focus modules over the
// Framework's HeadlessPlatform, with InputState and TypedText written directly each frame instead of polled. The Avatar
// stands at the origin, facing yaw 0, with the default 2 m Interaction Range and a Camera child, and the hint label
// waits hidden.
struct FocusWorld {
	engine::platform::HeadlessPlatform platform;
	flecs::world world;
	flecs::entity avatar;
	flecs::entity camera;
	flecs::entity hint;

	FocusWorld() {
		world.set<engine::platform::PlatformRef>({&platform});
		world.set<InputState>({});
		world.set<TypedText>({});
		world.set<engine::ui::UIFocus>({});
		world.import<engine::fixed_step::FixedStepModule>();
		world.import<trillek::movement::MovementModule>();
		world.import<trillek::computers::ComputerServerModule>();
		world.import<trillek::movement::AvatarInputModule>();
		avatar = world.entity()
					 .set<Transform>({})
					 .set<MoveIntent>({})
					 .set<trillek::movement::ViewAngles>({})
					 .set<trillek::movement::MoveSpeeds>({})
					 .set<InteractionRange>({});
		camera = world.entity().child_of(avatar).set<Transform>({}).set<engine::render::Camera>({});
		hint = world.entity()
				   .add<FocusHint>()
				   .set<engine::ui::UIRect>({{.w = 200.0F, .h = 40.0F}})
				   .set<engine::ui::UIElement>({.visible = false})
				   .set<engine::ui::Label>({});
	}

	flecs::entity MakeKeyboard(const glm::vec3 position) const {
		return world.entity().add<Keyboard>().set<Transform>({.position = position});
	}

	// One frame in which `pressed` go down (or auto-repeat), `held` stay down and `typed` is the typed text. The
	// per-frame flags are cleared afterwards, as the Framework's InputResetFrameState does.
	void Frame(const std::vector<int>& pressed = {}, const std::vector<int>& held = {}, const std::string& typed = {}) {
		auto& input = world.get_mut<InputState>();
		for (auto& key : input.keys) {
			key = {};
		}
		for (const int key : held) {
			input.keys[key].state = true;
		}
		for (const int key : pressed) {
			input.keys[key] = {.pressed = true, .state = true, .current = true, .repeat = true};
		}
		world.get_mut<TypedText>().text = typed;
		engine::fixed_step::RunFrame(world, 1.0F / 60.0F);
		for (auto& key : world.get_mut<InputState>().keys) {
			key.pressed = false;
			key.repeat = false;
		}
		world.get_mut<TypedText>().text.clear();
	}

	void PressE() { Frame({KeyCode::E}, {}, "e"); }

	// One frame of mouse motion with the cursor locked, `dx` pixels to the right.
	void Look(const float dx) {
		platform.SetCursorLocked(true);
		world.get_mut<InputState>().mouse.relative = {.x = dx, .y = 0.0F};
		Frame();
		world.get_mut<InputState>().mouse.relative = {};
	}

	[[nodiscard]] float CameraYaw() const { return camera.get<Transform>().rotation.y; }
	[[nodiscard]] float AvatarYaw() const { return avatar.get<ViewAngles>().yaw; }
	[[nodiscard]] bool HintVisible() const { return hint.get<engine::ui::UIElement>().visible; }
	[[nodiscard]] std::string HintText() const { return hint.get<engine::ui::Label>().text; }

	[[nodiscard]] flecs::entity FocusTarget() const { return avatar.target<Focus>(); }
};

// 100 pixels of mouse motion to the left, at kLookSensitivity (0.0025 rad/px): a quarter radian to the left, which
// is a positive yaw.
constexpr float kMouse100PxLeft = -100.0F;
constexpr float kQuarterTurnLeft = 0.25F;

std::vector<Keystroke> Pending(const flecs::entity keyboard) {
	return keyboard.get<KeyboardInput>().pending;
}

} // namespace

TEST(EnterFocus, e_within_range_puts_the_avatar_in_focus_on_that_keyboard) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({1.5F, 0.0F, 1.0F});
	w.PressE();
	EXPECT_EQ(w.FocusTarget(), keyboard);
}

TEST(EnterFocus, e_out_of_range_does_nothing) {
	FocusWorld w;
	w.MakeKeyboard({2.5F, 0.0F, 0.0F});
	w.PressE();
	EXPECT_FALSE(w.FocusTarget());
}

TEST(EnterFocus, range_is_measured_across_the_floor_ignoring_height) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({0.0F, 5.0F, 1.9F});
	w.PressE();
	EXPECT_EQ(w.FocusTarget(), keyboard);
}

TEST(EnterFocus, of_two_keyboards_in_range_the_nearer_wins) {
	FocusWorld w;
	w.MakeKeyboard({0.0F, 0.0F, -1.8F});
	const auto nearer = w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.MakeKeyboard({-1.5F, 0.0F, 0.0F});
	w.PressE();
	EXPECT_EQ(w.FocusTarget(), nearer);
}

TEST(EnterFocus, the_entering_e_is_not_queued) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	ASSERT_EQ(w.FocusTarget(), keyboard);
	EXPECT_TRUE(Pending(keyboard).empty());
}

TEST(InFocus, w_writes_zero_move_axes_and_is_typed_instead) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.Frame({KeyCode::W}, {}, "w");
	ASSERT_EQ(w.avatar.get<MoveIntent>().axes, glm::vec2(0.0F, 1.0F));

	w.PressE();
	w.Frame({KeyCode::W}, {}, "w");

	EXPECT_EQ(w.avatar.get<MoveIntent>().axes, glm::vec2(0.0F));
	EXPECT_EQ(Pending(keyboard), std::vector<Keystroke>({{.scancode = 'W', .keycode = 'w'}}));
}

TEST(InFocus, typing_and_editing_keys_arrive_in_order_with_the_librarys_codes_and_modifiers) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();

	w.Frame({}, {}, "a");
	w.Frame({KeyCode::LeftShift});
	w.Frame({}, {KeyCode::LeftShift}, "B");
	w.Frame({KeyCode::Return});
	w.Frame({KeyCode::Backspace});
	w.Frame({KeyCode::Left});

	// Scancodes, keycodes and modifier bits from the library's gkeyb.hpp: KEY_SHIFT 0x0E, KEY_RETURN 0x0D,
	// KEY_BACKSPACE 0x08, KEY_ARROW_LEFT 0x14, KEY_MOD_SHIFT 0x1.
	const std::vector<Keystroke> expected{
		{.scancode = 'A', .keycode = 'a', .modifiers = 0},
		{.scancode = 340, .keycode = 0x0E, .modifiers = 0x1},
		{.scancode = 'B', .keycode = 'B', .modifiers = 0x1},
		{.scancode = 257, .keycode = 0x0D, .modifiers = 0},
		{.scancode = 259, .keycode = 0x08, .modifiers = 0},
		{.scancode = 263, .keycode = 0x14, .modifiers = 0},
	};
	EXPECT_EQ(Pending(keyboard), expected);
}

TEST(InFocus, a_shifted_symbol_is_sent_on_its_unshifted_key) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	w.Frame({}, {KeyCode::RightShift}, "!");
	EXPECT_EQ(Pending(keyboard), std::vector<Keystroke>({{.scancode = '1', .keycode = '!', .modifiers = 0x1}}));
}

TEST(LeaveFocus, esc_leaves_focus_queues_nothing_and_keeps_the_cursor_lock) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.platform.SetCursorLocked(true);
	w.PressE();
	ASSERT_EQ(w.FocusTarget(), keyboard);

	w.Frame({KeyCode::Escape});

	EXPECT_FALSE(w.FocusTarget());
	EXPECT_TRUE(Pending(keyboard).empty());
	EXPECT_TRUE(w.platform.IsCursorLocked());

	// Out of Focus, Esc releases the lock as before.
	w.Frame({KeyCode::Escape});
	EXPECT_FALSE(w.platform.IsCursorLocked());
}

TEST(LeaveFocus, a_focused_ui_element_blocks_routing_and_focus_stays) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	w.world.get_mut<engine::ui::UIFocus>().focused = w.world.entity();

	w.Frame({KeyCode::Return}, {}, "x");
	w.Frame({KeyCode::Escape});

	EXPECT_TRUE(Pending(keyboard).empty());
	EXPECT_EQ(w.FocusTarget(), keyboard);
}

TEST(LeaveFocus, destroying_the_keyboard_ends_focus) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	ASSERT_TRUE(w.FocusTarget());

	keyboard.destruct();
	w.Frame({}, {}, "x");

	EXPECT_FALSE(w.avatar.has<Focus>(flecs::Wildcard));
}

TEST(LeaveFocus, moving_out_of_range_ends_focus) {
	FocusWorld w;
	w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	ASSERT_TRUE(w.FocusTarget());

	w.avatar.set<Transform>({.position = {-1.5F, 0.0F, 0.0F}});
	w.Frame();
	w.Frame();

	EXPECT_FALSE(w.FocusTarget());
}

TEST(LookInFocus, out_of_focus_mouse_motion_turns_the_avatar) {
	FocusWorld w;
	w.Look(kMouse100PxLeft);
	EXPECT_FLOAT_EQ(w.AvatarYaw(), kQuarterTurnLeft);
	EXPECT_FLOAT_EQ(w.CameraYaw(), 0.0F);
}

TEST(LookInFocus, in_focus_mouse_motion_turns_only_the_camera) {
	FocusWorld w;
	w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	w.Look(kMouse100PxLeft);

	EXPECT_FLOAT_EQ(w.CameraYaw(), kQuarterTurnLeft);
	EXPECT_FLOAT_EQ(w.AvatarYaw(), 0.0F);
	EXPECT_FLOAT_EQ(w.avatar.get<Transform>().rotation.y, 0.0F);
}

TEST(LookInFocus, leaving_with_esc_turns_the_avatar_to_where_the_camera_looked) {
	FocusWorld w;
	w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	w.Look(kMouse100PxLeft);

	w.Frame({KeyCode::Escape});

	EXPECT_FLOAT_EQ(w.AvatarYaw(), kQuarterTurnLeft);
	EXPECT_FLOAT_EQ(w.CameraYaw(), 0.0F);
}

TEST(LookInFocus, the_keyboard_going_away_also_hands_the_camera_yaw_to_the_avatar) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	w.Look(kMouse100PxLeft);

	keyboard.destruct();
	w.Frame();

	EXPECT_FLOAT_EQ(w.AvatarYaw(), kQuarterTurnLeft);
	EXPECT_FLOAT_EQ(w.CameraYaw(), 0.0F);
}

TEST(LookInFocus, the_handed_over_yaw_wraps_like_any_view_angle) {
	FocusWorld w;
	w.avatar.set<ViewAngles>({.yaw = 3.0F});
	w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	w.Look(kMouse100PxLeft);

	w.Frame({KeyCode::Escape});

	// 3.25 rad wraps into [-pi, pi).
	EXPECT_NEAR(w.AvatarYaw(), 3.25F - 2.0F * glm::pi<float>(), 1e-5F);
}

TEST(Hint, reads_e_use_with_a_keyboard_in_range) {
	FocusWorld w;
	w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.Frame();
	EXPECT_TRUE(w.HintVisible());
	EXPECT_EQ(w.HintText(), "E: use");
}

TEST(Hint, reads_esc_leave_in_focus) {
	FocusWorld w;
	w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	EXPECT_TRUE(w.HintVisible());
	EXPECT_EQ(w.HintText(), "Esc: leave");
}

TEST(Hint, is_hidden_out_of_range_and_again_after_leaving_range) {
	FocusWorld w;
	w.MakeKeyboard({2.5F, 0.0F, 0.0F});
	w.Frame();
	EXPECT_FALSE(w.HintVisible());

	w.avatar.set<Transform>({.position = {1.0F, 0.0F, 0.0F}});
	w.Frame();
	w.Frame();
	EXPECT_TRUE(w.HintVisible());

	w.avatar.set<Transform>({.position = {-1.5F, 0.0F, 0.0F}});
	w.Frame();
	w.Frame();
	EXPECT_FALSE(w.HintVisible());
}

TEST(Hint, sits_at_the_bottom_center_of_the_window) {
	FocusWorld w;
	w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.Frame();
	const auto rect = w.hint.get<engine::ui::UIRect>().rect;
	// HeadlessPlatform's canvas is 1280x720.
	EXPECT_FLOAT_EQ(rect.x + rect.w / 2.0F, 640.0F);
	EXPECT_GT(rect.y, 720.0F / 2.0F);
	EXPECT_LE(rect.y + rect.h, 720.0F);
}

TEST(LookInFocus, leaving_range_also_hands_the_camera_yaw_to_the_avatar) {
	FocusWorld w;
	w.MakeKeyboard({1.0F, 0.0F, 0.0F});
	w.PressE();
	w.Look(kMouse100PxLeft);

	w.avatar.set<Transform>({.position = {-1.5F, 0.0F, 0.0F}});
	w.Frame();
	w.Frame();

	ASSERT_FALSE(w.FocusTarget());
	EXPECT_FLOAT_EQ(w.AvatarYaw(), kQuarterTurnLeft);
	EXPECT_FLOAT_EQ(w.CameraYaw(), 0.0F);
}
