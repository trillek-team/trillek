#pragma once

#include <flecs.h>

namespace trillek::netcode {

// Client-local tag on the world: the person dismissed the Disconnected overlay, so the Client quits. The Client's
// main loop ends once it is there.
struct QuitRequested {};

// Client-local tag on the world: the person chose the Disconnected overlay's Start screen button. Whatever runs the
// Client's Sessions (start_screen::SessionRunner) ends the lost Session and opens the Start screen between Frames,
// taking this tag off.
struct StartScreenRequested {};

// Client Module: the Disconnected overlay. Once the world has ConnectionLost (netcode_client_module.hpp), it covers
// the screen with "Disconnected: <reason>" over two buttons, frees the cursor, and removes itself once ConnectionLost
// is gone. Start screen adds StartScreenRequested; Quit adds QuitRequested. There is no reconnect.
class DisconnectedOverlayModule {
public:
	explicit DisconnectedOverlayModule(flecs::world& world);
};

} // namespace trillek::netcode
