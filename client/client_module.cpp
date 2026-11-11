#include "client/client_module.hpp"

#include <memory>

#include "client/avatar_input_module.hpp"
#include "client/scenes/hangar_scene.hpp"
#include "client/screen_texture_module.hpp"
#include "engine/engine.hpp"

namespace trillek::client {

ClientModule::ClientModule(flecs::world& world) {
	world.module<ClientModule>();

	// SharedModule brings the core physics components; this adds the Jolt backend that steps the hangar's colliders and
	// the Avatar's character body.
	world.get<engine::EngineContextRef>().ptr->GetModuleRegistry().Import(world, {"physics"});
	world.import<AvatarInputModule>();
	world.import<ScreenTextureModule>();

	world.component<HangarSceneTag>();
	engine::scene::RegisterScene<HangarSceneTag>(world, std::make_shared<HangarScene>());
}

} // namespace trillek::client
