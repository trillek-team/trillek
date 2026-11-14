#include "netcode/server/server.hpp"

#include <utility>

#include "computers/computer_module.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "movement/movement_module.hpp"

namespace trillek::netcode {

Server::Server(std::string assetDirectory, const std::optional<RestApi> restApi) :
		context_(
			std::make_unique<engine::EngineContext>(
				std::make_unique<engine::platform::HeadlessPlatform>(std::move(assetDirectory))
			)
		) {
	flecs::world& world = *context_->GetWorld();
	engine::ecs::SetWorldLogger(world, "server");
	// Before any Module below, as the Client's main does for its world. Flecs' stats components keep one id for the
	// whole process, taken from the first world that serves REST; a second world must import them while those ids are
	// still free, which holds as long as both worlds do it straight after EngineContext.
	if (restApi) {
		engine::ecs::InitializeRemoteAPI(world, restApi->port, restApi->portEnv);
	}

	// EngineContext has already imported the level module, so every Module below registers its level loaders. Then
	// the Jolt backend that builds the hangar's colliders, the Modules for both worlds and the Server Modules. No
	// Client Module: nothing here samples input, uploads a texture or draws.
	context_->GetModuleRegistry().Import(world, {"physics"});
	world.import<movement::MovementModule>();
	world.import<computers::ComputerModule>();
	world.import<computers::ComputerServerModule>();

	// Activated outside any module constructor, so the scene root sits at the world's root as it does on the Client.
	world.component<hangar::HangarSceneTag>();
	engine::scene::RegisterScene<hangar::HangarSceneTag>(world, std::make_shared<hangar::HangarScene>());
	engine::scene::ActivateScene<hangar::HangarSceneTag>(world);
	engine::ecs::WorldLog(world).info("[Server] Hangar loaded");
}

Server::~Server() = default;

void Server::Step(const float dt) {
	for (const auto& transport : transports_) {
		// Nothing connects yet, so there is nothing to hand the world.
		transport->Poll();
	}
	engine::fixed_step::RunFrame(*context_->GetWorld(), dt);
	context_->GetDeferredTaskQueue().ProcessTasks();
}

void Server::AddTransport(std::unique_ptr<Transport> transport) { transports_.push_back(std::move(transport)); }

void Server::Open(const std::uint16_t port) {
	engine::ecs::WorldLog(*context_->GetWorld())
		.warn("[Server] Opening to outside connections isn't built yet; UDP port {} stays closed", port);
}

flecs::world& Server::World() { return *context_->GetWorld(); }

} // namespace trillek::netcode
