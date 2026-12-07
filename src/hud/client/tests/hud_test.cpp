// The HUD's hotbar and tools on the Netcode Harness's Client world (Seam 2): clicks write Build, Wire and Remove mode through the
// same paths as the keys, the highlights follow the modes, the anchored rects hold at the canvas size, a click on the
// HUD never reaches placement, and the wheel steps the Part type only when it should.

#include <cstdint>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include "building/client/build_mode_module.hpp"
#include "building/client/remove_mode_module.hpp"
#include "building/client/wire_mode_module.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "hud/client/hud_module.hpp"
#include "movement/client/input_gate.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/tests/netcode_harness.hpp"
#include "start_screen/client/start_scene.hpp"

namespace trillek::hud {
namespace {

using building::BuildMode;
using building::WireMode;
using engine::ui::Button;
using engine::ui::UIRect;
using netcode::HarnessClient;
namespace KeyCode = engine::input::KeyCode;

constexpr int kLeftButton = 0;

class Hud : public netcode::NetcodeHarness {
protected:
	HarnessClient& Join() {
		HarnessClient& client = AddClient();
		StepUntilAnswered(client);
		EXPECT_TRUE(client.Connection().OwnAvatar()) << "the own Avatar never spawned";
		return client;
	}

	static flecs::entity PartButtonFor(HarnessClient& client, const std::uint32_t index) {
		flecs::entity found;
		client.World().query<const PartButton>().each([&](const flecs::entity e, const PartButton& part) {
			if (part.index == index) {
				found = e;
			}
		});
		return found;
	}

	static flecs::entity ToolButtonFor(HarnessClient& client, const Tool tool) {
		flecs::entity found;
		client.World().query<const ToolButton>().each([&](const flecs::entity e, const ToolButton& button) {
			if (button.tool == tool) {
				found = e;
			}
		});
		return found;
	}

	static flecs::entity Named(HarnessClient& client, const char* name) { return client.World().lookup(name); }

	// A left click on the middle of `button`: down for a Frame, then up.
	void ClickOn(HarnessClient& client, const flecs::entity button) {
		const auto& rect = button.get<UIRect>().rect;
		client.Platform().mousePosition = {rect.x + rect.w / 2.0F, rect.y + rect.h / 2.0F};
		Step();
		client.Platform().buttonsDown[kLeftButton] = true;
		Step();
		client.Platform().buttonsDown[kLeftButton] = false;
		// One more, for the colors, which follow a mode change a Frame later.
		Step(2);
	}

	// A press of `key` for a Frame.
	void Tap(HarnessClient& client, const int key) {
		client.Platform().keysDown = {key};
		Step();
		client.Platform().keysDown = {};
		Step();
	}

	static const BuildMode& Build(HarnessClient& client) { return client.World().get<BuildMode>(); }
	static const WireMode& Wire(HarnessClient& client) { return client.World().get<WireMode>(); }
	static bool Removing(HarnessClient& client) { return client.World().get<building::RemoveMode>().active; }

	// A button's fill packed to one number, since Rgba has no ==.
	static std::uint32_t ColorOf(const flecs::entity button) {
		const auto& c = button.get<Button>().normal;
		return (std::uint32_t{c.r} << 24) | (std::uint32_t{c.g} << 16) | (std::uint32_t{c.b} << 8) | c.a;
	}

	// How many Structures the Server holds.
	[[nodiscard]] int ServerStructures() {
		int count = 0;
		TheServer().World().each(TheServer().World().id<building::Structure>(), [&](const flecs::entity structure) {
			count += structure.has(flecs::Prefab) ? 0 : 1;
		});
		return count;
	}

	// A left click in the middle of the window, off the HUD: the mouse moves there first, since a press the Frame the
	// pointer leaves a button is still the button's (click capture lags a Frame).
	void ClickOffHud(HarnessClient& client) {
		client.Platform().mousePosition = {640.0F, 360.0F};
		Step(2);
		client.Platform().buttonsDown[kLeftButton] = true;
		Step();
		client.Platform().buttonsDown[kLeftButton] = false;
		Step();
	}

