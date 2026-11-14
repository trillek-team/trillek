#include <chrono>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

#include <spdlog/spdlog.h>

#include "client_module.hpp"
#include "computers/computer_module.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/app/app.hpp"
#include "engine/ecs/flecs_remote.hpp"
#include "engine/engine.hpp"
#include "engine/platform/raylib/raylib_backend.hpp"
#include "hangar/hangar_scene.hpp"
#include "logging/logging.hpp"
#include "movement/movement_module.hpp"
#include "netcode/conditioner_flags.hpp"

namespace {

constexpr int kWindowWidth = 1280;
constexpr int kWindowHeight = 720;
constexpr const char* kWindowTitle = "Trillek";

// Flecs Remote API port; the Server uses 27761 (see AGENTS.md).
constexpr int kRestPort = 27760;

// Frames per second. A separate lever from the Tick rate (FixedStepConfig): it changes how often the Client renders,
// never how fast it simulates.
constexpr int kFrameRate = 60;

} // namespace

int main(int argc, char** argv) {
	trillek::logging::InitLogging("trillek_client.log");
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
	engine::profiling::InstallFlecsSystemZones();

	auto platform = std::make_unique<engine::platform::RaylibBackend>();
	platform->Init(kWindowWidth, kWindowHeight, kWindowTitle);
	platform->SetFrameRate({.mode = engine::platform::FrameRateMode::Capped, .cap = kFrameRate});

	const auto context = std::make_unique<engine::EngineContext>(std::move(platform));
	engine::ecs::InitializeRemoteAPI(*context->GetWorld(), kRestPort);

	const engine::App app(context.get());
	// The Modules for both worlds, then the Server Module that runs the Computers (no Server exists yet, so the Client
	// runs them itself), then the Client Modules.
	context->GetWorld()->import<trillek::movement::MovementModule>();
	context->GetWorld()->import<trillek::computers::ComputerModule>();
	context->GetWorld()->import<trillek::computers::ComputerServerModule>();
	context->GetWorld()->import<trillek::client::ClientModule>();
	engine::scene::ActivateScene<trillek::hangar::HangarSceneTag>(*context->GetWorld());
	spdlog::info("Trillek client started");

	while (!context->GetPlatform()->ShouldClose()) {
		app.Tick();
		app.PostTick();
		engine::profiling::MarkFrame();
	}
	context->GetPlatform()->Shutdown();
	return 0;
}
