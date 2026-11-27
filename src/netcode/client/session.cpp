#include "netcode/client/session.hpp"

#include <utility>
#include <vector>

#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/gns_transport.hpp"
#include "netcode/netcode_module.hpp"
#include "netcode/server/netcode_server_module.hpp"

namespace trillek::netcode {

namespace {

// A new Integrated Server, with the Client's own end of the pair joining it, ready for the Client to join.
struct IntegratedStart {
	std::unique_ptr<Server> server;
	std::unique_ptr<Transport> clientEnd;
};

std::expected<IntegratedStart, std::string> MakeIntegratedServer(const SessionSetup& setup, const ClientFlags& flags) {
	auto server = std::make_unique<Server>(setup.assetDirectory, setup.integratedRestApi, setup.savePath, setup.seedPath);
	// A save that won't load (the Server logged why) stops the Session rather than start over it.
	if (server->LoadError()) {
		return std::unexpected("the save won't load: " + *server->LoadError());
	}
	server->World().get_mut<JoinConfig>().maxPlayers = flags.maxPlayers;
	// This Client joins its own Integrated Server like any other Client: through a transport, here a pair.
	auto pair = setup.transports.integratedPair();
	if (!pair) {
		return std::unexpected("can't reach the Integrated Server: " + pair.error());
	}
	server->AddTransport(std::move(pair->listening), true);
	if (flags.mode == PlayMode::Hosting) {
		if (const auto opened = server->Open(flags.hostPort, setup.conditioner); !opened) {
			return std::unexpected("can't host: " + opened.error());
		}
	}
	return IntegratedStart{.server = std::move(server), .clientEnd = std::move(pair->connecting)};
}

void DeactivateScenes(const flecs::world& world) {
	std::vector<flecs::entity> active;
	world.query_builder().with<engine::scene::Active>().with<engine::scene::SceneComponent>().build().each(
		[&active](const flecs::entity scene) { active.push_back(scene); }
	);
	for (const flecs::entity scene : active) {
		scene.remove<engine::scene::Active>();
	}
}

} // namespace

SessionTransports GnsSessionTransports() {
	return {.remote = MakeGnsClient, .integratedPair = MakeGnsSocketPair};
}

Session::Session(const PlayMode mode, std::unique_ptr<Server> server) : mode(mode), server(std::move(server)) {}

void Session::BeforeFrame(const float dt) {
	if (server) {
		server->Step(dt);
	}
	connection->Poll();
}

void Session::AfterFrame() { connection->Flush(); }

std::expected<Session, std::string>
StartSession(flecs::world& world, const SessionSetup& setup, const ClientFlags& flags) {
	std::unique_ptr<Server> server;
	std::unique_ptr<Transport> transport;
	if (flags.mode == PlayMode::Connecting) {
		auto remote = setup.transports.remote();
		if (!remote) {
			return std::unexpected("can't reach the network: " + remote.error());
		}
		transport = std::move(*remote);
	}
	else {
		auto integrated = MakeIntegratedServer(setup, flags);
		if (!integrated) {
			return std::unexpected(integrated.error());
		}
		server = std::move(integrated->server);
		transport = std::move(integrated->clientEnd);
	}
	// The Network Conditioner goes around the Client's end when the --net-* flags ask for a worse network.
	transport = ConditionOnSteadyClock(std::move(transport), setup.conditioner, setup.conditionerSeed);

	engine::scene::ActivateScene<hangar::HangarSceneTag>(world);
	world.set<SessionPlayMode>({.mode = flags.mode, .address = flags.address});
	Session session(flags.mode, std::move(server));
	session.connection = std::make_unique<ServerConnection>(
		world,
		std::move(transport),
		JoinRequest{.username = flags.username, .address = flags.address}
	);
	return session;
}

void EndSession(flecs::world& world, Session session) {
	// The Replicated entities sit at the world's root, not under the scene's, so the scene switch alone would leave
	// them. They take the own Avatar's Prediction state and camera with them.
	world.delete_with<NetworkId>();
	ResetConnectionState(world);
	// Between Frames, while the Local Player is still connected, so their Player Record is written from their Avatar.
	if (session.server) {
		session.server->Save();
	}
	// The Client leaves, then its Integrated Server goes, freeing its REST port and any port it hosted on.
	session.connection.reset();
	session.server.reset();
	world.remove<SessionPlayMode>();
	DeactivateScenes(world);
}

} // namespace trillek::netcode
