#include <chrono>
#include <memory>
#include <thread>

#include <spdlog/spdlog.h>

#include "client/client_module.hpp"
#include "client/scenes/hangar_scene.hpp"
#include "engine/app/app.hpp"
#include "engine/ecs/flecs_remote.hpp"
#include "engine/engine.hpp"
#include "engine/platform/raylib/raylib_backend.hpp"
#include "shared/logging.hpp"
#include "shared/shared_module.hpp"

namespace {

constexpr int kWindowWidth = 1280;
constexpr int kWindowHeight = 720;
constexpr const char* kWindowTitle = "Trillek";

// Flecs Remote API port; the Server uses 27761 (see AGENTS.md).
constexpr int kRestPort = 27760;

} // namespace

int main() {
	trillek::shared::InitLogging("trillek_client.log");
	engine::profiling::InstallFlecsSystemZones();

	auto platform = std::make_unique<engine::platform::RaylibBackend>();
	platform->Init(kWindowWidth, kWindowHeight, kWindowTitle);

	const auto context = std::make_unique<engine::EngineContext>(std::move(platform));
	engine::ecs::InitializeRemoteAPI(*context->GetWorld(), kRestPort);

	const engine::App app(context.get());
	context->GetWorld()->import<trillek::shared::SharedModule>();
	context->GetWorld()->import<trillek::client::ClientModule>();
	engine::scene::ActivateScene<trillek::client::HangarSceneTag>(*context->GetWorld());
	spdlog::info("Trillek client started");

	while (!context->GetPlatform()->ShouldClose()) {
		app.Tick();
		app.PostTick();
		engine::profiling::MarkFrame();
	}
	context->GetPlatform()->Shutdown();
	return 0;
}
