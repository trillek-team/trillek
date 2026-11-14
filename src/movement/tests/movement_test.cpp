#include <gtest/gtest.h>

#include <memory>

#include <flecs.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "engine/engine.hpp"
#include "engine/fixed_step/fixed_step.hpp"
#include "engine/physics/physics_components.hpp"
#include "engine/spatial/spatial_components.hpp"
#include "movement/movement_module.hpp"

using engine::physics::CharacterMove;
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

	MovementWorld(const glm::vec2 axes, const ViewAngles angles) {
		world.import<engine::fixed_step::FixedStepModule>();
		world.import<trillek::movement::MovementModule>();
		avatar = world.entity()
						 .set<MoveIntent>({axes})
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
	world.import<engine::fixed_step::FixedStepModule>();
	world.import<trillek::movement::MovementModule>();
	const auto avatar = world.entity()
							.set<MoveIntent>({})
							.set<ViewAngles>({.yaw = 0.7F})
							.set<MoveSpeeds>({})
							.set<Transform>({.rotation = {0.3F, 0.0F, 0.2F}});
	engine::fixed_step::RunFrame(world, kTickDt);

	ExpectVec3Near(avatar.get<Transform>().rotation, {0.3F, 0.7F, 0.2F});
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
