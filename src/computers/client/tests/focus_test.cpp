#include <gtest/gtest.h>

#include <cmath>
#include <format>
#include <string>
#include <vector>

#include <flecs.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "aim/aim.hpp"
#include "aim/client/aim_client_module.hpp"
#include "avatar/avatar_module.hpp"
#include "building/building_module.hpp"
#include "building/part.hpp"
#include "building/structure.hpp"
#include "building/wiring.hpp"
#include "computers/client/focus_camera.hpp"
#include "computers/client/focus_module.hpp"
#include "computers/computer_module.hpp"
#include "computers/focus.hpp"
#include "computers/keyboard.hpp"
#include "computers/screen.hpp"
#include "engine/engine.hpp"
#include "engine/physics/jolt/jolt_module.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "movement/client/input_gate.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/encoding.hpp"

using engine::input::InputState;
using engine::input::TypedText;
using engine::render::Material;
using engine::spatial::Transform;
using trillek::aim::InteractionRange;
using trillek::computers::Focus;
using trillek::computers::FocusHint;
using trillek::computers::Keyboard;
using trillek::computers::Keystroke;
using trillek::movement::MoveIntent;
using trillek::movement::ViewAngles;
using trillek::netcode::NetworkId;
using trillek::netcode::OutgoingCommands;
namespace KeyCode = engine::input::KeyCode;

namespace {

// A headless Client world with the Framework's default Canvas, and its Jolt physics so the Aim's eye ray hits real
// bodies: movement, the Computer Module for both worlds (no Computer runs on a Client), and the Client's avatar input
// and Focus modules, with InputState, TypedText and the cursor lock written directly each frame instead of polled. The Avatar is the
// Client's own: a character standing at the origin on a floor, facing yaw 0 (-Z) with level pitch, with the default
// 3 m Interaction Range and its Camera child at eye height. The hint label waits hidden. Nothing is connected: the
// Commands a frame queues stay in OutgoingCommands for the test to read.
struct FocusWorld {
	flecs::world world;
	flecs::entity avatar;
	flecs::entity camera;
	flecs::entity hint;

	FocusWorld() {
		world.component<engine::window::Canvas>();
		world.set<engine::window::Canvas>({});
		world.component<engine::input::InputSample>();
		world.set<engine::input::InputSample>({});
		world.component<engine::input::CursorLock>();
		world.set<engine::input::CursorLock>({});
		world.component<InputState>();
		world.set<InputState>({});
		world.component<TypedText>();
		world.set<TypedText>({});
		// What the EngineContext and the render and UI Modules would register: Prediction's systems carry Pausable, and
		// this world's entities hold the render and UI components the Aim, the hint and the camera use.
		world.component<engine::ecs::Pausable>();
		world.component<engine::render::Material>();
		world.component<engine::render::UseMesh>();
		world.component<engine::render::RendererRef>();
		world.set<engine::render::RendererRef>({});
		world.component<engine::render::Camera>();
		world.component<engine::ui::UIRect>();
		world.component<engine::ui::UIElement>();
		world.component<engine::ui::Label>();
		// Before the fixed step Module, which names the scene types without importing their Module.
		world.import<engine::scene::SceneManagementModule>();
		world.import<engine::core::CoreModule>();
		world.import<engine::fixed_step::FixedStepModule>();
		world.import<engine::spatial::SpatialModule>();
		world.import<engine::physics::PhysicsModule>();
		world.import<engine::physics::jolt::JoltModule>();
		world.import<trillek::movement::MovementModule>();
		world.import<trillek::computers::ComputerModule>();
		world.import<trillek::building::BuildingModule>();
		world.import<trillek::movement::AvatarInputModule>();
		MakeBox("floor", {0.0F, -0.1F, 0.0F}, {50.0F, 0.1F, 50.0F});
		avatar = world.entity()
					 .set<Transform>({})
					 .set<MoveIntent>({})
					 .set<trillek::movement::ViewAngles>({})
					 .set<trillek::movement::MoveSpeeds>({})
					 .set<InteractionRange>({})
					 .set<engine::physics::CharacterBody>({})
					 .set<engine::physics::CollisionShape>(Capsule())
					 .add<trillek::movement::OwnAvatar>();
		camera = world.entity()
					 .child_of(avatar)
					 .set<Transform>({.position = {0.0F, InteractionRange{}.eyeHeight, 0.0F}})
					 .set<engine::render::Camera>({});
		hint = world.entity()
				   .add<FocusHint>()
				   .set<engine::ui::UIRect>({{.w = 200.0F, .h = 40.0F}})
				   .set<engine::ui::UIElement>({.visible = false})
				   .set<engine::ui::Label>({});
		Frame();
	}

