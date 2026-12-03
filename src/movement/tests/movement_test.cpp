#include <gtest/gtest.h>

#include <algorithm>
#include <memory>

#include <flecs.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "engine/engine.hpp"
#include "movement/movement_module.hpp"

using engine::physics::CharacterMove;
using engine::physics::Gravity;
using engine::spatial::Transform;
using trillek::movement::MoveIntent;
using trillek::movement::MoveSpeeds;
using trillek::movement::ViewAngles;

namespace {

constexpr float kTolerance = 1e-4F;
constexpr float kTickDt = 1.0F / 60.0F;

// One Avatar-like entity in a headless world with the Movement Module, stepped once.
struct MovementWorld {
	flecs::world world;
	flecs::entity avatar;

	MovementWorld(const glm::vec2 axes, const ViewAngles angles, const bool fly = false, const float rise = 0.0F) {
		world.import<trillek::movement::MovementModule>();
		avatar = world.entity()
						 .set<MoveIntent>({.axes = axes, .fly = fly, .rise = rise})
						 .set<ViewAngles>(angles)
						 .set<MoveSpeeds>({})
						 .set<Transform>({});
		engine::fixed_step::RunFrame(world, kTickDt);
	}

	[[nodiscard]] glm::vec3 Velocity() const { return avatar.get<CharacterMove>().velocity; }
};

void ExpectVec3Near(const glm::vec3 actual, const glm::vec3 expected) {
	EXPECT_NEAR(actual.x, expected.x, kTolerance);
	EXPECT_NEAR(actual.y, expected.y, kTolerance);
	EXPECT_NEAR(actual.z, expected.z, kTolerance);
}

} // namespace

// The yaw convention must match the Framework's Transform.rotation.y, or the Avatar walks off-axis from where it faces.
TEST(ApplyMoveIntent, forward_at_yaw_zero_walks_toward_minus_z_at_forward_speed) {
	const MovementWorld w({0.0F, 1.0F}, {});
	ExpectVec3Near(w.Velocity(), {0.0F, 0.0F, -7.5F});
}

TEST(ApplyMoveIntent, forward_at_yaw_half_pi_walks_toward_minus_x) {
	const MovementWorld w({0.0F, 1.0F}, {.yaw = glm::half_pi<float>()});
	ExpectVec3Near(w.Velocity(), {-7.5F, 0.0F, 0.0F});
}

TEST(ApplyMoveIntent, diagonal_is_clamped_to_the_unit_circle) {
	const MovementWorld w({1.0F, 1.0F}, {});
	ExpectVec3Near(w.Velocity(), {5.0F * 0.70710678F, 0.0F, -7.5F * 0.70710678F});
}

TEST(ApplyMoveIntent, writes_yaw_to_the_transform_and_leaves_its_other_axes_alone) {
	flecs::world world;
	world.import<trillek::movement::MovementModule>();
	const auto avatar = world.entity()
							.set<MoveIntent>({})
							.set<ViewAngles>({.yaw = 0.7F})
							.set<MoveSpeeds>({})
							.set<Transform>({.rotation = {0.3F, 0.0F, 0.2F}});
	engine::fixed_step::RunFrame(world, kTickDt);

	ExpectVec3Near(avatar.get<Transform>().rotation, {0.3F, 0.7F, 0.2F});
}

TEST(ApplyMoveIntent, walking_keeps_forward_level_whatever_the_pitch) {
	const MovementWorld w({0.0F, 1.0F}, {.pitch = 0.6F});
	ExpectVec3Near(w.Velocity(), {0.0F, 0.0F, -7.5F});
}

// Positive pitch looks up, so flying forward looking up climbs, at the same speed as walking.
TEST(ApplyMoveIntent, flying_forward_climbs_along_the_view) {
	const MovementWorld w({0.0F, 1.0F}, {.pitch = glm::quarter_pi<float>()}, true);
	ExpectVec3Near(w.Velocity(), {0.0F, 7.5F * 0.70710678F, -7.5F * 0.70710678F});
}

TEST(ApplyMoveIntent, flying_backward_looking_down_climbs_backward) {
	const MovementWorld w({0.0F, -1.0F}, {.pitch = -glm::quarter_pi<float>()}, true);
	ExpectVec3Near(w.Velocity(), {0.0F, 7.5F * 0.70710678F, 7.5F * 0.70710678F});
}

