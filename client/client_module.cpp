#include "client/client_module.hpp"

#include <memory>

#include "client/scenes/hangar_scene.hpp"
#include "engine/engine.hpp"

namespace trillek::client {

ClientModule::ClientModule(flecs::world& world) {
	world.module<ClientModule>();

	// The Framework registers physics without importing it; the hangar's colliders need it.
	world.get<engine::EngineContextRef>().ptr->GetModuleRegistry().Import(world, {"physics"});

	world.component<HangarSceneTag>();
	engine::scene::RegisterScene<HangarSceneTag>(world, std::make_shared<HangarScene>());
}

} // namespace trillek::client