	// An Avatar's capsule, its feet at the entity's origin.
	static engine::physics::CollisionShape Capsule() {
		return {
			.type = engine::physics::ShapeType::Capsule,
			.capsule_radius = 0.3F,
			.capsule_height = 1.2F,
			.offset = {0.0F, 0.9F, 0.0F},
		};
	}

	// A static box body centered at `position`, white.
	flecs::entity MakeBox(const char* name, const glm::vec3 position, const glm::vec3 halfExtents) {
		return world.entity(name)
			.set<Transform>({.position = position})
			.set<engine::physics::RigidBody>({.motion_type = engine::physics::MotionType::Static})
			.set<engine::physics::CollisionShape>({.box_half_extents = halfExtents})
			.set<Material>({.color = kWhite});
	}

	// A stand like a Vidstand: a static box 2 m tall standing on the floor at `position`, as the Part at the anchor
	// (0, 0, 0) of its own Structure, with a Keyboard inside it that the Server has bound, as every Keyboard is once
	// the Client joins. Returns the Keyboard. Two Frames later its body is in the physics world and the Aim has been
	// cast at it.
	flecs::entity MakeKeyboard(const glm::vec3 position) {
		const std::uint32_t id = ++lastId;
		const flecs::entity structure = world.entity(std::format("structure_{}", id).c_str())
											.set<Transform>({})
											.set<NetworkId>({kStructureIdBase + id})
											.set<trillek::building::PartList>({{{.type = "vidstand", .anchor = {}}}});
		const flecs::entity stand =
			world.entity(trillek::building::PartName({}).c_str())
				.child_of(structure)
				.set<Transform>({.position = position + glm::vec3{0.0F, 1.0F, 0.0F}})
				.set<engine::physics::RigidBody>({.motion_type = engine::physics::MotionType::Static})
				.set<engine::physics::CollisionShape>({.box_half_extents = {0.25F, 1.0F, 0.25F}})
				.set<Material>({.color = kWhite})
				.add<engine::render::UseMesh>(world.entity())
				.set<trillek::building::PartType>({});
		const flecs::entity keyboard = world.entity().child_of(stand).add<Keyboard>().set<NetworkId>({id});
		Frame();
		Frame();
		return keyboard;
	}

	// Plugs a Screen into `keyboard`'s Computer at `slot`, as a Part prefab authors it, `offset` from the stand's origin
	// (a Vidstand's Screen is 1 m below it, facing +Z). The Computer and the Keyboard's own wiring are added the first time.
	flecs::entity
	AddScreen(const flecs::entity keyboard, const std::uint32_t slot, const glm::vec3 offset = {0.0F, -1.0F, 0.0F}) {
		const flecs::entity stand = keyboard.parent();
		flecs::entity computer = keyboard.target<trillek::computers::WiredTo>();
		if (!computer) {
			computer = world.entity().child_of(stand).set<trillek::computers::Computer>({});
			keyboard.add<trillek::computers::WiredTo>(computer).set<trillek::computers::DeviceSlot>({1});
		}
		const flecs::entity screen = world.entity()
										 .child_of(stand)
										 .set<Transform>({.position = offset})
										 .add<trillek::computers::Screen>()
										 .set<trillek::computers::DeviceSlot>({slot})
										 .add<trillek::computers::WiredTo>(computer);
		Frame();
		return screen;
	}