	// Looks at the ground, with the cursor free and Build mode's Root Part chosen, so a click off the HUD places one.
	void AimAtGround(HarnessClient& client) {
		client.Platform().SetCursorLocked(true);
		client.Platform().mouseDelta = {0.0F, 50.0F};
		Step(5);
		client.Platform().mouseDelta = {0.0F, 0.0F};
		client.Platform().SetCursorLocked(false);
		Step(2);
	}
};

TEST_F(Hud, clicking_a_part_selects_it) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);

	ClickOn(client, PartButtonFor(client, 3));

	EXPECT_TRUE(Build(client).active);
	EXPECT_EQ(Build(client).selected, 3U);
}

TEST_F(Hud, the_hotbar_and_its_indicator_show_only_in_build_mode) {
	HarnessClient& client = Join();
	Step();
	const auto shown = [&] {
		return Named(client, "HangarSceneRoot::HudRoot::Hotbar").get<engine::ui::UIElement>().visible;
	};
	const auto indicatorShown = [&] {
		return Named(client, "HangarSceneRoot::HudRoot::PageIndicator").get<engine::ui::UIElement>().visible;
	};
	EXPECT_FALSE(shown());
	EXPECT_FALSE(indicatorShown());

	Tap(client, KeyCode::B);
	EXPECT_TRUE(shown());
	EXPECT_TRUE(indicatorShown());

	Tap(client, KeyCode::V);
	EXPECT_FALSE(shown()) << "Wire mode";
	Tap(client, KeyCode::Delete);
	EXPECT_FALSE(shown()) << "Remove mode";
}

TEST_F(Hud, a_hidden_hotbar_takes_no_clicks) {
	HarnessClient& client = Join();
	Step();

	ClickOn(client, PartButtonFor(client, 3));

	EXPECT_FALSE(Build(client).active);
	EXPECT_EQ(Build(client).selected, 0U);
}

// Straight to the path a click takes: a Frame with a picked end that names no Part would trip the Wire highlights.
TEST_F(Hud, choosing_a_part_clears_a_picked_wire_end) {
	HarnessClient& client = Join();
	building::SetWireMode(client.World(), true);
	client.World().get_mut<WireMode>().first = building::WireEnd{};

	building::SelectPart(client.World(), 2);

	EXPECT_FALSE(Wire(client).active);
	EXPECT_FALSE(Wire(client).first.has_value());
}

TEST_F(Hud, the_build_button_toggles_build_mode_and_leaves_wire_mode) {
	HarnessClient& client = Join();
	const flecs::entity build = ToolButtonFor(client, Tool::Build);

	ClickOn(client, build);
	EXPECT_TRUE(Build(client).active);

	ClickOn(client, build);
	EXPECT_FALSE(Build(client).active);

	Tap(client, KeyCode::V);
	ASSERT_TRUE(Wire(client).active);
	ClickOn(client, build);
	EXPECT_TRUE(Build(client).active);
	EXPECT_FALSE(Wire(client).active);
}

TEST_F(Hud, the_wire_button_toggles_wire_mode_and_leaves_build_mode) {
	HarnessClient& client = Join();
	const flecs::entity wire = ToolButtonFor(client, Tool::Wire);

	ClickOn(client, wire);
	EXPECT_TRUE(Wire(client).active);

	ClickOn(client, wire);
	EXPECT_FALSE(Wire(client).active);

	Tap(client, KeyCode::B);
	ASSERT_TRUE(Build(client).active);
	ClickOn(client, wire);
	EXPECT_TRUE(Wire(client).active);
	EXPECT_FALSE(Build(client).active);
}

