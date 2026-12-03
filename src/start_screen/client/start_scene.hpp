#pragma once

#include <string>

#include <flecs.h>

#include "engine/engine.hpp"
#include "netcode/client/client_flags.hpp"

namespace trillek::start_screen {

// Tag naming the Start screen's scene, which the Client is on whenever no Session runs. The input gate reads whether
// it is active.
struct StartSceneTag {};

// Client-local singleton: what the Start screen's fields hold, kept for the run and written nowhere, and why the last
// Session asked for from it didn't start or couldn't join, shown under the buttons until the next one starts. An
// empty username plays as the Local Player offline and takes a Server-assigned name online.
struct StartScreenFields {
	std::string username;
	// Feeds only Join. Starts as localhost on the game port.
	std::string address;
	std::string reason;
};

// Client-local singleton, set by a Start screen button: the Session the Player asked for. SessionRunner takes it
// between Frames, since a Session starts and ends outside the world's Frame.
struct SessionRequested {
	netcode::PlayMode mode{netcode::PlayMode::Offline};
};

// The Start screen: a menu scene with the logo across the top over a backdrop of its black, and below it a form with
// the username and address fields, the buttons Play offline, Host, Join, Settings and Quit, and the reason the last
// try failed under them. Settings opens the settings modal (settings::OpenSettings) over the screen. Load builds it
// under one root from StartScreenFields, positioned with UIAnchor, and acquires the logo texture; Unload destroys the
// root and releases the texture. No Server and no Avatar exist behind it.
class StartScene : public engine::scene::SceneBase {
public:
	void InitializePipeline(const flecs::world& world) override;
	void Load(flecs::world& world) override;
	void Unload(flecs::world& world) override;

private:
	flecs::entity sceneRoot_;
	// The logo's texture handle while loaded, -1 when not (or when the Platform can't load textures).
	int logo_ = -1;
	std::string logoPath_;
};

// Client Module for the Start screen: registers StartScreenFields (the address field filled in with
// localhost:kDefaultGamePort), SessionRequested and the Start scene. Its ShowStartScreenReason system keeps the
// reason label's text in step with StartScreenFields. The Quit button adds netcode::QuitRequested, which ends the
// Client's main loop.
class StartScreenModule {
public:
	explicit StartScreenModule(flecs::world& world);
};

} // namespace trillek::start_screen