	// Structure Network Ids sit apart from the Keyboards', so a mix-up between them fails a test.
	static constexpr std::uint32_t kStructureIdBase = 1000;
	std::uint32_t lastId = 0;
	// How long each Frame lasts. A Tick's worth by default, so each Frame runs one Tick.
	float frameSeconds = 1.0F / 60.0F;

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
		engine::fixed_step::RunFrame(world, frameSeconds);
		for (auto& key : world.get_mut<InputState>().keys) {
			key.pressed = false;
			key.repeat = false;
		}
		world.get_mut<TypedText>().text.clear();
	}

	// Locks the cursor, as the window reports it and the Client has asked for it.
	void LockCursor() {
		world.get_mut<engine::input::CursorLock>().wanted = true;
		world.get_mut<engine::input::InputSample>().cursor_locked = true;
	}

	void PressE() { Frame({KeyCode::E}, {}, "e"); }

	// One frame of mouse motion with the cursor locked, `dx` pixels to the right.
	void Look(const float dx) {
		LockCursor();
		world.get_mut<InputState>().mouse.raw_relative = {.x = dx, .y = 0.0F};
		Frame();
		world.get_mut<InputState>().mouse.raw_relative = {};
	}

	// Turns the Avatar to `yaw` and lets the Aim follow.
	void Face(const float yaw) {
		avatar.set<ViewAngles>({.yaw = yaw});
		Frame();
		Frame();
	}

	[[nodiscard]] glm::vec3 CameraPosition() const { return camera.get<Transform>().position; }
	[[nodiscard]] glm::vec3 CameraRotation() const { return camera.get<Transform>().rotation; }
	[[nodiscard]] float CameraYaw() const { return camera.get<Transform>().rotation.y; }
	[[nodiscard]] float AvatarYaw() const { return avatar.get<ViewAngles>().yaw; }
	[[nodiscard]] bool HintVisible() const { return hint.get<engine::ui::UIElement>().visible; }
	[[nodiscard]] std::string HintText() const { return hint.get<engine::ui::Label>().text; }

	[[nodiscard]] flecs::entity FocusTarget() const { return avatar.target<Focus>(); }

	static constexpr engine::core::Rgba kWhite{.r = 255, .g = 255, .b = 255, .a = 255};
};

bool IsWhite(const engine::core::Rgba color) {
	return color.r == 255 && color.g == 255 && color.b == 255 && color.a == 255;
}

// Straight ahead of the Avatar at the origin, facing -Z: 2 m away, and 4 m, past the 3 m Interaction Range.
constexpr glm::vec3 kAhead{0.0F, 0.0F, -2.0F};
constexpr glm::vec3 kFarAhead{0.0F, 0.0F, -4.0F};
// Off to the Avatar's right and nearer than kAhead, but not where it looks.
constexpr glm::vec3 kNearRight{1.2F, 0.0F, -0.8F};
// Yaw that turns the Avatar from facing kAhead to facing well away from it.
constexpr float kLookAway = 2.0F;

// 100 pixels of mouse motion to the left, at kLookSensitivity (0.0025 rad/px): a quarter radian to the left, which
// is a positive yaw.
constexpr float kMouse100PxLeft = -100.0F;
constexpr float kQuarterTurnLeft = 0.25F;

// The names of the Action Commands queued so far, in order.
std::vector<std::string> Sent(const flecs::world& world) {
	std::vector<std::string> names;
	for (const auto& action : world.get<OutgoingCommands>().actions) {
		names.push_back(action.command);
	}
	return names;
}

// Every keystroke the queued Type Commands carry, in order.
std::vector<Keystroke> Typed(const flecs::world& world) {
	std::vector<Keystroke> keystrokes;
	for (const auto& action : world.get<OutgoingCommands>().actions) {
		if (action.command != "type") {
			continue;
		}
		trillek::computers::Type type;
		EXPECT_TRUE(
			trillek::netcode::DecodeValue(world, world.component<trillek::computers::Type>(), &type, action.value)
		);
		keystrokes.append_range(type.keystrokes);
	}
	return keystrokes;
}

} // namespace

TEST(EnterFocus, e_with_the_aim_on_a_keyboard_in_range_puts_the_avatar_in_focus_on_it) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.PressE();
	EXPECT_EQ(w.FocusTarget(), keyboard);
}

