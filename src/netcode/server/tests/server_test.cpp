#include <gtest/gtest.h>

#include <set>
#include <string>

#include <flecs.h>

#include "computers/computer_module.hpp"
#include "computers/screen.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/engine.hpp"
#include "netcode/server/server.hpp"

using trillek::computers::ComputerFault;
using trillek::computers::ComputerRuntime;
using trillek::computers::ScreenOutput;
using trillek::netcode::Server;

namespace {

constexpr float kTick = 1.0F / 60.0F;

void StepForASecond(Server& server) {
	for (int frame = 0; frame < 60; ++frame) {
		server.Step(kTick);
	}
}

} // namespace

TEST(ServerHangar, a_server_stepped_for_a_second_has_no_terminal_running) {
	Server server(TRILLEK_ASSET_DIR);

	StepForASecond(server);

	const flecs::world& world = server.World();
	EXPECT_EQ(world.get<engine::fixed_step::FixedStepState>().tick, 60U);
	EXPECT_FALSE(world.query_builder().with<ComputerRuntime>().build().is_true()) << "the hangar starts empty";
	EXPECT_FALSE(world.query_builder().with<ScreenOutput>().build().is_true());
}

// The hangar's shell (a mesh collider read from its model), the floor and bob. A character dropped
// into the hangar lands on one of them, which it couldn't if the bodies were only authored and never built.
TEST(ServerHangar, the_hangars_static_colliders_are_built_headless) {
	Server server(TRILLEK_ASSET_DIR);
	flecs::world& world = server.World();
	const auto dropped = world.entity()
							 .set<engine::spatial::Transform>({.position = {-8.0F, 1.0F, 0.0F}})
							 .set<engine::physics::CollisionShape>({
								 .type = engine::physics::ShapeType::Capsule,
								 .capsule_radius = 0.3F,
								 .capsule_height = 1.2F,
								 .offset = {0.0F, 0.9F, 0.0F},
							 })
							 .set<engine::physics::CharacterBody>({});

	StepForASecond(server);

	std::set<flecs::entity_t> colliders;
	for (const std::string name : {"hangar", "floor", "bob"}) {
		const auto entity = world.lookup(("HangarSceneRoot::" + name).c_str());
		ASSERT_TRUE(entity) << name;
		ASSERT_TRUE(entity.has<engine::physics::RigidBody>()) << name;
		EXPECT_EQ(entity.get<engine::physics::RigidBody>().motion_type, engine::physics::MotionType::Static) << name;
		EXPECT_TRUE(entity.has<engine::physics::CollisionShape>()) << name;
		colliders.insert(entity.id());
	}
	const auto& state = dropped.get<engine::physics::CharacterState>();
	EXPECT_TRUE(state.grounded);
	EXPECT_TRUE(colliders.contains(state.ground_entity)) << "it stands on entity " << state.ground_entity;
	EXPECT_LT(dropped.get<engine::spatial::Transform>().position.y, 0.5F);
	EXPECT_GT(dropped.get<engine::spatial::Transform>().position.y, -0.5F);
}

// Two Servers in one process, as a Client's Integrated Server beside another world with physics will be.
TEST(ServerHangar, two_servers_in_one_process_step_independently) {
	Server first(TRILLEK_ASSET_DIR);
	Server second(TRILLEK_ASSET_DIR);

	StepForASecond(first);
	first.Step(kTick);
	StepForASecond(second);

	EXPECT_EQ(first.World().get<engine::fixed_step::FixedStepState>().tick, 61U);
	EXPECT_EQ(second.World().get<engine::fixed_step::FixedStepState>().tick, 60U);
}
