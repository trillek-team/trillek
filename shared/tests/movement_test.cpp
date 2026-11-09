#include <gtest/gtest.h>

#include <flecs.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "engine/fixed_step/fixed_step.hpp"
#include "engine/physics/physics_components.hpp"
#include "engine/spatial/spatial_components.hpp"
#include "shared/movement_module.hpp"
#include "shared/shared_module.hpp"

using engine::physics::CharacterMove;
using engine::spatial::Transform;
using trillek::shared::MoveIntent;
using trillek::shared::MoveSpeeds;
using trillek::shared::ViewAngles;

namespace {

constexpr float kTolerance = 1e-4F;
constexpr float kFrameDt = 1.0F / 60.0F;

// One Avatar-like entity in a headless world with the Shared Module, stepped once.
struct MovementWorld {
	flecs::world world;
	flecs::entity avatar;

	MovementWorld(const glm::vec2 axes, const ViewAngles angles) {
		world.import<engine::fixed_step::FixedStepModule>();
		world.import<trillek::shared::SharedModule>();
		avatar = world.entity()
						 .set<MoveIntent>({axes})
						 .set<ViewAngles>(angles)
						 .set<MoveSpeeds>({})
						 .set<Transform>({});
		engine::fixed_step::RunFrame(world, kFrameDt);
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
	world.import<trillek::shared::SharedModule>();
	const auto avatar = world.entity()
							.set<MoveIntent>({})
							.set<ViewAngles>({.yaw = 0.7F})
							.set<MoveSpeeds>({})
							.set<Transform>({.rotation = {0.3F, 0.0F, 0.2F}});
	engine::fixed_step::RunFrame(world, kFrameDt);

	ExpectVec3Near(avatar.get<Transform>().rotation, {0.3F, 0.7F, 0.2F});
}

TEST(ClampViewAngles, clamps_pitch_short_of_vertical_and_wraps_yaw) {
	EXPECT_NEAR(trillek::shared::ClampViewAngles({.pitch = 2.0F}).pitch, 1.5533F, kTolerance);
	EXPECT_NEAR(trillek::shared::ClampViewAngles({.pitch = -2.0F}).pitch, -1.5533F, kTolerance);
	EXPECT_NEAR(trillek::shared::ClampViewAngles({.yaw = 4.0F}).yaw, 4.0F - 6.2831853F, kTolerance);
}
