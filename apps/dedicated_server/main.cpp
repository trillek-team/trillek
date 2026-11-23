#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <spdlog/spdlog.h>

#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "logging/logging.hpp"
#include "netcode/conditioner_flags.hpp"
#include "netcode/server/netcode_server_module.hpp"
#include "netcode/server/server.hpp"
#include "netcode/server/server_flags.hpp"
#include "saving/server/save_flags.hpp"

namespace {

// Flecs Remote API port; the Client uses 27760 and its Integrated Server 27762 (see AGENTS.md).
constexpr int kRestPort = 27761;

// How often the loop wakes to run a Frame, a separate lever from the Tick rate. It only paces the loop: the fixed step
// decides the Ticks from the real dt.
constexpr int kFramesPerSecond = 60;
constexpr auto kFrameLength = std::chrono::duration<double>(1.0 / kFramesPerSecond);

std::atomic<bool> g_running{true};

void HandleSignal(int /*signal*/) { g_running = false; }

// The assets/ directory the build copies next to the executable, found from how the process was launched. When that
// path has no assets/ (the executable was found on PATH, say), the working directory's is used instead.
std::string AssetDirectory(const char* executable) {
	std::error_code error;
	const auto besideExecutable = std::filesystem::absolute(executable, error).parent_path() / "assets";
	if (!error && std::filesystem::is_directory(besideExecutable, error)) {
		return besideExecutable.generic_string();
	}
	return "assets";
}

} // namespace

int main(int argc, char** argv) {
	trillek::logging::InitLogging("trillek_server.log");
	// Parsed now so a bad flag fails at launch.
	const std::vector<std::string_view> arguments(argv, argv + argc);
	const auto conditioner = trillek::netcode::ParseConditionerFlags(arguments);
	if (!conditioner) {
		spdlog::error("{}", conditioner.error());
		return 1;
	}
	const auto flags = trillek::netcode::ParseServerFlags(arguments);
	if (!flags) {
		spdlog::error("{}", flags.error());
		return 1;
	}
	const auto savePath = trillek::saving::ParseSaveFlag(arguments, trillek::saving::ExecutableDirectory(argv[0]));
	if (!savePath) {
		spdlog::error("{}", savePath.error());
		return 1;
	}
	if (!conditioner->IsOff()) {
		spdlog::info(
			"Network Conditioner: {} ms lag, {} ms jitter, {}% loss",
			conditioner->lag.count(),
			conditioner->jitter.count(),
			conditioner->lossPercent
		);
	}
	std::signal(SIGINT, HandleSignal);
	std::signal(SIGTERM, HandleSignal);

	const std::string assets = AssetDirectory(argv[0]);
	trillek::netcode::Server server(
		assets,
		trillek::netcode::RestApi{.port = kRestPort},
		*savePath,
		std::filesystem::path(assets) / trillek::hangar::kSeedPath
	);
	// A save that won't load stops the Server, which never writes the file in that case.
	if (server.LoadError()) {
		return 1;
	}
	server.World().get_mut<trillek::netcode::JoinConfig>().maxPlayers = flags->maxPlayers;
	if (const auto opened = server.Open(flags->port, *conditioner); !opened) {
		engine::ecs::Log(server.World()).error("Can't open the Server: {}", opened.error());
		return 1;
	}
	engine::ecs::Log(server.World()).info("Trillek server started for up to {} Players", flags->maxPlayers);

	// Each Frame passes the real time since the last one, so a late wake-up runs the Ticks it owes (up to the fixed
	// step's catch-up cap) rather than slowing the simulation.
	auto lastFrame = std::chrono::steady_clock::now();
	auto nextFrame = lastFrame;
	while (g_running) {
		const auto now = std::chrono::steady_clock::now();
		server.Step(std::chrono::duration<float>(now - lastFrame).count());
		lastFrame = now;
		nextFrame += std::chrono::duration_cast<std::chrono::steady_clock::duration>(kFrameLength);
		std::this_thread::sleep_until(nextFrame);
	}

	// Between Frames, so never in the middle of a Tick.
	server.Save();
	engine::ecs::Log(server.World()).info("Trillek server stopped");
	return 0;
}
