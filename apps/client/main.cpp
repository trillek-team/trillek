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
#include "netcode/server/server.hpp"

namespace {

constexpr int kWindowWidth = 1280;
constexpr int kWindowHeight = 720;
constexpr const char* kWindowTitle = "Trillek";

// Flecs Remote API port; the Dedicated Server uses 27761 (see AGENTS.md).
constexpr int kRestPort = 27760;

// The Integrated Server's world serves this many ports above the Client's, wherever FLECS_REST_PORT put the Client.
constexpr int kIntegratedServerPortOffset = 2;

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
	engine::ecs::SetWorldLogger(*context->GetWorld(), "client");
	engine::ecs::InitializeRemoteAPI(*context->GetWorld(), kRestPort);

	const engine::App app(context.get());
	// The Modules for both worlds, then the Server Module that runs the Computers (nothing replicates from the
	// Integrated Server yet, so the Client still runs its own), then the Client Modules.
	context->GetWorld()->import<trillek::movement::MovementModule>();
	context->GetWorld()->import<trillek::computers::ComputerModule>();
	context->GetWorld()->import<trillek::computers::ComputerServerModule>();
	context->GetWorld()->import<trillek::client::ClientModule>();
	engine::scene::ActivateScene<trillek::hangar::HangarSceneTag>(*context->GetWorld());

	// The Integrated Server: a second world in this process, stepped on this thread. Nothing connects the two worlds
	// yet. Declared after the Client's context, so it is torn down first.
	const int clientRestPort = context->GetWorld()->get<flecs::Rest>().port;
	trillek::netcode::Server server(
		context->GetPlatform()->AssetDirectory(),
		trillek::netcode::RestApi{
			.port = clientRestPort + kIntegratedServerPortOffset,
			.portEnv = engine::ecs::RestPortEnv::Ignore,
		}
	);
	engine::ecs::WorldLog(*context->GetWorld()).info("Trillek client started");

	while (!context->GetPlatform()->ShouldClose()) {
		// Each Frame steps the Server's world, then the Client's, with the same dt.
		server.Step(context->GetPlatform()->DeltaTime());
		app.Tick();
		app.PostTick();
		engine::profiling::MarkFrame();
	}
	context->GetPlatform()->Shutdown();
	return 0;
}