TEST_F(Hud, the_remove_button_and_del_toggle_remove_mode_and_leave_the_others) {
	HarnessClient& client = Join();
	const flecs::entity remove = ToolButtonFor(client, Tool::Remove);
	const auto idle = ColorOf(ToolButtonFor(client, Tool::Build));

	ClickOn(client, remove);
	EXPECT_TRUE(Removing(client));
	EXPECT_NE(ColorOf(remove), idle) << "Remove is lit";
	ClickOn(client, remove);
	EXPECT_FALSE(Removing(client));
	EXPECT_EQ(ColorOf(remove), idle);

	Tap(client, KeyCode::B);
	ASSERT_TRUE(Build(client).active);
	Tap(client, KeyCode::Delete);
	EXPECT_TRUE(Removing(client));
	EXPECT_FALSE(Build(client).active);
	EXPECT_NE(ColorOf(remove), idle);

	ClickOn(client, ToolButtonFor(client, Tool::Wire));
	EXPECT_TRUE(Wire(client).active);
	EXPECT_FALSE(Removing(client));

	Tap(client, KeyCode::Delete);
	ASSERT_TRUE(Removing(client));
	ClickOn(client, ToolButtonFor(client, Tool::Build));
	EXPECT_TRUE(Build(client).active);
	EXPECT_FALSE(Removing(client));

	Tap(client, KeyCode::Delete);
	Tap(client, KeyCode::Delete);
	EXPECT_FALSE(Removing(client)) << "Del toggles";
}

TEST_F(Hud, escape_leaves_remove_mode) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::Delete);
	ASSERT_TRUE(Removing(client));

	Tap(client, KeyCode::Escape);

	EXPECT_FALSE(Removing(client));
}

TEST_F(Hud, in_remove_mode_a_click_removes_the_aimed_part_and_outside_it_does_not) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);
	Tap(client, KeyCode::Key1);
	AimAtGround(client);
	ClickOffHud(client);
	Step(10);
	ASSERT_EQ(ServerStructures(), 1) << "the setup places a Root Part where the Player is aiming";

	// In Build mode a click doesn't remove it.
	Step(5);
	ASSERT_EQ(ServerStructures(), 1);

	Tap(client, KeyCode::Delete);
	ASSERT_TRUE(Removing(client));
	ClickOffHud(client);
	Step(10);
	EXPECT_EQ(ServerStructures(), 0) << "the click in Remove mode removed the Part";
}

TEST_F(Hud, the_keys_still_pick_and_toggle_and_the_highlights_follow) {
	HarnessClient& client = Join();
	const flecs::entity cube = PartButtonFor(client, 1);
	const flecs::entity wedge = PartButtonFor(client, 2);
	const flecs::entity buildTool = ToolButtonFor(client, Tool::Build);
	const flecs::entity wireTool = ToolButtonFor(client, Tool::Wire);
	const auto idle = ColorOf(ToolButtonFor(client, Tool::Remove));
	ASSERT_EQ(ColorOf(wedge), idle);

	Tap(client, KeyCode::B);
	Tap(client, KeyCode::Key3);
	const auto lit = ColorOf(wedge);
	EXPECT_EQ(Build(client).selected, 2U);
	EXPECT_NE(lit, idle);
	EXPECT_EQ(ColorOf(cube), idle);
	EXPECT_EQ(ColorOf(buildTool), lit) << "the selected Part and the Build tool share orange";
	EXPECT_EQ(ColorOf(wireTool), idle);

	Tap(client, KeyCode::B);
	const auto chosen = ColorOf(wedge);
	EXPECT_NE(chosen, idle) << "chosen, though Build mode is off";
	EXPECT_NE(chosen, lit) << "but dimmer";
	EXPECT_EQ(ColorOf(buildTool), idle);

	Tap(client, KeyCode::V);
	EXPECT_NE(ColorOf(wireTool), idle);
	EXPECT_NE(ColorOf(wireTool), lit) << "Wire is green, not orange";
	EXPECT_EQ(ColorOf(buildTool), idle);
	EXPECT_EQ(ColorOf(wedge), chosen);
}