TEST(EnterFocus, e_on_a_keyboard_beyond_the_interaction_range_does_nothing) {
	FocusWorld w;
	w.MakeKeyboard(kFarAhead);
	w.PressE();
	EXPECT_FALSE(w.FocusTarget());
}

TEST(EnterFocus, e_uses_the_aimed_keyboard_not_the_nearest) {
	FocusWorld w;
	w.MakeKeyboard(kNearRight);
	const auto aimed = w.MakeKeyboard(kAhead);
	w.PressE();
	EXPECT_EQ(w.FocusTarget(), aimed);
}

TEST(EnterFocus, e_with_a_keyboard_in_range_but_not_aimed_at_does_nothing) {
	FocusWorld w;
	w.MakeKeyboard(kNearRight);
	w.PressE();
	EXPECT_FALSE(w.FocusTarget());
}

TEST(EnterFocus, the_own_avatar_never_blocks_the_aim) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	// The eye is inside the own Avatar's capsule, which a ray would hit at once if it didn't pass through.
	EXPECT_EQ(trillek::aim::AimedEntity(w.world), keyboard.parent());
}

TEST(EnterFocus, another_avatar_blocks_the_aim_like_a_wall) {
	FocusWorld w;
	// As a Client holds every Avatar but its own: no character body, placed by Replication alone.
	const auto other = w.world.entity("other")
						   .add<trillek::avatar::Avatar>()
						   .set<Transform>({.position = {0.0F, 0.0F, -1.0F}})
						   .set<engine::physics::CollisionShape>(FocusWorld::Capsule());
	w.MakeKeyboard(kAhead);
	EXPECT_EQ(trillek::aim::AimedEntity(w.world), other);
	w.PressE();
	EXPECT_FALSE(w.FocusTarget());
}

TEST(EnterFocus, the_entering_e_is_not_typed) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.PressE();
	ASSERT_EQ(w.FocusTarget(), keyboard);
	EXPECT_TRUE(Typed(w.world).empty());
}

TEST(EnterFocus, entering_sends_enter_focus_naming_the_part_and_notes_its_tick) {
	FocusWorld w;
	w.MakeKeyboard({-1.5F, 0.0F, 0.0F});
	const auto keyboard = w.MakeKeyboard(kAhead);
	const std::uint64_t tick = w.world.get<engine::fixed_step::FixedStepState>().tick;
	w.PressE();

	const auto& actions = w.world.get<OutgoingCommands>().actions;
	ASSERT_EQ(Sent(w.world), std::vector<std::string>{"enter_focus"});
	trillek::computers::EnterFocus enter;
	ASSERT_TRUE(
		trillek::netcode::DecodeValue(
			w.world,
			w.world.component<trillek::computers::EnterFocus>(),
			&enter,
			actions[0].value
		)
	);
	EXPECT_EQ(enter.structure, keyboard.parent().parent().get<NetworkId>());
	EXPECT_EQ(enter.anchor, trillek::building::Cell{});
	EXPECT_EQ(actions[0].tick, tick);
	EXPECT_EQ(w.world.get<trillek::computers::LastFocusCommand>().tick, tick);
}

TEST(EnterFocus, a_keyboard_the_server_has_not_bound_cannot_be_entered) {
	FocusWorld w;
	w.MakeKeyboard(kAhead).remove<NetworkId>();
	w.PressE();
	EXPECT_FALSE(w.FocusTarget());
	EXPECT_TRUE(Sent(w.world).empty());
}

TEST(InFocus, w_writes_zero_move_axes_and_is_typed_instead) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
	w.Frame({KeyCode::W}, {}, "w");
	ASSERT_EQ(w.avatar.get<MoveIntent>().axes, glm::vec2(0.0F, 1.0F));

	w.PressE();
	w.Frame({KeyCode::W}, {}, "w");

	EXPECT_EQ(w.avatar.get<MoveIntent>().axes, glm::vec2(0.0F));
	EXPECT_EQ(Typed(w.world), std::vector<Keystroke>({{.scancode = 'W', .keycode = 'w'}}));
}

TEST(InFocus, typing_and_editing_keys_arrive_in_order_with_the_librarys_codes_and_modifiers) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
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
	EXPECT_EQ(Typed(w.world), expected);
}

