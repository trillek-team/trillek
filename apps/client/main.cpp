#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <thread>
#include <vector>

#include <spdlog/spdlog.h>

#include "avatar/avatar_module.hpp"
#include "avatar/client/avatar_body.hpp"
#include "building/building_module.hpp"
#include "client_module.hpp"
#include "computers/computer_module.hpp"
#include "engine/app/app.hpp"
#include "engine/ecs/flecs_remote.hpp"
#include "engine/engine.hpp"
#include "engine/platform/raylib/raylib_backend.hpp"
#include "hangar/hangar_scene.hpp"
#include "logging/logging.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/client_flags.hpp"
#include "netcode/client/disconnected_overlay.hpp"
#include "netcode/client/server_connection.hpp"
#include "netcode/conditioner_flags.hpp"
#include "netcode/gns_transport.hpp"
#include "netcode/network_conditioner.hpp"
#include "netcode/server/netcode_server_module.hpp"
#include "netcode/server/server.hpp"
#include "saving/server/save_flags.hpp"

namespace {

constexpr int kWindowWidth = 1280;
constexpr int kWindowHeight = 720;
constexpr const char* kWindowTitle = "Trillek";

// Flecs Remote API port; the Dedicated Server uses 27761 (see AGENTS.md).
constexpr int kRestPort = 27760;

// The Integrated Server's world serves this many ports above the Client's, wherever FLECS_REST_PORT put the Client.
constexpr int kIntegratedServerPortOffset = 2;

// The Network Conditioner's seed in a Game, fixed so a bad connection plays the same way twice.
constexpr std::uint64_t kConditionerSeed = 1;

// Frames per second. A separate lever from the Tick rate (FixedStepConfig): it changes how often the Client renders,
// never how fast it simulates.
constexpr int kFrameRate = 60;

} // namespace

int main(int argc, char** argv) {
	trillek::logging::InitLogging("trillek_client.log");
	// Parsed now so a bad flag fails at launch.
	const std::vector<std::string_view> arguments(argv, argv + argc);
	const auto conditioner = trillek::netcode::ParseConditionerFlags(arguments);
	if (!conditioner) {
		spdlog::error("{}", conditioner.error());
		return 1;
	}
	const auto flags = trillek::netcode::ParseClientFlags(arguments);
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
		spdlog::info("Network Conditioner: {} ms lag, {} ms jitter, {}% loss",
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
	// The Modules for both worlds, then the Client Modules. No Computer runs here: the Server's Screens replicate.
	context->GetWorld()->import<trillek::movement::MovementModule>();
	context->GetWorld()->import<trillek::avatar::AvatarModule>();
	context->GetWorld()->import<trillek::computers::ComputerModule>();
	context->GetWorld()->import<trillek::building::BuildingModule>();
	context->GetWorld()->import<trillek::client::ClientModule>();
	if (const auto prefab = trillek::avatar::DefineClientAvatarPrefab(*context->GetWorld()); !prefab) {
		engine::ecs::WorldLog(*context->GetWorld()).error("{}", prefab.error());
		return 1;
	}
	if (const auto prefabs = trillek::building::DefineBuildingPrefabs(*context->GetWorld()); !prefabs) {
		engine::ecs::WorldLog(*context->GetWorld()).error("{}", prefabs.error());
		return 1;
	}
	engine::scene::ActivateScene<trillek::hangar::HangarSceneTag>(*context->GetWorld());

	// Offline and Hosting, the Integrated Server: a second world in this process, stepped on this thread. Declared
	// after the Client's context, so it is torn down first. A Client joining another Server runs none.
	using trillek::netcode::PlayMode;
	std::optional<trillek::netcode::Server> server;
	std::unique_ptr<trillek::netcode::Transport> transport;
	if (flags->mode == PlayMode::Connecting) {
		auto client = trillek::netcode::MakeGnsClient();
		if (!client) {
			engine::ecs::WorldLog(*context->GetWorld()).error("Can't reach the network: {}", client.error());
			return 1;
		}
		transport = std::move(*client);
	}
	else {
		const int clientRestPort = context->GetWorld()->get<flecs::Rest>().port;
		server.emplace(
			context->GetPlatform()->AssetDirectory(),
			trillek::netcode::RestApi{
				.port = clientRestPort + kIntegratedServerPortOffset,
				.portEnv = engine::ecs::RestPortEnv::Ignore,
			},
			*savePath
		);
		// A save that won't load (the Server logged why) stops the Game rather than start Offline or Hosting over it.
		if (server->LoadError()) {
			return 1;
		}
		server->World().get_mut<trillek::netcode::JoinConfig>().maxPlayers = flags->maxPlayers;
		// This Client joins its own Integrated Server like any other Client: through a transport, here the socket pair.
		auto pair = trillek::netcode::MakeGnsSocketPair();
		if (!pair) {
			engine::ecs::WorldLog(*context->GetWorld()).error("Can't reach the Integrated Server: {}", pair.error());
			return 1;
		}
		server->AddTransport(std::move(pair->listening), true);
		transport = std::move(pair->connecting);
		if (flags->mode == PlayMode::Hosting) {
			if (const auto opened = server->Open(flags->hostPort, *conditioner); !opened) {
				engine::ecs::WorldLog(*context->GetWorld()).error("Can't host: {}", opened.error());
				return 1;
			}
		}
	}
	// The Network Conditioner goes around the Client's end when the --net-* flags ask for a worse network.
	transport = trillek::netcode::ConditionOnSteadyClock(std::move(transport), *conditioner, kConditionerSeed);
	// Declared after the Server, so the Client leaves before the Server goes.
	trillek::netcode::ServerConnection connection(
		*context->GetWorld(),
		std::move(transport),
		{.username = flags->username, .address = flags->address}
	);
	engine::ecs::WorldLog(*context->GetWorld()).info("Trillek client started");

	while (!context->GetPlatform()->ShouldClose() && !context->GetWorld()->has<trillek::netcode::QuitRequested>()) {
		// Each Frame steps the Server's world, then the Client's, with the same dt. The Client takes what the Server
		// sent before its own Frame, whose first Tick applies it, and sends its Commands after the Frame's Ticks.
		if (server) {
			server->Step(context->GetPlatform()->DeltaTime());
		}
		connection.Poll();
		app.Tick();
		connection.Flush();
		app.PostTick();
		engine::profiling::MarkFrame();
	}
	// Between Frames, before the Integrated Server goes.
	if (server) {
		server->Save();
	}
	context->GetPlatform()->Shutdown();
	return 0;
}