TEST_F(Hud, the_hud_is_anchored_to_the_canvas) {
	HarnessClient& client = Join();
	Step();
	const auto& platform = *client.World().get<engine::platform::PlatformRef>().ptr;
	const auto width = static_cast<float>(platform.Width());
	const auto height = static_cast<float>(platform.Height());

	const auto& hotbar = Named(client, "HangarSceneRoot::HudRoot::Hotbar").get<UIRect>().rect;
	EXPECT_FLOAT_EQ(hotbar.x + hotbar.w / 2.0F, width / 2.0F);
	EXPECT_FLOAT_EQ(hotbar.y + hotbar.h, height - 16.0F);

	const auto& tools = Named(client, "HangarSceneRoot::HudRoot::Tools").get<UIRect>().rect;
	EXPECT_FLOAT_EQ(tools.x, 16.0F);
	EXPECT_FLOAT_EQ(tools.y, 16.0F);

	// Every slot's button in a row inside the hotbar, all of it on the canvas.
	EXPECT_GE(hotbar.x, 0.0F);
	EXPECT_LE(hotbar.x + hotbar.w, width);
	float previousRight = hotbar.x;
	for (std::uint32_t i = 0; i < building::kPartTypeKeyCount; ++i) {
		const auto& rect = PartButtonFor(client, i).get<UIRect>().rect;
		EXPECT_GT(rect.x, previousRight - 0.01F) << "button " << i;
		EXPECT_GE(rect.x, hotbar.x);
		EXPECT_LE(rect.x + rect.w, hotbar.x + hotbar.w + 0.01F);
		previousRight = rect.x + rect.w;
	}

	const auto& build = ToolButtonFor(client, Tool::Build).get<UIRect>().rect;
	const auto& wire = ToolButtonFor(client, Tool::Wire).get<UIRect>().rect;
	const auto& remove = ToolButtonFor(client, Tool::Remove).get<UIRect>().rect;
	EXPECT_LT(build.x, wire.x);
	EXPECT_LT(wire.x, remove.x);
}

// The slot buttons, in order, as the hotbar shows them: the label of each, or "" for a hidden (empty) slot.
std::vector<std::string> HotbarLabels(HarnessClient& client) {
	std::vector<std::string> labels(building::kPartTypeKeyCount);
	client.World().query<const PartButton, const Button>().each([&](const flecs::entity e, const PartButton& part, const Button& button) {
		const auto* element = e.try_get<engine::ui::UIElement>();
		labels[part.slot] = element == nullptr || element->visible ? button.label : "";
	});
	return labels;
}

std::string IndicatorText(HarnessClient& client) {
	return client.World().lookup("HangarSceneRoot::HudRoot::PageIndicator").get<Button>().label;
}

const std::vector<std::string> kPageOne{"1 root", "2 cube", "3 wedge", "4 computer", "5 screen", "6 keyboard", "7 vidstand"};

TEST_F(Hud, page_one_shows_the_first_seven_part_types_each_after_its_key) {
	HarnessClient& client = Join();
	Step();

	const auto labels = HotbarLabels(client);
	ASSERT_EQ(labels.size(), 7U);
	EXPECT_EQ(labels.front(), "1 root");
	EXPECT_EQ(labels.back(), "7 vidstand");
	EXPECT_EQ(IndicatorText(client), "1/5");
}

TEST_F(Hud, tab_turns_the_page_wrapping_and_the_hotbar_shows_it) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);
	const auto pageOne = HotbarLabels(client);

	Tap(client, KeyCode::Tab);
	EXPECT_EQ(HotbarLabels(client), (std::vector<std::string>{"1 hub_floor", "2 hub_floor_marked", "3 hub_wall", "4 hub_ceiling", "5 hub_ramp", "6 wide_screen", "7 small_screen"}));
	EXPECT_EQ(IndicatorText(client), "2/5");

	Tap(client, KeyCode::Tab);
	EXPECT_EQ(HotbarLabels(client), (std::vector<std::string>{"1 tiny_screen", "2 computer_small", "3 console", "4 console_controls", "5 supercomputer", "6 lamp", "7 door_2x3"}));
	EXPECT_EQ(IndicatorText(client), "3/5");

	Tap(client, KeyCode::Tab);
	EXPECT_EQ(HotbarLabels(client), (std::vector<std::string>{"1 door_4x3", "2 door_6x4", "3 railing_1", "4 railing_5", "5 railing_corner", "6 drive", "7 button"}));
	EXPECT_EQ(IndicatorText(client), "4/5");

	Tap(client, KeyCode::Tab);
	EXPECT_EQ(HotbarLabels(client), (std::vector<std::string>{"1 door_3x3", "", "", "", "", "", ""}));
	EXPECT_EQ(IndicatorText(client), "5/5");

	Tap(client, KeyCode::Tab);
	EXPECT_EQ(HotbarLabels(client), pageOne) << "wraps to page 1, unchanged";
	EXPECT_EQ(IndicatorText(client), "1/5");
}