TEST(InFocus, each_frame_of_typing_is_one_type_command) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
	w.PressE();
	w.Frame({}, {}, "ab");
	w.Frame();
	w.Frame({KeyCode::Return}, {}, "c");

	EXPECT_EQ(Sent(w.world), (std::vector<std::string>{"enter_focus", "type", "type"}));
}

TEST(InFocus, a_shifted_symbol_is_sent_on_its_unshifted_key) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
	w.PressE();
	w.Frame({}, {KeyCode::RightShift}, "!");
	EXPECT_EQ(Typed(w.world), std::vector<Keystroke>({{.scancode = '1', .keycode = '!', .modifiers = 0x1}}));
}

TEST(LeaveFocus, esc_leaves_focus_sends_leave_focus_types_nothing_and_keeps_the_cursor_lock) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.LockCursor();
	w.PressE();
	ASSERT_EQ(w.FocusTarget(), keyboard);

	w.Frame({KeyCode::Escape});

	EXPECT_FALSE(w.FocusTarget());
	EXPECT_EQ(Sent(w.world), (std::vector<std::string>{"enter_focus", "leave_focus"}));
	EXPECT_TRUE(w.world.get<engine::input::CursorLock>().wanted);
}

TEST(LeaveFocus, esc_in_the_same_client_tick_as_entering_does_nothing) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.frameSeconds = 1.0F / 240.0F;
	w.PressE();
	w.Frame({KeyCode::Escape});

	EXPECT_EQ(w.FocusTarget(), keyboard);
	EXPECT_EQ(Sent(w.world), std::vector<std::string>{"enter_focus"});

	// Once a Tick has run, Esc leaves as usual.
	w.frameSeconds = 1.0F / 60.0F;
	w.Frame();
	w.Frame({KeyCode::Escape});
	EXPECT_FALSE(w.FocusTarget());
}

TEST(LeaveFocus, destroying_the_keyboard_ends_focus) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.PressE();
	ASSERT_TRUE(w.FocusTarget());

	keyboard.destruct();
	w.Frame({}, {}, "x");

	EXPECT_FALSE(w.avatar.has<Focus>(flecs::Wildcard));
}

TEST(InFocus, looking_away_keeps_focus) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.PressE();
	ASSERT_EQ(w.FocusTarget(), keyboard);

	w.Look(kMouse100PxLeft * 8.0F);
	w.Frame();

	EXPECT_EQ(w.FocusTarget(), keyboard);
	EXPECT_EQ(Sent(w.world), std::vector<std::string>{"enter_focus"});
}

TEST(LookInFocus, out_of_focus_mouse_motion_turns_the_avatar) {
	FocusWorld w;
	w.Look(kMouse100PxLeft);
	EXPECT_FLOAT_EQ(w.AvatarYaw(), kQuarterTurnLeft);
	EXPECT_FLOAT_EQ(w.CameraYaw(), 0.0F);
}

TEST(LookInFocus, in_focus_mouse_motion_turns_only_the_camera) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
	w.PressE();
	w.Look(kMouse100PxLeft);

	EXPECT_FLOAT_EQ(w.CameraYaw(), kQuarterTurnLeft);
	EXPECT_FLOAT_EQ(w.AvatarYaw(), 0.0F);
	EXPECT_FLOAT_EQ(w.avatar.get<Transform>().rotation.y, 0.0F);
}

TEST(LookInFocus, leaving_with_esc_turns_the_avatar_to_where_the_camera_looked) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
	w.PressE();
	w.Look(kMouse100PxLeft);

	w.Frame({KeyCode::Escape});

	EXPECT_FLOAT_EQ(w.AvatarYaw(), kQuarterTurnLeft);
	EXPECT_FLOAT_EQ(w.CameraYaw(), 0.0F);
}

TEST(LookInFocus, the_keyboard_going_away_also_hands_the_camera_yaw_to_the_avatar) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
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
	w.MakeKeyboard(kAhead);
	w.PressE();
	w.Look(kMouse100PxLeft);

	w.Frame({KeyCode::Escape});

	// 3.25 rad wraps into [-pi, pi).
	EXPECT_NEAR(w.AvatarYaw(), 3.25F - 2.0F * glm::pi<float>(), 1e-5F);
}

