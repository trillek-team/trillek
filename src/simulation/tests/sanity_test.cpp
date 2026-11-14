#include <gtest/gtest.h>

#include <flecs.h>

#include "engine/fixed_step/fixed_step.hpp"
#include "simulation/simulation_module.hpp"

TEST(SanitySuite, test_framework_runs) {
	EXPECT_EQ(1 + 1, 2);
}

TEST(SanitySuite, simulation_module_advances_the_simulation_tick_once_per_step) {
	flecs::world world;
	world.import<engine::fixed_step::FixedStepModule>();
	world.import<trillek::simulation::SimulationModule>();
	ASSERT_EQ(world.get<trillek::simulation::SimulationTick>().count, 0U);

	for (int step = 0; step < 5; ++step) {
		engine::fixed_step::RunFrame(world, 1.0F / 60.0F);
	}

	EXPECT_EQ(world.get<trillek::simulation::SimulationTick>().count, 5U);
}
