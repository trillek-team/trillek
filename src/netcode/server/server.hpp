#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <flecs.h>

#include "avatar/server/avatar_spawner.hpp"
#include "engine/ecs/flecs_remote.hpp"
#include "netcode/messages.hpp"
#include "netcode/network_conditioner.hpp"
#include "netcode/server/netcode_server_module.hpp"
#include "netcode/server/player_records.hpp"
#include "netcode/server/replication.hpp"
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
// A Client joins by connecting on one of the transports and saying Hello. The Server answers Reject, and closes the
// connection, for a protocol version mismatch, a bad username, a username a connected Player holds (in any case) or
// a full Server (JoinConfig). Otherwise it answers Welcome, under the username given, trimmed, or the lowest free
// `Player N` for none, having spawned the Player's Avatar: where their Player Record says if the username has one,
// else at the next Spawn Point. Leaving and dropping are alike: a named Player's record is written, and the Avatar is
// destroyed, which the next Delta Update tells every other Client. A welcomed Client is sent the level's
// bindings and every spawn on the reliable lane, then Snapshot Replication on the unreliable lane every
// ReplicationConfig::sendIntervalTicks Ticks: a Delta Update against the state it last acknowledged, or a Full Sync
// until it has acknowledged one, or once what it acknowledged has left its ring. Stream Replication goes on the
// reliable lane: a Full Sync right after the spawns, then on each send whatever Stream components changed, split under
// ReplicationConfig::streamMessageCap and the transport's largest reliable message. Each entity spawned since the last
// send (a joining Player's Avatar, a placed Structure) reaches the Clients already playing ahead of that send's Stream
// changes. Bindings made after the level
// loaded (Replication::Bind) go with the Stream send, after the state that builds their entities and before the
// entities' own; a joining Client is sent every live one with its Full Sync.
//
// From then on the Client's Commands go into its Player's queue (PlayerCommands on the Avatar), which applies them
// on the Tick; each Snapshot message tells the Client the last Input Command applied.
//
// Given a save path, the Server loads the save straight after the level, before any transport exists, and Save writes
// it (see saving/server/save_file.hpp). Given a Seed path too, a Server whose save file is missing loads the Seed
// instead, the same way, and the Seed is ignored when the save exists. The Seed is never written: Save writes the save
// path alone, so from the first save on the world lives there. A Seed that is missing, won't parse or has an unknown
// version is a load error as a bad save is. The Server also saves itself after the Tick that reaches kAutosaveTicks Ticks since
// its last save, never in the middle of one. A save that won't load is reported by LoadError, and then the Server
// never writes the file: the Game is to stop.
//
// Single-threaded: construct it, step it and destroy it on one thread.
class Server {
public:
	// Builds the world and loads the hangar into it. `assetDirectory` is where the level, the colliders' models and
	// the Computers' ROMs are found, as a Platform's AssetDirectory() reports it. The world logs as `server`, and
	// serves the REST API when `restApi` says where.
	explicit Server(
		std::string assetDirectory,
		std::optional<RestApi> restApi = std::nullopt,
		std::optional<std::filesystem::path> savePath = std::nullopt,
		std::optional<std::filesystem::path> seedPath = std::nullopt
	);
	~Server();

	Server(const Server&) = delete;
	Server& operator=(const Server&) = delete;

	// Runs one Frame of the Server, `dt` seconds after the last: polls every transport and answers what arrived,
	// applies the Action Commands due, runs the world's fixed step, which runs the Ticks that `dt` owes, then sends
	// replicated state if a send is due.
	void Step(float dt);

	// Hands the Server one end of a transport to poll, such as the listening end of the Integrated Server's pair.
	// `local` says this is the Client's own in-memory link to its Integrated Server: the first connection on it that
	// gives no username is the Local Player, whose Avatar is named `Player` and whose Player Record has a slot of its
	// own. Any other transport's guests are `Player N` and leave no record.
	void AddTransport(std::unique_ptr<Transport> transport, bool local = false);

	// Writes the save now, after writing a Player Record for every connected named Player and the Local Player from
	// their live Avatars. Call it between Steps. A no-op without a save path or after a failed load; a failed write
	// logs the error and leaves the old file.
	void Save();

	// Why the save (or the Seed) wouldn't load, if it wouldn't: the Server never writes the save.
	[[nodiscard]] const std::optional<std::string>& LoadError() const { return loadError_; }

	// Ticks between autosaves: 60 s at the default 60 Hz.
	static constexpr std::uint64_t kAutosaveTicks = 3600;

	// Opens the Server to connections from outside the process on UDP `port`, behind a Network Conditioner when
	// `conditioner` asks for a worse network. Callable at any time, once. From then on the Server ignores Pause and
	// Resume, so nobody's pause stops the others, and a paused Server resumes. The error says why it can't listen.
	std::expected<void, std::string> Open(std::uint16_t port, ConditionerSettings conditioner = {});