// The default Camera field of view is 60 degrees. A Vidstand's Screen face is about 0.3 m tall, so the camera stops
// about a third of a meter off it, nearly straight ahead since the face is tilted back a little (-0.12 rad of pitch).
constexpr float kOneSecond = 60.0F;

TEST(FocusCamera, entering_focus_on_a_keyboard_with_a_screen_eases_the_camera_to_frame_it) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.AddScreen(keyboard, 5);
	w.PressE();
	w.Frame();
	const glm::vec3 early = w.CameraPosition();
	for (int i = 0; i < kOneSecond; ++i) {
		w.Frame();
	}

	// Mid-ease it has left the eye but not arrived.
	EXPECT_LT(early.y, InteractionRange{}.eyeHeight);
	EXPECT_GT(early.y, 1.0F);
	const glm::vec3 position = w.CameraPosition();
	EXPECT_NEAR(position.x, 0.0F, 1e-3F);
	EXPECT_NEAR(position.y, 1.0F, 0.05F);
	EXPECT_NEAR(position.z, -1.5F, 0.1F);
	EXPECT_NEAR(w.CameraRotation().y, 0.0F, 1e-3F);
	EXPECT_NEAR(w.CameraRotation().x, -0.12F, 0.01F);
	EXPECT_FLOAT_EQ(w.AvatarYaw(), 0.0F);
}

TEST(FocusCamera, focus_on_a_keyboard_with_no_screen_leaves_the_camera_alone) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
	const glm::vec3 before = w.CameraPosition();
	w.PressE();
	for (int i = 0; i < kOneSecond; ++i) {
		w.Frame();
	}

	ASSERT_NE(w.FocusTarget(), flecs::entity{});
	EXPECT_EQ(w.CameraPosition(), before);
	EXPECT_EQ(w.CameraRotation(), glm::vec3{0.0F});
}

TEST(FocusCamera, mouse_look_is_off_while_the_screen_is_framed) {
	FocusWorld w;
	w.AddScreen(w.MakeKeyboard(kAhead), 5);
	w.PressE();
	for (int i = 0; i < kOneSecond; ++i) {
		w.Frame();
	}
	const glm::vec3 framed = w.CameraRotation();

	w.Look(kMouse100PxLeft);
	w.Frame();
	w.Frame({KeyCode::Escape});

	EXPECT_EQ(w.CameraRotation().y, framed.y);
	EXPECT_FLOAT_EQ(w.AvatarYaw(), 0.0F);
}

TEST(FocusCamera, leaving_focus_eases_back_to_where_the_player_was_looking) {
	FocusWorld w;
	w.AddScreen(w.MakeKeyboard(kAhead), 5);
	w.avatar.set<ViewAngles>({.pitch = -0.1F});
	w.Frame();
	const glm::vec3 look = w.CameraRotation();
	w.PressE();
	for (int i = 0; i < kOneSecond; ++i) {
		w.Frame();
	}

	w.Frame({KeyCode::Escape});
	for (int i = 0; i < 12; ++i) {
		w.Frame();
	}
	const glm::vec3 midway = w.CameraPosition();
	for (int i = 0; i < kOneSecond; ++i) {
		w.Frame();
	}

	EXPECT_NEAR(w.CameraRotation().x, look.x, 1e-5F);
	EXPECT_NEAR(w.CameraRotation().y, 0.0F, 1e-5F);
	EXPECT_NEAR(w.CameraPosition().y, InteractionRange{}.eyeHeight, 1e-5F);
	EXPECT_NEAR(w.CameraPosition().z, 0.0F, 1e-5F);
	EXPECT_LT(midway.y, InteractionRange{}.eyeHeight - 0.05F);
	EXPECT_GT(midway.y, 1.1F);
}

TEST(FocusCamera, the_lowest_slot_screen_is_the_one_framed) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.AddScreen(keyboard, 5);
	w.AddScreen(keyboard, 2, {0.5F, -1.0F, 0.0F});
	w.PressE();
	for (int i = 0; i < kOneSecond; ++i) {
		w.Frame();
	}

	EXPECT_NEAR(w.CameraPosition().x, 0.5F, 1e-3F);
}