TEST_F(Hud, tab_keeps_the_slot_or_takes_the_last_filled_one) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);
	Tap(client, KeyCode::Key3);
	ASSERT_EQ(Build(client).selected, 2U);

	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, 9U) << "slot 3 of page 2";
	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, 16U) << "slot 3 of page 3";
	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, 23U) << "slot 3 of page 4";
	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, building::kPartTypes.size() - 1) << "slot 3 of page 5 is empty: the last filled one";
	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, 0U) << "and back, on the last one's slot 1";

	Tap(client, KeyCode::Key7);
	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, 13U) << "slot 7 of page 2";
	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, 20U) << "slot 7 of page 3";
	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, 27U) << "slot 7 of page 4";
	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, building::kPartTypes.size() - 1) << "slot 7 of page 5 is empty: the last filled one";
}

TEST_F(Hud, tab_does_nothing_outside_build_mode) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::Tab);
	EXPECT_EQ(Build(client).selected, 0U);
	EXPECT_EQ(IndicatorText(client), "1/5");
}

TEST_F(Hud, the_number_keys_pick_within_the_page_and_an_empty_slot_does_nothing) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);
	Tap(client, KeyCode::Tab);

	Tap(client, KeyCode::Key2);
	EXPECT_EQ(Build(client).selected, 8U) << "hub_floor_marked";
	Tap(client, KeyCode::Key5);
	EXPECT_EQ(Build(client).selected, 11U) << "hub_ramp";
	Tap(client, KeyCode::Key6);
	EXPECT_EQ(Build(client).selected, 12U) << "wide_screen";
	Tap(client, KeyCode::Key7);
	EXPECT_EQ(Build(client).selected, 13U) << "small_screen";

	Tap(client, KeyCode::Tab);
	Tap(client, KeyCode::Key5);
	EXPECT_EQ(Build(client).selected, 18U) << "supercomputer";
	Tap(client, KeyCode::Key6);
	EXPECT_EQ(Build(client).selected, 19U) << "lamp";
	Tap(client, KeyCode::Key7);
	EXPECT_EQ(Build(client).selected, 20U) << "door_2x3";

	Tap(client, KeyCode::Tab);
	Tap(client, KeyCode::Key2);
	EXPECT_EQ(Build(client).selected, 22U) << "door_6x4";
	Tap(client, KeyCode::Key5);
	EXPECT_EQ(Build(client).selected, 25U) << "railing_corner";
	Tap(client, KeyCode::Key6);
	EXPECT_EQ(Build(client).selected, 26U) << "drive";
	Tap(client, KeyCode::Key7);
	EXPECT_EQ(Build(client).selected, 27U) << "button";

	Tap(client, KeyCode::Tab);
	Tap(client, KeyCode::Key1);
	EXPECT_EQ(Build(client).selected, 28U) << "door_3x3";
	Tap(client, KeyCode::Key2);
	EXPECT_EQ(Build(client).selected, 28U) << "an empty slot does nothing";

	Tap(client, KeyCode::Tab);
	Tap(client, KeyCode::Key2);
	EXPECT_EQ(Build(client).selected, 1U) << "back on page 1 the keys are the old ones";
}

TEST_F(Hud, clicking_a_hub_button_selects_it_and_the_indicator_turns_the_page_without_placing) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);
	Tap(client, KeyCode::Key1);
	AimAtGround(client);
	const int before = ServerStructures();

	const flecs::entity indicator = Named(client, "HangarSceneRoot::HudRoot::PageIndicator");
	ClickOn(client, indicator);
	EXPECT_EQ(IndicatorText(client), "2/5");
	EXPECT_EQ(Build(client).selected, 7U);

	ClickOn(client, PartButtonFor(client, 10));
	EXPECT_EQ(Build(client).selected, 10U);
	EXPECT_TRUE(Build(client).active);

	ClickOn(client, indicator);
	ClickOn(client, indicator);
	ClickOn(client, indicator);
	ClickOn(client, indicator);
	EXPECT_EQ(IndicatorText(client), "1/5");
	Step(10);
	EXPECT_EQ(ServerStructures(), before) << "a click on the indicator never places a Part";
}