TEST(ApplyMoveIntent, flying_strafes_level) {
	const MovementWorld w({1.0F, 0.0F}, {.pitch = 0.6F}, true);
	ExpectVec3Near(w.Velocity(), {5.0F, 0.0F, 0.0F});
}

// Rising goes straight up whatever the view, at the strafe speed, and adds to walking forward along the view.
TEST(ApplyMoveIntent, flying_rise_climbs_straight_up_at_strafe_speed) {
	const MovementWorld w({}, {.yaw = 0.8F, .pitch = -0.5F}, true, 1.0F);
	ExpectVec3Near(w.Velocity(), {0.0F, 5.0F, 0.0F});
}

TEST(ApplyMoveIntent, flying_sink_adds_to_forward_along_the_view) {
	const MovementWorld w({0.0F, 1.0F}, {.pitch = glm::quarter_pi<float>()}, true, -1.0F);
	ExpectVec3Near(w.Velocity(), {0.0F, 7.5F * 0.70710678F - 5.0F, -7.5F * 0.70710678F});
}

TEST(ApplyMoveIntent, walking_ignores_rise) {
	const MovementWorld w({}, {}, false, 1.0F);
	ExpectVec3Near(w.Velocity(), glm::vec3{0.0F});
}

TEST(ApplyMoveIntent, flying_zeroes_the_avatars_gravity_and_walking_again_gives_it_the_worlds) {
	MovementWorld w({}, {}, true);
	ExpectVec3Near(w.avatar.get<Gravity>().acceleration, glm::vec3{0.0F});

	w.avatar.set<MoveIntent>({});
	engine::fixed_step::RunFrame(w.world, kTickDt);

	ExpectVec3Near(
		w.avatar.get<Gravity>().acceleration, w.world.get<engine::physics::PhysicsWorldConfig>().gravity
	);
}

TEST(ClampViewAngles, clamps_pitch_short_of_vertical_and_wraps_yaw) {
	EXPECT_NEAR(trillek::movement::ClampViewAngles({.pitch = 2.0F}).pitch, 1.5533F, kTolerance);
	EXPECT_NEAR(trillek::movement::ClampViewAngles({.pitch = -2.0F}).pitch, -1.5533F, kTolerance);
	EXPECT_NEAR(trillek::movement::ClampViewAngles({.yaw = 4.0F}).yaw, 4.0F - 6.2831853F, kTolerance);
}

namespace {

// A walker standing on a floor, with the Movement Module and the Framework's Jolt physics, in a headless world. The
// capsule's origin is at its feet and the floor's top face is at y = 0.
constexpr auto kWalkerLevel = R"({"entities": [
	{"name": "Floor", "components": {
		"rigid_body": {"motion_type": "static", "mass": 0.0, "use_gravity": false},
		"collision_shape": {"type": "box", "box_half_extents": [20.0, 0.25, 20.0]},
		"transform": {"position": [0.0, -0.25, 0.0]}
	}},
	{"name": "Walker", "components": {
		"character_body": {},
		"collision_shape": {"type": "capsule", "capsule_radius": 0.5, "capsule_height": 1.0, "offset": [0.0, 1.0, 0.0]},
		"transform": {"position": [0.0, 0.0, 0.0]},
		"move_intent": {},
		"view_angles": {},
		"move_speeds": {}
	}}
]})";

struct WalkerWorld {
	std::unique_ptr<engine::EngineContext> context =
		std::make_unique<engine::EngineContext>(std::make_unique<engine::platform::HeadlessPlatform>());
	flecs::world& world = *context->GetWorld();
	flecs::entity walker;

	WalkerWorld() {
		context->GetModuleRegistry().Import(world, {"physics"});
		world.import<trillek::movement::MovementModule>();
		engine::level::LoadLevelFromSource(world, kWalkerLevel);
		walker = world.lookup("Walker");
		// Settle onto the floor standing still.
		for (int frame = 0; frame < 60; ++frame) {
			engine::fixed_step::RunFrame(world, kTickDt);
		}
	}

	[[nodiscard]] float Z() const { return walker.get<Transform>().position.z; }
};

} // namespace