TEST(FocusCamera, a_screen_on_another_computer_is_not_framed) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.AddScreen(keyboard, 5);
	const auto other = w.MakeKeyboard({4.0F, 0.0F, -2.0F});
	const auto stray = w.AddScreen(other, 0, {0.0F, -1.0F, 0.0F});
	stray.remove<trillek::computers::WiredTo>(flecs::Wildcard);
	w.PressE();
	for (int i = 0; i < kOneSecond; ++i) {
		w.Frame();
	}

	EXPECT_NEAR(w.CameraPosition().x, 0.0F, 1e-3F);
}

TEST(FocusCamera, a_screen_part_wired_to_the_keyboards_computer_is_framed) {
	using trillek::building::Cell;
	FocusWorld w;
	// A Keyboard Part (anchor 0,0,0) wired to a Computer Part (0,1,0) that a Screen Part (0,2,0) is wired to as well. None
	// of the Devices is authored wired, as when a Player builds them one Part at a time.
	const auto keyboard = w.MakeKeyboard(kAhead);
	const flecs::entity structure = keyboard.parent().parent();
	const auto makePart = [&](const Cell& anchor, const glm::vec3 position) {
		return w.world.entity(trillek::building::PartName(anchor).c_str())
			.child_of(structure)
			.set<Transform>({.position = position})
			.set<trillek::building::PartType>({});
	};
	const flecs::entity computerPart = makePart({0, 1, 0}, {0.0F, 0.0F, -2.0F});
	w.world.entity().child_of(computerPart).set<trillek::computers::Computer>({});
	const flecs::entity screenPart = makePart({0, 2, 0}, {0.0F, 0.0F, -2.0F});
	w.world.entity().child_of(screenPart).add<trillek::computers::Screen>();
	structure.set<trillek::building::PartList>(
		{{{.type = "vidstand", .anchor = {0, 0, 0}},
		  {.type = "computer", .anchor = {0, 1, 0}},
		  {.type = "screen", .anchor = {0, 2, 0}}}}
	);
	structure.set<trillek::building::WireList>(
		{{trillek::building::MakeWire({0, 0, 0}, {0, 1, 0}), trillek::building::MakeWire({0, 1, 0}, {0, 2, 0})}}
	);
	w.Frame();

	const flecs::entity screen = trillek::computers::FindFocusScreen(keyboard);

	ASSERT_TRUE(screen);
	EXPECT_EQ(screen.parent(), screenPart);
}

TEST(Hint, reads_e_use_with_the_aim_on_a_keyboard_and_tints_it) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.Frame();
	EXPECT_TRUE(w.HintVisible());
	EXPECT_EQ(w.HintText(), "E: use");
	EXPECT_FALSE(IsWhite(keyboard.parent().get<Material>().color));
}

TEST(Hint, reads_esc_leave_in_focus) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
	w.PressE();
	EXPECT_TRUE(w.HintVisible());
	EXPECT_EQ(w.HintText(), "Esc: leave");
}

TEST(Hint, is_hidden_and_the_tint_gone_once_the_aim_leaves_the_keyboard) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.Frame();
	ASSERT_TRUE(w.HintVisible());

	w.Face(kLookAway);
	w.Frame();

	EXPECT_FALSE(w.HintVisible());
	EXPECT_TRUE(IsWhite(keyboard.parent().get<Material>().color));
}

TEST(Hint, the_tint_goes_once_in_focus) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.PressE();
	w.Frame();
	ASSERT_EQ(w.FocusTarget(), keyboard);
	EXPECT_TRUE(IsWhite(keyboard.parent().get<Material>().color));
}

// --- Behind the Pause menu (MenuOpen online, scene::Paused offline) nothing reaches a Keyboard ---

