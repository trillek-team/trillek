#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <flecs.h>

#include "netcode/client/client_flags.hpp"
#include "netcode/client/server_connection.hpp"
#include "netcode/network_conditioner.hpp"
#include "netcode/server/server.hpp"
#include "netcode/transport.hpp"

namespace trillek::netcode {

// How a Session makes the transports it joins over. The Client uses GNS (GnsSessionTransports); tests use the
// in-memory transport.
struct SessionTransports {
	// Connecting: the Client's end for joining another Server, not yet connected.
	std::function<std::expected<std::unique_ptr<Transport>, std::string>()> remote;
	// Offline and Hosting: the pair joining the Client to its Integrated Server.
	std::function<std::expected<TransportPair, std::string>()> integratedPair;
};

// The Client's transports over GameNetworkingSockets: its UDP client end and the socket pair.
[[nodiscard]] SessionTransports GnsSessionTransports();

// What every Session in one run of the Client starts from. It lasts the run (ADR 0011).
struct SessionSetup {
	// Where the Integrated Server finds the level, as the Platform's AssetDirectory() reports it.
	std::string assetDirectory;
	// Where the Integrated Server serves the Flecs REST API, if anywhere.
	std::optional<RestApi> integratedRestApi;
	// The Integrated Server's save, if it keeps one.
	std::optional<std::filesystem::path> savePath;
	// The Seed an Integrated Server with no save starts from, if any.
	std::optional<std::filesystem::path> seedPath;
	// The Network Conditioner around the Client's end, and around a Hosting Integrated Server's.
	ConditionerSettings conditioner;
	// The Client end's Network Conditioner seed, fixed so a bad connection plays the same way twice.
	std::uint64_t conditionerSeed{};
	SessionTransports transports;
};

// One Session the Client is playing: its connection to its Server and, Offline or Hosting, the Integrated Server
// itself, a second world in this process stepped on the Client's thread. StartSession makes one and EndSession is its
// one cleanup; destroying one without EndSession leaves the Server but never touches the Client's world.
//
// Single-threaded, on the thread that owns the Client's world.
class Session {
public:
	Session(Session&&) noexcept = default;
	Session& operator=(Session&&) noexcept = default;
	~Session() = default;

	[[nodiscard]] PlayMode Mode() const { return mode; }
	[[nodiscard]] ServerConnection& Connection() { return *connection; }
	// The Integrated Server, or null when Connecting.
	[[nodiscard]] Server* IntegratedServer() { return server.get(); }

	// Before the Client's Frame: steps the Integrated Server, if any, by `dt` seconds, then polls the connection, so the
	// Frame's first Tick applies what the Server sent.
	void BeforeFrame(float dt);
	// After the Frame's Ticks: sends the Commands they queued.
	void AfterFrame();

private:
	friend std::expected<Session, std::string> StartSession(flecs::world&, const SessionSetup&, const ClientFlags&);
	friend void EndSession(flecs::world&, Session);

	Session(PlayMode mode, std::unique_ptr<Server> server);

	PlayMode mode;
	// Declared before the connection, so the Client leaves before the Server goes.
	std::unique_ptr<Server> server;
	std::unique_ptr<ServerConnection> connection;
};

// Starts a Session in `world` as `flags.mode` says. Offline and Hosting build an Integrated Server (loading the save,
// taking flags.maxPlayers) and join it over an integratedPair; Hosting opens it on flags.hostPort as well. Connecting
// joins flags.address. Either way the Client joins as flags.username, the hangar scene is activated so Replication
// finds the level, the world's SessionPlayMode says flags.mode, and the connection is made: a connect that fails at
// once is a Session whose connection is already Disconnected, with ConnectionLost set. The error says why no Session
// started: the save won't load, the network can't start, or the port can't be opened. Nothing in `world` has changed
// then.
//
// `world` is a Client's world with the Client Modules imported and the hangar scene registered, and no Session.
std::expected<Session, std::string> StartSession(flecs::world& world, const SessionSetup& setup, const ClientFlags& flags);

// Ends `session`, leaving `world` as it was before the Session started (ADR 0011): it destroys every entity with a
// Network Id, resets the per-connection state (ResetConnectionState), saves and then destroys the Integrated Server,
// destroys the connection and its transport, removes SessionPlayMode, and deactivates the active scene. Call it
// between Frames.
void EndSession(flecs::world& world, Session session);

} // namespace trillek::netcode
