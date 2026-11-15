#pragma once

#include <flecs.h>

namespace trillek::netcode {

// Client-local tag on the world: the person dismissed the Disconnected overlay, so the Client quits. The Client's
// main loop ends once it is there.
struct QuitRequested {};

// Client Module: the Disconnected overlay. Once the world has ConnectionLost (netcode_client_module.hpp), it covers
// the screen with "Disconnected: <reason>", frees the cursor, and on the next key or mouse press adds QuitRequested.
// There is no reconnect.
class DisconnectedOverlayModule {
public:
	explicit DisconnectedOverlayModule(flecs::world& world);
};

} // namespace trillek::netcode
