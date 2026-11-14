#include <atomic>
#include <chrono>
#include <csignal>
#include <thread>

#include <flecs.h>
#include <spdlog/spdlog.h>

#include "computers/computer_module.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/ecs/flecs_remote.hpp"
#include "engine/fixed_step/fixed_step.hpp"
#include "logging/logging.hpp"
#include "movement/movement_module.hpp"
#include "simulation/simulation_module.hpp"

namespace {

// Flecs Remote API port; the Client uses 27760 (see AGENTS.md).
constexpr int kRestPort = 27761;

constexpr int kTicksPerSecond = 60;

std::atomic<bool> g_running{true};

void HandleSignal(int /*signal*/) {
	g_running = false;
}

} // namespace

int main() {
	trillek::logging::InitLogging("trillek_server.log");
	std::signal(SIGINT, HandleSignal);
	std::signal(SIGTERM, HandleSignal);

	// Headless: a bare Flecs world with no window or Platform, stepped by the Framework's fixed step.
	flecs::world world;
	engine::ecs::InitializeRemoteAPI(world, kRestPort);
	world.import<engine::fixed_step::FixedStepModule>();
	world.set<engine::fixed_step::FixedStepConfig>({.tick_rate = kTicksPerSecond});
	world.import<trillek::movement::MovementModule>();
	world.import<trillek::computers::ComputerModule>();
	world.import<trillek::computers::ComputerServerModule>();
	world.import<trillek::simulation::SimulationModule>();
	spdlog::info("Trillek server started at {} ticks per second", kTicksPerSecond);

	// A fixed Frame of one Tick, paced by sleeping, so each Frame runs exactly one Tick.
	constexpr auto frame_length = std::chrono::duration<double>(1.0 / kTicksPerSecond);
	auto next_frame = std::chrono::steady_clock::now();
	while (g_running) {
		engine::fixed_step::RunFrame(world, static_cast<float>(frame_length.count()));
		next_frame += std::chrono::duration_cast<std::chrono::steady_clock::duration>(frame_length);
		std::this_thread::sleep_until(next_frame);
	}

	spdlog::info("Trillek server stopped");
	return 0;
}
