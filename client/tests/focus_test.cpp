#include <gtest/gtest.h>

#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>

#include "client/avatar_input_module.hpp"
#include "client/focus_module.hpp"
#include "engine/fixed_step/fixed_step.hpp"
#include "engine/input/input_components.hpp"
#include "engine/platform/headless_platform.hpp"
#include "engine/platform/platform.hpp"
#include "engine/spatial/spatial_components.hpp"
#include "engine/ui/ui_components.hpp"
#include "shared/keyboard.hpp"
#include "shared/movement_module.hpp"
#include "shared/shared_module.hpp"

using engine::input::InputState;
using engine::input::TypedText;
using engine::spatial::Transform;
using trillek::client::Focus;
using trillek::client::InteractionRange;
using trillek::shared::Keyboard;
using trillek::shared::KeyboardInput;
using trillek::shared::Keystroke;
using trillek::shared::MoveIntent;
namespace KeyCode = engine::input::KeyCode;

namespace {

// A headless Client world: the Shared Module and the Client's avatar input and Focus modules over the Framework's
// HeadlessPlatform, with InputState and TypedText written directly each frame instead of polled. The Avatar stands at the
// origin with the default 2 m Interaction Range.
struct FocusWorld {
	engine::platform::HeadlessPlatform platform;
	flecs::world world;
	flecs::entity avatar;

	FocusWorld() {
		world.set<engine::platform::PlatformRef>({&platform});
		world.set<InputState>({});
		world.set<TypedText>({});
		world.set<engine::ui::UIFocus>({});
		world.import<engine::fixed_step::FixedStepModule>();
		world.import<trillek::shared::SharedModule>();
		world.import<trillek::client::AvatarInputModule>();
		avatar = world.entity()
					 .set<Transform>({})
					 .set<MoveIntent>({})
					 .set<trillek::shared::ViewAngles>({})
					 .set<trillek::shared::MoveSpeeds>({})
					 .set<InteractionRange>({});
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

	[[nodiscard]] flecs::entity FocusTarget() const { return avatar.target<Focus>(); }
};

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
