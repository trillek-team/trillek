#pragma once

#include <cstdint>

#include <flecs.h>

namespace trillek::simulation {

// Number of simulation steps the world has run. Both worlds advance it, so it is the common clock that later Replicated
// Components and commands are stamped against.
struct SimulationTick {
	std::uint64_t count = 0;
};

// Flecs module for both worlds: registers SimulationTick and the system that advances it once per world progress step.
// Import it after the other simulation Modules, so its system runs after theirs in OnUpdate.
class SimulationModule {
public:
	explicit SimulationModule(flecs::world& world);
};

} // namespace trillek::simulation
