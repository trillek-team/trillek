#include "simulation/simulation_module.hpp"

namespace trillek::simulation {

SimulationModule::SimulationModule(flecs::world& world) {
	world.module<SimulationModule>();

	world.component<SimulationTick>().member<std::uint64_t>("count");
	world.set<SimulationTick>({});

	world.system("AdvanceSimulationTick").kind(flecs::OnUpdate).run([](flecs::iter& it) {
		++it.world().get_mut<SimulationTick>().count;
	});
}

} // namespace trillek::simulation