TEST_F(Hud, the_wheel_steps_across_the_pages_and_the_hotbar_follows) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);
	client.Platform().SetCursorLocked(true);
	const auto wheel = [&](const float y) {
		client.Platform().wheel = {0.0F, y};
		Step();
		client.Platform().wheel = {0.0F, 0.0F};
		Step();
	};

	for (int i = 0; i < 6; ++i) {
		wheel(-1.0F);
	}
	EXPECT_EQ(Build(client).selected, 6U);
	EXPECT_EQ(HotbarLabels(client), kPageOne);

	wheel(-1.0F);
	EXPECT_EQ(Build(client).selected, 7U);
	EXPECT_EQ(HotbarLabels(client).front(), "1 hub_floor") << "stepping past page 1 turns the page";
	EXPECT_EQ(IndicatorText(client), "2/5");

	wheel(1.0F);
	EXPECT_EQ(Build(client).selected, 6U);
	EXPECT_EQ(HotbarLabels(client), kPageOne) << "and back";

	for (int i = 0; i < 7; ++i) {
		wheel(1.0F);
	}
	EXPECT_EQ(Build(client).selected, building::kPartTypes.size() - 1) << "up from the first wraps to the last, on page 5";
	EXPECT_EQ(IndicatorText(client), "5/5");
}

TEST_F(Hud, the_hud_is_torn_down_on_the_start_screen_and_built_again_in_a_session) {
	HarnessClient& client = Join();
	ASSERT_TRUE(Named(client, "HangarSceneRoot::HudRoot"));

	engine::scene::ActivateScene<start_screen::StartSceneTag>(client.World());
	Step();
	EXPECT_FALSE(Named(client, "HangarSceneRoot::HudRoot"));
	EXPECT_FALSE(ToolButtonFor(client, Tool::Build)) << "a hidden button is still one a click can reach";
	EXPECT_FALSE(PartButtonFor(client, 0));

	engine::scene::ActivateScene<hangar::HangarSceneTag>(client.World());
	Step();
	Step();
	EXPECT_TRUE(Named(client, "HangarSceneRoot::HudRoot"));
	EXPECT_TRUE(ToolButtonFor(client, Tool::Build));
}

TEST_F(Hud, the_old_build_hint_is_gone) {
	HarnessClient& client = Join();

	Tap(client, KeyCode::B);

	EXPECT_FALSE(Named(client, "build_hint"));
	EXPECT_FALSE(client.World().lookup("HangarSceneRoot::build_hint"));
}

TEST_F(Hud, a_click_on_the_hud_never_places_a_part_though_the_same_click_off_it_does) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);
	Tap(client, KeyCode::Key1);
	AimAtGround(client);
	const int before = ServerStructures();

	// On the Root button, and twice on the Build button (off, then on again), the HUD takes the click.
	ClickOn(client, PartButtonFor(client, 0));
	Step(10);
	ClickOn(client, ToolButtonFor(client, Tool::Build));
	ClickOn(client, ToolButtonFor(client, Tool::Build));
	Step(10);
	ASSERT_TRUE(Build(client).active);
	EXPECT_EQ(ServerStructures(), before);

	// Off the HUD, in the middle of the window, the same aim places a Root Part, so the clicks above had something to
	// place.
	client.Platform().mousePosition = {640.0F, 360.0F};
	Step(2);
	client.Platform().buttonsDown[kLeftButton] = true;
	Step();
	client.Platform().buttonsDown[kLeftButton] = false;
	Step(10);
	EXPECT_EQ(ServerStructures(), before + 1);
}

TEST_F(Hud, the_wheel_steps_the_part_type_wrapping_in_build_mode_with_the_cursor_locked) {
	HarnessClient& client = Join();
	Tap(client, KeyCode::B);
	client.Platform().SetCursorLocked(true);
	ASSERT_EQ(Build(client).selected, 0U);

	client.Platform().wheel = {0.0F, -1.0F};
	Step();
	EXPECT_EQ(Build(client).selected, 1U);
	client.Platform().wheel = {0.0F, 0.0F};
	Step();

	client.Platform().wheel = {0.0F, 1.0F};
	Step();
	client.Platform().wheel = {0.0F, 1.0F};
	Step();
	EXPECT_EQ(Build(client).selected, building::kPartTypes.size() - 1) << "up from the first wraps to the last";
	client.Platform().wheel = {0.0F, -1.0F};
	Step();
	EXPECT_EQ(Build(client).selected, 0U) << "down from the last wraps to the first";
}