	// The Server's world, for the REST API, tests and tools. Game code in another world never reads it.
	[[nodiscard]] flecs::world& World();

	// The Server's Replication, which hands out Network Ids.
	[[nodiscard]] Replication& TheReplication() { return *replication_; }

private:
	// One connection a transport accepted. Its Player exists once it is welcomed.
	struct Connection {
		Transport* transport{nullptr};
		bool welcomed{false};
		std::string username;
		// Whether the Player chose the username, so leaving writes a Player Record. A guest's was assigned.
		bool named{false};
		// Whether this is the Local Player, who has a Player Record of its own though it is no named Player.
		bool localPlayer{false};
		// Whether leaving, and a save, write a Player Record for this Player.
		[[nodiscard]] bool HasRecord() const { return named || localPlayer; }
		NetworkId avatar;
		// The Server Tick of the newest Snapshot send the Client says it received whole.
		std::optional<std::uint64_t> acknowledged;
		// What each recent send told the Client the state was, by Server Tick: the Baselines a Delta Update can use.
		std::map<std::uint64_t, std::shared_ptr<const EntityStates>> ring;
		std::optional<std::uint64_t> lastFullSync;
		// What Stream Replication has sent the Client, which the next send's changes are computed against.
		StreamBaseline stream;
	};

	// Loads what the Server starts from: the save, or the Seed when there is no save file.
	void LoadStart();
	void Handle(Transport& transport, const TransportEvent& event);
	void HandleMessage(ConnectionId id, Connection& connection, const Message& message);
	void Join(ConnectionId id, Connection& connection, const Hello& hello);
	// The username the Server gives `hello` (trimmed, or empty for a guest), or why it refuses it.
	[[nodiscard]] std::expected<std::string, std::string> Admit(const Hello& hello) const;
	void Refuse(ConnectionId id, Connection& connection, const std::string& reason);
	void Leave(ConnectionId id);
	void ReceiveCommands(Connection& connection, const InputCommands& message);
	void ReceiveAction(const Connection& connection, const ActionCommand& message);
	[[nodiscard]] PlayerCommands* QueueOf(const Connection& connection) const;
	// "Player N", N the lowest number from 1 that no connected Player holds.
	[[nodiscard]] std::string GuestName() const;
	// Writes `connection`'s Player Record from its live `avatar`, in the by-username map or the Local Player's slot.
	void WriteRecord(const Connection& connection, flecs::entity avatar);
	// Puts `connection`'s Player Record on `avatar`, a fresh Avatar, and says whether it had one.
	bool RestoreRecord(const Connection& connection, flecs::entity avatar) const;
	// Writes a Player Record for every connected Player who has one.
	void WritePlayerRecords();
	void SendReplication();
	// Sends the Client its Stream changes and `bindings`: first the changes of every entity it can already place, then
	// the bindings, which may need those to build their entities, then the bound entities' own changes. Returns how many
	// bytes it sent.
	std::size_t SendStream(ConnectionId id, Connection& connection, const std::vector<Binding>& bindings);
	void SendSnapshot(
		ConnectionId id, Connection& connection, std::uint64_t tick, const std::shared_ptr<const EntityStates>& current
	);

	// A directory under the system's temporary one for the Drives' working copies when there is no save to keep them
	// beside, removed with the Server. Declared before the world, so it goes after the world has closed its files.
	struct ScratchDirectory {
		explicit ScratchDirectory(std::filesystem::path path) : path(std::move(path)) {}
		~ScratchDirectory();
		ScratchDirectory(const ScratchDirectory&) = delete;
		ScratchDirectory& operator=(const ScratchDirectory&) = delete;
		std::filesystem::path path;
	};
	std::optional<ScratchDirectory> driveScratch_;

	// Declared before the transports, so the transports go before the world they deliver into.
	std::unique_ptr<engine::EngineContext> context_;
	std::vector<std::unique_ptr<Transport>> transports_;
	// The transports that are a Client's link to its own Integrated Server (AddTransport).
	std::set<const Transport*> localTransports_;
	std::unique_ptr<Replication> replication_;
	std::unique_ptr<avatar::AvatarSpawner> spawner_;
	std::unique_ptr<PlayerRecords> records_;
	std::map<ConnectionId, Connection> connections_;
	// The first Tick count at which the next send goes out.
	std::uint64_t nextSendTick_ = 0;
	std::optional<std::filesystem::path> savePath_;
	std::optional<std::filesystem::path> seedPath_;
	std::optional<std::string> loadError_;
	// The Tick count at which the next autosave is due.
	std::uint64_t nextSaveTick_ = kAutosaveTicks;
};

} // namespace trillek::netcode