// Each Tick applies the intent before physics steps, so a Frame that catches up two Ticks walks as far as two Frames
// of one Tick each: 2 Ticks at 7.5 m/s is 0.25 m. Applied after physics, the first Frame of a walk wouldn't move.
TEST(ApplyMoveIntent, a_frame_worth_two_ticks_walks_as_far_as_two_single_ticks) {
	WalkerWorld caughtUp;
	WalkerWorld stepped;
	const float caughtUpStart = caughtUp.Z();
	const float steppedStart = stepped.Z();

	caughtUp.walker.set<MoveIntent>({{0.0F, 1.0F}});
	engine::fixed_step::RunFrame(caughtUp.world, 2.0F * kTickDt);
	stepped.walker.set<MoveIntent>({{0.0F, 1.0F}});
	engine::fixed_step::RunFrame(stepped.world, kTickDt);
	engine::fixed_step::RunFrame(stepped.world, kTickDt);

	EXPECT_NEAR(caughtUp.Z() - caughtUpStart, -0.25F, 0.01F);
	EXPECT_NEAR(caughtUp.Z() - caughtUpStart, stepped.Z() - steppedStart, kTolerance);
}

// Flying off the floor looking up, hovering with no input, then falling back once Flying ends.
TEST(ApplyMoveIntent, flying_lifts_off_the_floor_hovers_and_lands_when_it_ends) {
	WalkerWorld w;
	const auto y = [&] { return w.walker.get<Transform>().position.y; };

	w.walker.set<ViewAngles>({.pitch = glm::half_pi<float>()});
	w.walker.set<MoveIntent>({.axes = {0.0F, 1.0F}, .fly = true});
	for (int frame = 0; frame < 30; ++frame) {
		engine::fixed_step::RunFrame(w.world, kTickDt);
	}
	// 0.5 s at 7.5 m/s, nearly straight up (pitch is clamped short of vertical), from the first Tick.
	EXPECT_NEAR(y(), 3.75F, 0.01F);

	w.walker.set<MoveIntent>({.fly = true});
	const float hovering = y();
	for (int frame = 0; frame < 30; ++frame) {
		engine::fixed_step::RunFrame(w.world, kTickDt);
	}
	EXPECT_NEAR(y(), hovering, 0.01F);

	w.walker.set<MoveIntent>({});
	for (int frame = 0; frame < 120; ++frame) {
		engine::fixed_step::RunFrame(w.world, kTickDt);
	}
	EXPECT_NEAR(y(), 0.0F, 0.05F);
}

// Held jump while standing leaves the floor at the jump speed: 5 m/s rises v²/2g ≈ 1.27 m under the world's 9.81, then
// lands, and while still held hops again from the landing.
TEST(ApplyMoveIntent, held_jump_rises_by_the_jump_speed_lands_and_hops_again) {
	WalkerWorld w;
	const auto y = [&] { return w.walker.get<Transform>().position.y; };

	w.walker.set<MoveIntent>({.jump = true});
	float peak = 0.0F;
	int landedAt = -1;
	int hoppedAgainAt = -1;
	for (int frame = 0; frame < 150 && hoppedAgainAt < 0; ++frame) {
		engine::fixed_step::RunFrame(w.world, kTickDt);
		peak = std::max(peak, y());
		if (landedAt < 0 && frame > 10 && y() < 0.01F) {
			landedAt = frame;
		}
		if (landedAt >= 0 && frame > landedAt && y() > 0.1F) {
			hoppedAgainAt = frame;
		}
	}
	EXPECT_NEAR(peak, 1.27F, 0.1F);
	EXPECT_GE(landedAt, 0);
	EXPECT_GE(hoppedAgainAt, 0);
}

// Flying, Space is rise, not jump: the CharacterMove carries no jump request.
TEST(CharacterMoveFor, jumps_only_when_not_flying) {
	const MoveSpeeds speeds{};
	EXPECT_FLOAT_EQ(trillek::movement::CharacterMoveFor({.jump = true}, {}, speeds).jump_speed, speeds.jump);
	EXPECT_FLOAT_EQ(trillek::movement::CharacterMoveFor({.fly = true, .jump = true}, {}, speeds).jump_speed, 0.0F);
	EXPECT_FLOAT_EQ(trillek::movement::CharacterMoveFor({}, {}, speeds).jump_speed, 0.0F);
}