TEST_F(Hud, the_wheel_steps_nothing_outside_build_mode_with_the_cursor_free_or_with_alt_held) {
	HarnessClient& client = Join();
	client.Platform().SetCursorLocked(true);

	// Walk mode.
	client.Platform().wheel = {0.0F, -1.0F};
	Step(2);
	EXPECT_EQ(Build(client).selected, 0U);

	// Build mode, cursor free.
	client.Platform().SetCursorLocked(false);
	client.Platform().wheel = {0.0F, 0.0F};
	Tap(client, KeyCode::B);
	client.Platform().wheel = {0.0F, -1.0F};
	Step(2);
	EXPECT_EQ(Build(client).selected, 0U);

	// Build mode, cursor locked, Alt held.
	client.Platform().SetCursorLocked(true);
	client.Platform().keysDown = {KeyCode::LeftAlt};
	Step(2);
	EXPECT_EQ(Build(client).selected, 0U);

	// The Pause menu open.
	client.Platform().keysDown = {};
	client.Platform().wheel = {0.0F, 0.0F};
	Step();
	client.Platform().SetCursorLocked(true);
	client.World().add<movement::MenuOpen>();
	client.Platform().wheel = {0.0F, -1.0F};
	Step(2);
	EXPECT_EQ(Build(client).selected, 0U);
}

std::string TextOf(HarnessClient& client, const char* name) {
	return client.World().lookup(name).get<engine::ui::Label>().text;
}

TEST_F(Hud, the_mode_label_and_hints_follow_the_mode_and_the_selected_part) {
	HarnessClient& client = Join();
	Step();
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::ModeLabel"), "Walk");
	EXPECT_NE(TextOf(client, "HangarSceneRoot::HudRoot::Hints").find("hold Alt"), std::string::npos);

	Tap(client, KeyCode::B);
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::ModeLabel"), "Build");
	EXPECT_NE(TextOf(client, "HangarSceneRoot::HudRoot::Hints").find("= / - height"), std::string::npos) << "the Root Part";
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::Hints").find("T attach"), std::string::npos);

	Tap(client, KeyCode::Key3);
	EXPECT_NE(TextOf(client, "HangarSceneRoot::HudRoot::Hints").find("T attach"), std::string::npos) << "another Part";
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::Hints").find("height"), std::string::npos);

	Tap(client, KeyCode::V);
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::ModeLabel"), "Wire");
	EXPECT_NE(TextOf(client, "HangarSceneRoot::HudRoot::Hints").find("Escape cancel"), std::string::npos);

	Tap(client, KeyCode::Delete);
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::ModeLabel"), "Remove");
	EXPECT_NE(TextOf(client, "HangarSceneRoot::HudRoot::Hints").find("remove the aimed Part"), std::string::npos);
}

TEST_F(Hud, the_wire_state_text_follows_wire_mode_and_the_picked_end) {
	HarnessClient& client = Join();
	Step();
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::WireState"), "");

	// A Root Part to pick, since a picked end must name a real Part.
	Tap(client, KeyCode::B);
	Tap(client, KeyCode::Key1);
	AimAtGround(client);
	ClickOffHud(client);
	Step(10);
	flecs::entity structure;
	client.World().each(client.World().id<building::Structure>(), [&](const flecs::entity e) { structure = e; });
	ASSERT_TRUE(structure) << "the setup places a Root Part";

	Tap(client, KeyCode::V);
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::WireState"), "aim at a Part to start a Wire");

	client.World().get_mut<WireMode>().first =
		building::WireEnd{.structure = structure.get<netcode::NetworkId>(), .anchor = {}};
	Step();
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::WireState"), "first end picked: aim at the second Part");

	Tap(client, KeyCode::B);
	client.World().get_mut<WireMode>().first.reset();
	Step();
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::WireState"), "");
}

