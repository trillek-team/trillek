#include "shared/shared_module.hpp"

namespace trillek::shared {

SharedModule::SharedModule(const flecs::world& world) {
	world.module<SharedModule>();

	world.component<SimulationTick>().member<std::uint64_t>("count");
	world.set<SimulationTick>({});

	world.system("AdvanceSimulationTick").kind(flecs::OnUpdate).run([](flecs::iter& it) {
		++it.world().get_mut<SimulationTick>().count;
	});
}

} // namespace trillek::shared
