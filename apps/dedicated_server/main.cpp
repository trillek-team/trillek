#include <atomic>
#include <chrono>
#include <csignal>
#include <string_view>
#include <thread>
#include <vector>

#include <flecs.h>
#include <spdlog/spdlog.h>

#include "computers/computer_module.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/ecs/flecs_remote.hpp"
#include "engine/fixed_step/fixed_step.hpp"
#include "logging/logging.hpp"
#include "movement/movement_module.hpp"
#include "netcode/conditioner_flags.hpp"

namespace {

// Flecs Remote API port; the Client uses 27760 (see AGENTS.md).
constexpr int kRestPort = 27761;

constexpr int kTicksPerSecond = 60;

// How often the loop wakes to run a Frame, a separate lever from the Tick rate. It only paces the loop: the fixed step
// decides the Ticks from the real dt.
constexpr int kFramesPerSecond = 60;
constexpr auto kFrameLength = std::chrono::duration<double>(1.0 / kFramesPerSecond);

std::atomic<bool> g_running{true};

void HandleSignal(int /*signal*/) {
	g_running = false;
}

} // namespace

int main(int argc, char** argv) {
	trillek::logging::InitLogging("trillek_server.log");
	// Parsed now so a bad flag fails at launch; the transport they wrap arrives with the Server.
	const std::vector<std::string_view> arguments(argv, argv + argc);
	const auto conditioner = trillek::netcode::ParseConditionerFlags(arguments);
	if (!conditioner) {
		spdlog::error("{}", conditioner.error());
		return 1;
	}
	if (!conditioner->IsOff()) {
		spdlog::info("Network Conditioner: {} ms lag, {} ms jitter, {}% loss (no transport to wrap yet)",
				conditioner->lag.count(), conditioner->jitter.count(), conditioner->lossPercent);
	}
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
	spdlog::info("Trillek server started at {} ticks per second", kTicksPerSecond);

	// Each Frame passes the real time since the last one, so a late wake-up runs the Ticks it owes (up to the fixed
	// step's catch-up cap) rather than slowing the simulation.
	auto lastFrame = std::chrono::steady_clock::now();
	auto nextFrame = lastFrame;
	while (g_running) {
		const auto now = std::chrono::steady_clock::now();
		engine::fixed_step::RunFrame(world, std::chrono::duration<float>(now - lastFrame).count());
		lastFrame = now;
		nextFrame += std::chrono::duration_cast<std::chrono::steady_clock::duration>(kFrameLength);
		std::this_thread::sleep_until(nextFrame);
	}

	spdlog::info("Trillek server stopped");
	return 0;
}