TEST_F(Hud, the_cursor_tag_says_when_and_why_the_cursor_is_free) {
	HarnessClient& client = Join();
	client.Platform().SetCursorLocked(true);
	Step(2);
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::CursorTag"), "");

	client.Platform().SetCursorLocked(false);
	Step(2);
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::CursorTag"), "cursor free (RMB)");

	client.Platform().SetCursorLocked(true);
	client.Platform().keysDown = {KeyCode::LeftAlt};
	Step(2);
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::CursorTag"), "CURSOR FREE (Alt)");

	client.Platform().keysDown = {};
	Step(2);
	EXPECT_EQ(TextOf(client, "HangarSceneRoot::HudRoot::CursorTag"), "");
}

TEST_F(Hud, the_labels_are_anchored_to_the_canvas) {
	HarnessClient& client = Join();
	Step();
	const auto& platform = *client.World().get<engine::platform::PlatformRef>().ptr;
	const auto width = static_cast<float>(platform.Width());

	const auto& mode = Named(client, "HangarSceneRoot::HudRoot::ModeLabel").get<UIRect>().rect;
	EXPECT_FLOAT_EQ(mode.x + mode.w / 2.0F, width / 2.0F);
	EXPECT_FLOAT_EQ(mode.y, 16.0F);

	const auto& wire = Named(client, "HangarSceneRoot::HudRoot::WireState").get<UIRect>().rect;
	EXPECT_FLOAT_EQ(wire.x + wire.w / 2.0F, width / 2.0F);
	EXPECT_GE(wire.y, mode.y + mode.h) << "below the mode";

	const auto& hints = Named(client, "HangarSceneRoot::HudRoot::Hints").get<UIRect>().rect;
	const auto& hotbar = Named(client, "HangarSceneRoot::HudRoot::Hotbar").get<UIRect>().rect;
	EXPECT_FLOAT_EQ(hints.x + hints.w / 2.0F, width / 2.0F);
	EXPECT_LE(hints.y + hints.h, hotbar.y) << "above the hotbar";

	const auto& tag = Named(client, "HangarSceneRoot::HudRoot::CursorTag").get<UIRect>().rect;
	EXPECT_FLOAT_EQ(tag.x + tag.w, width - 16.0F);
	EXPECT_FLOAT_EQ(tag.y, 16.0F);
}

TEST(HudText, the_hints_list_what_a_mode_does_not_how_to_enter_or_leave_it) {
	EXPECT_NE(HudHints(HudMode::Remove, true, false).find("left click"), std::string::npos);
	EXPECT_NE(HudHints(HudMode::Build, true, false).find("Tab page"), std::string::npos);
	EXPECT_NE(HudHints(HudMode::Build, false, false).find("Tab page"), std::string::npos);
	const std::string walk = HudHints(HudMode::Walk, true, false);
	for (const char* part : {"Alt", "right click"}) {
		EXPECT_NE(walk.find(part), std::string::npos) << part;
	}
	for (const HudMode mode : {HudMode::Walk, HudMode::Build, HudMode::Wire, HudMode::Remove}) {
		for (const bool root : {true, false}) {
			for (const bool held : {true, false}) {
				const std::string hints = HudHints(mode, root, held);
				for (const char* entering : {"leave", "B build", "V wire", "Remove mode"}) {
					EXPECT_EQ(hints.find(entering), std::string::npos) << hints << " mentions " << entering;
				}
			}
		}
	}
}

TEST(HudText, build_hints_offer_a_hold_and_while_held_the_nudge_and_release) {
	EXPECT_NE(HudHints(HudMode::Build, false, false).find("H hold"), std::string::npos);
	EXPECT_NE(HudHints(HudMode::Build, false, false).find("F flip"), std::string::npos);
	EXPECT_EQ(HudHints(HudMode::Build, true, false).find("F flip"), std::string::npos) << "a Root Part doesn't flip";
	const std::string held = HudHints(HudMode::Build, false, true);
	for (const char* part : {"nudge", "release", "T attach", "F flip"}) {
		EXPECT_NE(held.find(part), std::string::npos) << part;
	}
	EXPECT_EQ(held.find("H hold"), std::string::npos);
	EXPECT_NE(HudHints(HudMode::Build, true, true).find("= / - height"), std::string::npos);
}

} // namespace
} // namespace trillek::hud
