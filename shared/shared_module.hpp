#pragma once

#include <cstdint>

#include <flecs.h>

namespace trillek::shared {

// Number of simulation steps the world has run. Both Games advance it, so it is the common clock that later Replicated
// Components and commands are stamped against.
struct SimulationTick {
	std::uint64_t count = 0;
};

// Flecs module imported by both the Client and the Server: registers SimulationTick and the system that advances it
// once per world progress step, and imports the Shared MovementModule and ComputerModule.
class SharedModule {
public:
	explicit SharedModule(flecs::world& world);
};

} // namespace trillek::shared
