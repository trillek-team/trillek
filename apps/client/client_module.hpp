#pragma once

#include <flecs.h>

namespace trillek::client {

// The Client executable's top-level Flecs module: imports the optional Framework modules the Client needs (physics)
// and the Client Modules, AvatarInputModule (which brings FocusModule), ScreenTextureModule, NetcodeClientModule and the Disconnected overlay,
// and registers HangarScene. Import it after the EngineContext and the Modules for both worlds. It doesn't activate
// the scene: activation runs the scene's Load right away, and inside this constructor that would put HangarSceneRoot
// under the module's scope, so `main` activates it.
class ClientModule {
public:
	explicit ClientModule(flecs::world& world);
};

} // namespace trillek::client
