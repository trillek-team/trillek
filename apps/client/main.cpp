#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "avatar/avatar_module.hpp"
#include "avatar/client/avatar_body.hpp"
#include "building/building_module.hpp"
#include "client_module.hpp"
#include "computers/computer_module.hpp"
#include "engine/app/app.hpp"
#include "engine/audio/miniaudio/miniaudio_audio.hpp"
#include "engine/debug/imgui/imgui_debug_ui.hpp"
#include "engine/ecs/flecs_remote.hpp"
#include "engine/engine.hpp"
#include "engine/save/file/file_save_store.hpp"
#include "graphics.hpp"
#include "hangar/hangar_scene.hpp"
#include "logging/logging.hpp"
#include "movement/movement_module.hpp"
#include "netcode/client/client_flags.hpp"
#include "netcode/client/disconnected_overlay.hpp"
#include "netcode/client/session.hpp"
#include "netcode/conditioner_flags.hpp"
#include "netcode/server/server.hpp"
#include "saving/server/save_flags.hpp"
#include "settings/client/settings.hpp"
#include "start_screen/client/session_runner.hpp"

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

	auto [window, renderer] = trillek::client::StartGraphics(kWindowWidth, kWindowHeight, kWindowTitle);
	if (!renderer) {
		return 1;
	}
	// Kept to leave the loop when graphics stop for good; the context owns it, and outlives the loop.
	const engine::render::RecoveringRenderer* recovering = renderer.get();

	// What the Framework's RunApp sets up, written out because the Session steps around each Frame of the loop below.
	// The backends go in before anything that uses them: physics asks for the Renderer as it is imported, and the save
	// Module keeps the backend it finds.
	const auto context = std::make_unique<engine::EngineContext>(std::move(window));
	context->SetRenderer(std::move(renderer));
	engine::audio::SetBackend(*context->GetWorld(), std::make_unique<engine::audio::MiniaudioAudio>());
#ifdef ENGINE_DEBUG_UI
	engine::debug::SetBackend(*context->GetWorld(), std::make_unique<engine::debug::ImGuiDebugUi>());
#endif
	engine::save::SetBackend(
		*context->GetWorld(),
		std::make_unique<engine::save::FileSaveStore>(engine::save::DefaultSaveDirectory())
	);
	context->GetWorld()->get_mut<engine::window::WindowSettings>().frame_rate = {
		.mode = engine::window::FrameRateMode::Capped,
		.cap = kFrameRate
	};
	engine::ecs::SetWorldLogger(*context->GetWorld(), "client");
	engine::ecs::InitializeRemoteAPI(*context->GetWorld(), kRestPort);

	const engine::App app(context.get());
	// The Modules for both worlds, then the Client Modules. No Computer runs here: the Server's Screens replicate.
	context->GetWorld()->import<trillek::movement::MovementModule>();
	context->GetWorld()->import<trillek::avatar::AvatarModule>();
	context->GetWorld()->import<trillek::computers::ComputerModule>();
	context->GetWorld()->import<trillek::building::BuildingModule>();
	context->GetWorld()->import<trillek::client::ClientModule>();
	// The Player's settings from the last run: the music and effects volume, applied before the first Frame plays.
	engine::settings::LoadSettings(*context->GetWorld(), trillek::settings::kSettingsSlot);
	if (const auto prefab = trillek::avatar::DefineClientAvatarPrefab(*context->GetWorld()); !prefab) {
		engine::ecs::Log(*context->GetWorld()).error("{}", prefab.error());
		return 1;
	}
	if (const auto prefabs = trillek::building::DefineBuildingPrefabs(*context->GetWorld()); !prefabs) {
		engine::ecs::Log(*context->GetWorld()).error("{}", prefabs.error());
		return 1;
	}
	const std::string assetRoot = context->GetWorld()->get<engine::window::AssetRoot>().path;
	// What every Session of this run starts from. The Integrated Server, when a Session runs one, serves REST two ports
	// above the Client.
	const trillek::netcode::SessionSetup setup{
		.assetDirectory = assetRoot,
		.integratedRestApi =
			trillek::netcode::RestApi{
				.port = context->GetWorld()->get<flecs::Rest>().port + kIntegratedServerPortOffset,
				.portEnv = engine::ecs::RestPortEnv::Ignore,
			},
		.savePath = *savePath,
		.seedPath = std::filesystem::path(assetRoot) / trillek::hangar::kSeedPath,
		.conditioner = *conditioner,
		.conditionerSeed = kConditionerSeed,
		.transports = trillek::netcode::GnsSessionTransports(),
	};
	// A Session flag chooses the Session, started before the loop; without one the Client opens on the Start screen.
	trillek::start_screen::SessionRunner runner(*context->GetWorld(), setup, *flags);
	if (!flags->sessionChosen) {
		runner.ShowStartScreen();
	}
	else if (const auto started = runner.StartFromFlags(); !started) {
		engine::ecs::Log(*context->GetWorld()).error("Can't start the Session: {}", started.error());
		return 1;
	}
	engine::ecs::Log(*context->GetWorld()).info("Trillek client started");

	while (!app.QuitRequested()
		   && !recovering->HasFailed()
		   && !context->GetWorld()->has<trillek::netcode::QuitRequested>()) {
		// Each Frame steps the Server's world, then the Client's. The Client takes what the Server sent before its own
		// Frame, whose first Tick applies it, and sends its Commands after the Frame's Ticks. app.Tick polls the window,
		// which reads the clock, so the Server's dt is the one the Client's last Frame ran with: the same steps, a Frame
		// behind.
		runner.BeforeFrame(context->GetWorld()->get<engine::window::FrameClock>().dt);
		app.Tick();
		runner.AfterFrame();
		app.PostTick();
		engine::profiling::MarkFrame();
	}
	// Between Frames, so the Integrated Server is saved and the world is still whole.
	runner.End();
	return recovering->HasFailed() ? 1 : 0;
}
