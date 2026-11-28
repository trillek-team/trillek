#pragma once

#include <expected>
#include <optional>
#include <string>

#include <flecs.h>

#include "logging/stopwatch.hpp"
#include "netcode/client/client_flags.hpp"
#include "netcode/client/session.hpp"

namespace trillek::start_screen {

// Plays the Client's Sessions one at a time, for the whole run: the one the flags chose, or each one a Start screen
// button asks for (SessionRequested). It steps the Session around each Frame and ends it. A Session asked for from
// the Start screen that is refused, or can't reach its Server, before Welcome ends at once, back on the Start screen
// with the reason in StartScreenFields; the fields keep what was typed. A Session lost after Welcome, or one the
// flags started that can't connect, is left for the Disconnected overlay, whose Start screen button
// (netcode::StartScreenRequested) ends the Session and returns here.
//
// Every call that starts or ends a Session goes between Frames: BeforeFrame, StartFromFlags, ShowStartScreen and End.
// `world` is a Client's world with the Client Modules and StartScreenModule imported, and must outlive this.
class SessionRunner {
public:
	// `launch` gives a Session asked for from the Start screen its host port and max Players.
	SessionRunner(flecs::world& world, netcode::SessionSetup setup, netcode::ClientFlags launch);

	// Starts the Session the launch flags chose, skipping the Start screen. The error says why none started.
	std::expected<void, std::string> StartFromFlags();

	// Opens the Start screen, as the Client does when no flag chose a Session.
	void ShowStartScreen();

	// Before the Client's Frame: starts the Session a button asked for, then steps the Session (its Integrated Server
	// and the connection's Poll), and returns to the Start screen if its join has failed or the Disconnected overlay
	// asked for it.
	void BeforeFrame(float dt);

	// After the Frame's Ticks: sends the Commands they queued. After the first Frame since Welcome, it logs how long
	// joining took.
	void AfterFrame();

	// Ends the Session, if one runs. Before the world goes.
	void End();

	// The Session being played, or null on the Start screen.
	[[nodiscard]] netcode::Session* Current() { return session ? &*session : nullptr; }

private:
	void StartRequested(netcode::PlayMode mode);
	void ReturnIfJoinFailed();
	void ReturnToStartScreen(std::string reason);

	flecs::world& world;
	netcode::SessionSetup setup;
	netcode::ClientFlags launch;
	std::optional<netcode::Session> session;
	// Whether the Session came from the Start screen, so a failed join goes back there.
	bool fromStartScreen = false;
	// Running from when the Session was asked for until the first Frame after Welcome, which the log keeps as how long
	// joining took: loading the save, the Full Sync, and building what it carries.
	std::optional<logging::Stopwatch> joining;
};

} // namespace trillek::start_screen