TEST(Paused, e_behind_the_pause_menu_enters_nothing_and_neither_hint_nor_tint_shows) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.world.add<trillek::movement::MenuOpen>();

	w.PressE();
	w.Frame();

	EXPECT_FALSE(w.FocusTarget());
	EXPECT_TRUE(Sent(w.world).empty());
	EXPECT_FALSE(w.HintVisible());
	EXPECT_TRUE(IsWhite(keyboard.parent().get<Material>().color));

	w.world.remove<trillek::movement::MenuOpen>();
	w.PressE();
	EXPECT_EQ(w.FocusTarget(), keyboard) << "E works again once the menu is gone";
}

TEST(Paused, e_under_an_offline_pause_enters_nothing) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
	w.world.add<engine::scene::Paused>();

	w.PressE();

	EXPECT_FALSE(w.FocusTarget());
	EXPECT_TRUE(Sent(w.world).empty());
}

TEST(Paused, in_focus_nothing_is_typed_and_esc_is_left_for_the_menu) {
	FocusWorld w;
	const auto keyboard = w.MakeKeyboard(kAhead);
	w.PressE();
	ASSERT_EQ(w.FocusTarget(), keyboard);
	w.world.add<engine::scene::Paused>();

	w.Frame({}, {}, "abc");
	w.Frame({KeyCode::Return});
	w.Frame({KeyCode::Escape});

	EXPECT_EQ(w.FocusTarget(), keyboard) << "Esc didn't leave Focus";
	EXPECT_EQ(Sent(w.world), (std::vector<std::string>{"enter_focus"})) << "nothing typed";
	EXPECT_FALSE(w.HintVisible());

	w.world.remove<engine::scene::Paused>();
	w.Frame({}, {}, "d");
	EXPECT_EQ(Typed(w.world), std::vector<Keystroke>({{.scancode = 'D', .keycode = 'd'}})) << "typing again once resumed";
}

TEST(Hint, is_hidden_with_a_keyboard_out_of_range) {
	FocusWorld w;
	w.MakeKeyboard(kFarAhead);
	w.Frame();
	EXPECT_FALSE(w.HintVisible());
}

TEST(Hint, sits_at_the_bottom_center_of_the_window) {
	FocusWorld w;
	w.MakeKeyboard(kAhead);
	w.Frame();
	const auto rect = w.hint.get<engine::ui::UIRect>().rect;
	// The default Canvas is 1280x720.
	EXPECT_FLOAT_EQ(rect.x + rect.w / 2.0F, 640.0F);
	EXPECT_GT(rect.y, 720.0F / 2.0F);
	EXPECT_LE(rect.y + rect.h, 720.0F);
}

// A Screen frames from where its own face is and along its own normal, not the Vidstand's: a wide one hung tilted
// down is framed from below and in front, far enough back to fit its width.
TEST(FocusCamera, a_screen_is_framed_along_its_own_face_normal_wide_enough_to_fit) {
	using trillek::computers::FrameScreen;
	using trillek::computers::Screen;
	const glm::vec3 normal = glm::normalize(glm::vec3{0.0F, -0.4F, -0.9F});
	const Screen face{.faceCenter = {1.0F, 2.0F, 3.0F}, .faceNormal = normal, .faceWidth = 2.6F, .faceHeight = 1.0F};
	const glm::mat4 world = glm::translate(glm::mat4{1.0F}, glm::vec3{10.0F, 0.0F, 0.0F});

	const auto pose = FrameScreen(world, face, 60.0F, 16.0F / 9.0F);

	// The width needs the most distance: 2.6 / (16/9) over 2 tan(30 degrees) times the 0.7 it fills.
	const float distance = (2.6F / (16.0F / 9.0F)) / (2.0F * std::tan(glm::radians(30.0F)) * 0.7F);
	const glm::vec3 expected = glm::vec3{11.0F, 2.0F, 3.0F} + normal * distance;
	EXPECT_NEAR(pose.position.x, expected.x, 1e-3F);
	EXPECT_NEAR(pose.position.y, expected.y, 1e-3F);
	EXPECT_NEAR(pose.position.z, expected.z, 1e-3F);
	EXPECT_NEAR(pose.pitch, std::asin(0.4F / glm::length(glm::vec3{0.0F, 0.4F, 0.9F})), 1e-3F) << "looking up at it";
	EXPECT_NEAR(std::abs(pose.yaw), glm::pi<float>(), 1e-3F) << "back along its normal, toward +Z";
}
