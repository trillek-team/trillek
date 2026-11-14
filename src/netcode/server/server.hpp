#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <flecs.h>

#include "engine/ecs/flecs_remote.hpp"
#include "netcode/transport.hpp"

namespace engine {
class EngineContext;
}

namespace trillek::netcode {

// Where a Server's world serves the Flecs REST API.
struct RestApi {
	int port;
	// Whether FLECS_REST_PORT moves it. An Integrated Server ignores the variable, which names its Client's port.
	engine::ecs::RestPortEnv portEnv{engine::ecs::RestPortEnv::Honor};
};

// The authoritative simulation of a game, wherever it runs: a Client steps one beside its own world as its Integrated
// Server, and the Dedicated Server is one stepped alone. It owns a headless world of its own, with the hangar loaded,
// its colliders built and its Computers running, and the transports that reach it. Nothing else reaches that world:
// a Client's world talks to it only through a Transport.
//
// Single-threaded: construct it, step it and destroy it on one thread.
class Server {
public:
	// Builds the world and loads the hangar into it. `assetDirectory` is where the level, the colliders' models and
	// the Computers' ROMs are found, as a Platform's AssetDirectory() reports it. The world logs as `server`, and
	// serves the REST API when `restApi` says where.
	explicit Server(std::string assetDirectory, std::optional<RestApi> restApi = std::nullopt);
	~Server();

	Server(const Server&) = delete;
	Server& operator=(const Server&) = delete;

	// Runs one Frame of the Server, `dt` seconds after the last: polls every transport, then runs the world's fixed
	// step, which runs the Ticks that `dt` owes.
	void Step(float dt);

	// Hands the Server one end of a transport to poll, such as the listening end of the Integrated Server's pair.
	void AddTransport(std::unique_ptr<Transport> transport);

	// Opens the Server to connections from outside the process on UDP `port`. Callable at any time. A stub until
	// Hosting and Dedicated joining arrive: it opens nothing yet.
	void Open(std::uint16_t port);

	// The Server's world, for the REST API, tests and tools. Game code in another world never reads it.
	[[nodiscard]] flecs::world& World();

private:
	// Declared first so it is destroyed last: the transports go before the world they deliver into.
	std::unique_ptr<engine::EngineContext> context_;
	std::vector<std::unique_ptr<Transport>> transports_;
};

} // namespace trillek::netcode
