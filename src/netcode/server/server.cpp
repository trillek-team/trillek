#include "netcode/server/server.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <span>
#include <utility>

#include "aim/aim.hpp"
#include "avatar/avatar_module.hpp"
#include "building/building_module.hpp"
#include "building/clearance.hpp"
#include "building/server/building_server_module.hpp"
#include "building/server/drive_server.hpp"
#include "computers/computer_module.hpp"
#include "computers/server/computer_server_module.hpp"
#include "computers/server/focus_server_module.hpp"
#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "logging/stopwatch.hpp"
#include "movement/movement_module.hpp"
#include "movement/server/movement_server_module.hpp"
#include "netcode/commands.hpp"
#include "netcode/encoding.hpp"
#include "netcode/gns_transport.hpp"
#include "netcode/server/usernames.hpp"
#include "saving/server/save_file.hpp"

namespace trillek::netcode {

namespace {

// What the Local Player is called in game.
constexpr std::string_view kLocalPlayerName = "Player";

// Moves a new Avatar the least way that puts its body clear of every Part, whether its Spawn Point or its Player
// Record put it there: Structures can be built over either after the fact, and a body started deep inside one is
// stuck. Left where it is when nothing within building::kClearSearchRadius is clear.
void StandClearOfParts(const flecs::entity avatar) {
	const auto capsule = aim::CapsuleOf(avatar);
	if (!capsule) {
		return;
	}
	const auto shift = building::ShiftClearOfParts(avatar.world(), *capsule);
	if (!shift) {
		engine::ecs::Log(avatar.world()).warn("[Server] Avatar spawned inside a Structure, and nowhere near is clear");
		return;
	}
	if (*shift != glm::vec3{0.0F}) {
		avatar.get_mut<engine::spatial::Transform>().position += *shift;
	}
}

// A directory of its own under the system's temporary one for the Server `server`, named so two Servers in a process or
// a stale one from a crashed run never share it.
std::filesystem::path ScratchDirectoryPath(const Server* const server) {
	const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
	return std::filesystem::temp_directory_path()
		/ std::format("trillek_drives_{:x}_{:x}", reinterpret_cast<std::uintptr_t>(server), stamp);
}

} // namespace

Server::ScratchDirectory::~ScratchDirectory() {
	std::error_code ignored;
	std::filesystem::remove_all(path, ignored);
}

Server::Server(
	std::string assetDirectory,
	const std::optional<RestApi> restApi,
	std::optional<std::filesystem::path> savePath,
	std::optional<std::filesystem::path> seedPath
) :
		context_(
			std::make_unique<engine::EngineContext>(
				std::make_unique<engine::platform::HeadlessPlatform>(std::move(assetDirectory))
			)
		),
		savePath_(std::move(savePath)),
		seedPath_(std::move(seedPath)) {
	flecs::world& world = *context_->GetWorld();
	engine::ecs::SetWorldLogger(world, "server");
	// Before any Module below, as the Client's main does for its world. Flecs' stats components keep one id for the
	// whole process, taken from the first world that serves REST; a second world must import them while those ids are
	// still free, which holds as long as both worlds do it straight after EngineContext.
	if (restApi) {
		engine::ecs::InitializeRemoteAPI(world, restApi->port, restApi->portEnv);
	}

	// EngineContext has already imported the level module, so every Module below registers its level loaders. Then
	// the Jolt backend that builds the hangar's colliders, the Modules for both worlds and the Server Modules. No
	// Client Module: nothing here samples input, uploads a texture or draws.
	context_->GetModuleRegistry().Import(world, {"physics"});
	world.import<movement::MovementModule>();
	world.import<avatar::AvatarModule>();
	world.import<computers::ComputerModule>();
	world.import<computers::ComputerServerModule>();
	world.import<computers::FocusServerModule>();
	world.import<building::BuildingModule>();
	world.import<building::BuildingServerModule>();
	world.import<NetcodeServerModule>();
	world.import<movement::MovementServerModule>();
	if (const auto prefab = avatar::DefineAvatarPrefab(world); !prefab) {
		engine::ecs::Log(world).error("[Server] {}", prefab.error());
	}
	if (const auto prefabs = building::DefineBuildingPrefabs(world); !prefabs) {
		engine::ecs::Log(world).error("[Server] {}", prefabs.error());
	}

	// Activated outside any module constructor, so the scene root sits at the world's root as it does on the Client.
	world.component<hangar::HangarSceneTag>();
	engine::scene::RegisterScene<hangar::HangarSceneTag>(world, std::make_shared<hangar::HangarScene>());
	engine::scene::ActivateScene<hangar::HangarSceneTag>(world);
	engine::ecs::Log(world).info("[Server] Hangar loaded");

	// After every Module that marks a Replicated Component, and with the level as it loaded.
	replication_ = std::make_unique<Replication>(world);
	replication_->BindLevel();
	world.set<ReplicationRef>({replication_.get()});
	spawner_ = std::make_unique<avatar::AvatarSpawner>(world);
	records_ = std::make_unique<PlayerRecords>(world);

	// The Drives' working copies go beside the save, or, with none, in a directory of their own that goes with the
	// Server.
	std::filesystem::path drives;
	if (savePath_) {
		drives = saving::DrivesDirectory(*savePath_);
	}
	else {
		drives = ScratchDirectoryPath(this);
		driveScratch_.emplace(drives);
	}
	world.set<building::DriveFiles>({.directory = std::move(drives)});

	// Before any transport exists, so nobody connects to a half-built world. The save if there is one, else the Seed.
	LoadStart();
}

void Server::LoadStart() {
	flecs::world& world = World();
	std::error_code ignored;
	const bool saved = savePath_ && std::filesystem::exists(*savePath_, ignored);
	if (!saved && seedPath_) {
		// LoadSave takes a missing file for an empty world, which is right for a save and wrong for a Seed.
		if (!std::filesystem::exists(*seedPath_, ignored)) {
			loadError_ = std::format("the Seed {} is missing", seedPath_->string());
		}
		else if (const auto loaded = saving::LoadSave(world, *records_, *seedPath_); !loaded) {
			loadError_ = loaded.error();
		}
		if (loadError_) {
			engine::ecs::Log(world).error("[Server] Can't load the Seed: {}", *loadError_);
		}
		else {
			engine::ecs::Log(world).info("[Server] Seed {} loaded", seedPath_->string());
		}
		return;
	}
	if (savePath_) {
		if (const auto loaded = saving::LoadSave(world, *records_, *savePath_); !loaded) {
			loadError_ = loaded.error();
			engine::ecs::Log(world).error("[Server] Can't load the save: {}", *loadError_);
		}
		else {
			engine::ecs::Log(world).info("[Server] Save {} loaded", savePath_->string());
		}
	}
}

Server::~Server() {
	// Everyone hears why the game ended rather than a transport's own words for its teardown.
	for (const auto& [id, connection] : connections_) {
		connection.transport->Disconnect(id, "the Server shut down");
	}
}

void Server::Step(const float dt) {
	const engine::profiling::Zone zone{"Server::Step"};
	for (const auto& transport : transports_) {
		for (const auto& event : transport->Poll()) {
			Handle(*transport, event);
		}
	}
	ApplyDueActions(World());
	engine::fixed_step::RunFrame(*context_->GetWorld(), dt);
	context_->GetDeferredTaskQueue().ProcessTasks();
	SendReplication();
	const std::uint64_t tick = World().get<engine::fixed_step::FixedStepState>().tick;
	if (tick >= nextSaveTick_) {
		nextSaveTick_ = tick + kAutosaveTicks;
		Save();
	}
}

void Server::AddTransport(std::unique_ptr<Transport> transport, const bool local) {
	if (local) {
		localTransports_.insert(transport.get());
	}
	transports_.push_back(std::move(transport));
}

void Server::WritePlayerRecords() {
	for (const auto& [id, connection] : connections_) {
		const flecs::entity avatar = connection.welcomed ? replication_->Find(connection.avatar) : flecs::entity();
		if (!avatar) {
			continue;
		}
		if (connection.HasRecord()) {
			WriteRecord(connection, avatar);
		}
	}
}

void Server::WriteRecord(const Connection& connection, const flecs::entity avatar) {
	if (connection.localPlayer) {
		records_->WriteLocal(avatar);
	}
	else {
		records_->Write(connection.username, avatar);
	}
}

bool Server::RestoreRecord(const Connection& connection, const flecs::entity avatar) const {
	return connection.localPlayer ? records_->RestoreLocal(avatar) : records_->Restore(connection.username, avatar);
}

void Server::Save() {
	if (!savePath_ || loadError_) {
		return;
	}
	WritePlayerRecords();
	if (const auto saved = saving::WriteSave(World(), *records_, *savePath_); !saved) {
		engine::ecs::Log(World()).error("[Server] Can't save: {}", saved.error());
	}
}

std::expected<void, std::string> Server::Open(const std::uint16_t port, const ConditionerSettings conditioner) {
	flecs::world& world = World();
	if (world.has<OpenToOutside>()) {
		return std::unexpected("the Server is already open");
	}
	auto listener = MakeGnsListener(port);
	if (!listener) {
		return std::unexpected(listener.error());
	}
	// The Network Conditioner's seed in a Game, fixed so a bad connection plays the same way twice.
	constexpr std::uint64_t kConditionerSeed = 1;
	AddTransport(ConditionOnSteadyClock(std::move(*listener), conditioner, kConditionerSeed));
	world.add<OpenToOutside>();
	world.remove<engine::scene::Paused>();
	engine::ecs::Log(world).info("[Server] Open to outside connections on UDP port {}", port);
	return {};
}

flecs::world& Server::World() { return *context_->GetWorld(); }

void Server::Handle(Transport& transport, const TransportEvent& event) {
	if (const auto* accepted = std::get_if<Accepted>(&event)) {
		connections_[accepted->connection] = Connection{.transport = &transport};
		return;
	}
	if (const auto* disconnected = std::get_if<Disconnected>(&event)) {
		Leave(disconnected->connection);
		return;
	}
	const auto* received = std::get_if<Received>(&event);
	if (received == nullptr) {
		return;
	}
	const auto connection = connections_.find(received->connection);
	if (connection == connections_.end()) {
		return;
	}
	const auto message = DecodeMessage(received->payload);
	if (!message) {
		engine::ecs::Log(World()).warn("[Server] Dropping a message: {}", message.error());
		return;
	}
	HandleMessage(received->connection, connection->second, *message);
}

void Server::HandleMessage(const ConnectionId id, Connection& connection, const Message& message) {
	if (const auto* hello = std::get_if<Hello>(&message)) {
		if (!connection.welcomed) {
			Join(id, connection, *hello);
		}
		return;
	}
	if (!connection.welcomed) {
		return;
	}
	if (const auto* commands = std::get_if<InputCommands>(&message)) {
		ReceiveCommands(connection, *commands);
		return;
	}
	if (const auto* action = std::get_if<ActionCommand>(&message)) {
		ReceiveAction(connection, *action);
		return;
	}
	engine::ecs::Log(World()).debug("[Server] Dropping a message the Server doesn't take from a Client");
}

void Server::ReceiveCommands(Connection& connection, const InputCommands& message) {
	// The unreliable lane can reorder, so an older acknowledgement never replaces a newer one.
	if (message.acknowledged && (!connection.acknowledged || *message.acknowledged > *connection.acknowledged)) {
		connection.acknowledged = message.acknowledged;
	}
	PlayerCommands* commands = QueueOf(connection);
	if (commands == nullptr) {
		return;
	}
	for (const auto& command : message.commands) {
		const CommandType* type = FindCommand(World(), command.command);
		if (type == nullptr || type->kind != CommandKind::Input) {
			engine::ecs::Log(World()).warn("[Server] Dropping '{}': not an Input Command", command.command);
			continue;
		}
		commands->queue.ReceiveInput(command);
	}
}

void Server::ReceiveAction(const Connection& connection, const ActionCommand& message) {
	PlayerCommands* commands = QueueOf(connection);
	const CommandType* type = FindCommand(World(), message.command.command);
	if (commands == nullptr || type == nullptr || type->kind != CommandKind::Action) {
		engine::ecs::Log(World()).warn("[Server] Dropping '{}': not an Action Command", message.command.command);
		return;
	}
	commands->queue.ReceiveAction(message.command);
}

PlayerCommands* Server::QueueOf(const Connection& connection) const {
	const flecs::entity avatar = replication_->Find(connection.avatar);
	return avatar ? avatar.try_get_mut<PlayerCommands>() : nullptr;
}

std::expected<std::string, std::string> Server::Admit(const Hello& hello) const {
	if (hello.protocolVersion != kProtocolVersion) {
		return std::unexpected(std::format(
			"protocol version mismatch: the Server speaks version {} and the Client version {}, so one of them needs "
			"updating",
			kProtocolVersion,
			hello.protocolVersion
		));
	}
	std::string username;
	if (!TrimUsername(hello.username).empty()) {
		auto checked = CheckUsername(hello.username);
		if (!checked) {
			return std::unexpected("bad username: " + checked.error());
		}
		username = std::move(*checked);
		const bool held = std::ranges::any_of(connections_, [&](const auto& entry) {
			return entry.second.welcomed && SameUsername(entry.second.username, username);
		});
		if (held) {
			// GNS times a silent connection out after about 10 s, so a Player whose connection dropped can soon rejoin.
			return std::unexpected(std::format(
				"username in use: a connected Player is '{}'. If that was you on a connection that dropped, the name "
				"frees once the old connection times out, in about 10 seconds",
				username
			));
		}
	}
	const auto players = std::ranges::count_if(connections_, [](const auto& entry) { return entry.second.welcomed; });
	if (const int most = context_->GetWorld()->get<JoinConfig>().maxPlayers; players >= most) {
		return std::unexpected(std::format("server full: it takes {} Players and has {}", most, players));
	}
	return username;
}

void Server::Join(const ConnectionId id, Connection& connection, const Hello& hello) {
	auto admitted = Admit(hello);
	if (!admitted) {
		Refuse(id, connection, admitted.error());
		return;
	}
	connection.named = !admitted->empty();
	// The first guest on the Client's own link is its Local Player, if no other holds the slot.
	connection.localPlayer = !connection.named && localTransports_.contains(connection.transport)
		&& std::ranges::none_of(connections_, [](const auto& entry) { return entry.second.localPlayer; });
	connection.username =
		connection.named ? std::move(*admitted) : (connection.localPlayer ? std::string(kLocalPlayerName) : GuestName());

	// A known username comes back where its record says, instead of at a Spawn Point. A guest never reads a record,
	// so a stranger given a name inherits nothing from whoever last had it.
	std::expected<flecs::entity, std::string> avatar = std::unexpected(std::string());
	if (connection.HasRecord()) {
		avatar = spawner_->Instantiate();
		if (avatar && !RestoreRecord(connection, *avatar)) {
			avatar->destruct();
			avatar = std::unexpected(std::string());
		}
	}
	if (!avatar) {
		avatar = spawner_->Spawn();
	}
	if (!avatar) {
		Refuse(id, connection, avatar.error());
		return;
	}
	StandClearOfParts(*avatar);
	flecs::world& world = World();
	connection.avatar = replication_->Spawn(*avatar, avatar::kAvatarPrefab);
	connection.welcomed = true;
	avatar->set<PlayerCommands>({CommandQueue(world.get<CommandConfig>().queueCapacity)});
	engine::ecs::Log(world).info(
		"[Server] {} joined as Avatar {}",
		connection.username,
		connection.avatar.value
	);

	// Welcome, then everything the Client needs to place state, in order on the reliable lane.
	const auto send = [&](const Message& message) {
		connection.transport->Send(id, Lane::Reliable, EncodeMessage(message));
	};
	send(Welcome{
		.username = connection.username,
		.avatar = connection.avatar,
		.serverTick = world.get<engine::fixed_step::FixedStepState>().tick,
	});
	for (const auto& message : replication_->Introduction()) {
		send(message);
	}
	// Part of the Full Sync, and the slow part of joining a large world, so the log keeps how long it took.
	const logging::Stopwatch stopwatch;
	const std::size_t sent = SendStream(id, connection, replication_->AnyTimeBindings());
	engine::ecs::Log(world).info(
		"[Server] Sent {} the Stream state, {} bytes, in {:.0f} ms",
		connection.username,
		sent,
		stopwatch.Milliseconds()
	);
	// The Clients already playing learn of the new Avatar with the next send, as of any spawn (TakeNewSpawns).
}

void Server::Refuse(const ConnectionId id, Connection& connection, const std::string& reason) {
	engine::ecs::Log(World()).info("[Server] Rejected a Client: {}", reason);
	// The reason goes as a Reject and again as the reason for closing, since a transport may close before it has
	// delivered the message.
	Transport& transport = *connection.transport;
	transport.Send(id, Lane::Reliable, EncodeMessage(Reject{reason}));
	transport.Disconnect(id, reason);
	connections_.erase(id);
}

void Server::Leave(const ConnectionId id) {
	const auto connection = connections_.find(id);
	if (connection == connections_.end()) {
		return;
	}
	if (connection->second.welcomed) {
		engine::ecs::Log(World()).info("[Server] {} left", connection->second.username);
		if (const flecs::entity avatar = replication_->Find(connection->second.avatar)) {
			if (connection->second.HasRecord()) {
				WriteRecord(connection->second, avatar);
			}
			replication_->Forget(connection->second.avatar);
			avatar.destruct();
		}
	}
	connections_.erase(connection);
}

std::string Server::GuestName() const {
	for (int number = 1;; ++number) {
		std::string name = std::format("Player {}", number);
		const bool held = std::ranges::any_of(connections_, [&](const auto& entry) {
			return entry.second.welcomed && SameUsername(entry.second.username, name);
		});
		if (!held) {
			return name;
		}
	}
}

void Server::SendReplication() {
	const flecs::world& world = World();
	const std::uint64_t tick = world.get<engine::fixed_step::FixedStepState>().tick;
	if (tick < nextSendTick_) {
		return;
	}
	const std::uint64_t interval = std::max<std::uint64_t>(world.get<ReplicationConfig>().sendIntervalTicks, 1);
	nextSendTick_ = (tick / interval + 1) * interval;

	// Encoded once, and each Client's Delta Update compares against it.
	const auto current = std::make_shared<const EntityStates>(replication_->Capture());
	const auto bindings = replication_->TakeNewBindings();
	std::vector<std::vector<std::byte>> spawns;
	for (const auto& spawn : replication_->TakeNewSpawns()) {
		spawns.push_back(EncodeMessage(spawn));
	}
	for (auto& [id, connection] : connections_) {
		if (connection.welcomed) {
			// Ahead of the Stream state that needs the spawned entities to land on.
			for (const auto& spawn : spawns) {
				connection.transport->Send(id, Lane::Reliable, spawn);
			}
			SendStream(id, connection, bindings);
			SendSnapshot(id, connection, tick, current);
		}
	}
}

std::size_t
Server::SendStream(const ConnectionId id, Connection& connection, const std::vector<Binding>& bindings) {
	const engine::profiling::Zone zone{"Server::SendStream"};
	const std::size_t largest =
		std::min(World().get<ReplicationConfig>().streamMessageCap, connection.transport->LargestReliableMessage());
	std::size_t sent = 0;
	const auto sendMessage = [&](const std::span<const std::byte> message) {
		connection.transport->Send(id, Lane::Reliable, message);
		sent += message.size();
	};
	const auto send = [&](std::vector<EntityState> changes) {
		for (const auto& message : replication_->PackStream(std::move(changes), largest)) {
			sendMessage(message);
		}
	};
	auto changes = replication_->StreamChanges(connection.stream);
	const auto bound = std::ranges::stable_partition(changes, [&](const EntityState& change) {
		return std::ranges::none_of(bindings, [&](const Binding& binding) { return binding.id == change.id; });
	});
	std::vector<EntityState> boundChanges(std::make_move_iterator(bound.begin()), std::make_move_iterator(bound.end()));
	changes.erase(bound.begin(), bound.end());

	send(std::move(changes));
	for (const auto& message : Replication::PackBindings(bindings, largest)) {
		sendMessage(message);
	}
	send(std::move(boundChanges));
	return sent;
}

void Server::SendSnapshot(
	const ConnectionId id,
	Connection& connection,
	const std::uint64_t tick,
	const std::shared_ptr<const EntityStates>& current
) {
	const auto& config = World().get<ReplicationConfig>();
	const auto acknowledged =
		connection.acknowledged ? connection.ring.find(*connection.acknowledged) : connection.ring.end();
	const bool fullSyncDue = config.fullSyncIntervalTicks > 0
		&& (!connection.lastFullSync || tick - *connection.lastFullSync >= config.fullSyncIntervalTicks);

	// A Full Sync until the Client acknowledges a send the ring still holds.
	SnapshotUpdate header{.serverTick = tick};
	const EntityStates* baseline = &replication_->LevelBaseline();
	if (acknowledged != connection.ring.end() && !fullSyncDue) {
		header.baselineTick = acknowledged->first;
		baseline = acknowledged->second.get();
	}
	else {
		connection.lastFullSync = tick;
	}
	if (const PlayerCommands* commands = QueueOf(connection)) {
		header.lastInputCommand = commands->queue.LastApplied();
	}

	const std::size_t largest = connection.transport->LargestUnreliableMessage();
	for (const auto& message : replication_->Pack(header, ComputeDelta(*current, *baseline), largest)) {
		connection.transport->Send(id, Lane::Unreliable, message);
	}

	connection.ring[tick] = current;
	while (connection.ring.size() > std::max<std::uint32_t>(config.ringSize, 1)) {
		connection.ring.erase(connection.ring.begin());
	}
}

} // namespace trillek::netcode
