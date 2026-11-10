#include "shared/shared_module.hpp"

#include "shared/computer_module.hpp"
#include "shared/movement_module.hpp"

namespace trillek::shared {

SharedModule::SharedModule(flecs::world& world) {
	world.module<SharedModule>();
	world.import<MovementModule>();
	world.import<ComputerModule>();

	world.component<SimulationTick>().member<std::uint64_t>("count");
	world.set<SimulationTick>({});

	world.system("AdvanceSimulationTick").kind(flecs::OnUpdate).run([](flecs::iter& it) {
		++it.world().get_mut<SimulationTick>().count;
	});
}

} // namespace trillek::shared
