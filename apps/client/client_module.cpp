#include "client_module.hpp"

#include <memory>

#include "avatar/client/avatar_body.hpp"
#include "building/client/build_mode_module.hpp"
#include "building/client/door_slide_module.hpp"
#include "building/client/ghost_module.hpp"
#include "computers/client/screen_texture_module.hpp"
#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "hud/client/hud_module.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "netcode/client/disconnected_overlay.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "pause_menu/client/pause_menu.hpp"
#include "start_screen/client/start_scene.hpp"

namespace trillek::client {

ClientModule::ClientModule(flecs::world& world) {
	world.module<ClientModule>();

	// MovementModule brings the core physics components; this adds the Jolt backend that steps the hangar's colliders
	// and the Avatar's character body.
	// The settings module comes too: the Start screen and the Pause menu open its modal.
	world.get<engine::EngineContextRef>().ptr->GetModuleRegistry().Import(world, {"physics", "settings"});
	world.import<movement::AvatarInputModule>();
	world.import<avatar::AvatarBodyModule>();
	world.import<computers::ScreenTextureModule>();
	world.import<building::BuildModeModule>();
	world.import<building::GhostModule>();
	world.import<building::DoorSlideModule>();
	world.import<hud::HudModule>();
	world.import<netcode::NetcodeClientModule>();
	world.import<netcode::DisconnectedOverlayModule>();
	world.import<pause_menu::PauseMenuModule>();
	world.import<start_screen::StartScreenModule>();

	world.component<hangar::HangarSceneTag>();
	engine::scene::RegisterScene<hangar::HangarSceneTag>(world, std::make_shared<hangar::HangarScene>());
}

} // namespace trillek::client
