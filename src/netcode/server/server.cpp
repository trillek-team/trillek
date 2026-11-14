#include "netcode/server/server.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "avatar/avatar_module.hpp"
#include "computers/computer_module.hpp"
#include "computers/server/computer_server_module.hpp"
#include "engine/engine.hpp"
#include "hangar/hangar_scene.hpp"
#include "movement/movement_module.hpp"
#include "movement/server/movement_server_module.hpp"
#include "netcode/commands.hpp"
#include "netcode/encoding.hpp"

namespace trillek::netcode {

Server::Server(std::string assetDirectory, const std::optional<RestApi> restApi) :
		context_(
			std::make_unique<engine::EngineContext>(
				std::make_unique<engine::platform::HeadlessPlatform>(std::move(assetDirectory))
			)
		) {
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
	world.import<NetcodeServerModule>();
	world.import<movement::MovementServerModule>();
	if (const auto prefab = avatar::DefineAvatarPrefab(world); !prefab) {
		engine::ecs::WorldLog(world).error("[Server] {}", prefab.error());
	}

	// Activated outside any module constructor, so the scene root sits at the world's root as it does on the Client.
	world.component<hangar::HangarSceneTag>();
	engine::scene::RegisterScene<hangar::HangarSceneTag>(world, std::make_shared<hangar::HangarScene>());
	engine::scene::ActivateScene<hangar::HangarSceneTag>(world);
	engine::ecs::WorldLog(world).info("[Server] Hangar loaded");

	// After every Module that marks a Replicated Component, and with the level as it loaded.
	replication_ = std::make_unique<Replication>(world);
	replication_->BindLevel();
	spawner_ = std::make_unique<avatar::AvatarSpawner>(world);
}

Server::~Server() = default;

void Server::Step(const float dt) {
	for (const auto& transport : transports_) {
		for (const auto& event : transport->Poll()) {
			Handle(*transport, event);
		}
	}
	ApplyDueActions(World());
	engine::fixed_step::RunFrame(*context_->GetWorld(), dt);
	context_->GetDeferredTaskQueue().ProcessTasks();
	SendReplication();
}

void Server::AddTransport(std::unique_ptr<Transport> transport) { transports_.push_back(std::move(transport)); }

void Server::Open(const std::uint16_t port) {
	engine::ecs::WorldLog(*context_->GetWorld())
		.warn("[Server] Opening to outside connections isn't built yet; UDP port {} stays closed", port);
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
		engine::ecs::WorldLog(World()).warn("[Server] Dropping a message: {}", message.error());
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
	engine::ecs::WorldLog(World()).debug("[Server] Dropping a message the Server doesn't take from a Client");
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
			engine::ecs::WorldLog(World()).warn("[Server] Dropping '{}': not an Input Command", command.command);
			continue;
		}
		commands->queue.ReceiveInput(command);
	}
}

void Server::ReceiveAction(const Connection& connection, const ActionCommand& message) {
	PlayerCommands* commands = QueueOf(connection);
	const CommandType* type = FindCommand(World(), message.command.command);
	if (commands == nullptr || type == nullptr || type->kind != CommandKind::Action) {
		engine::ecs::WorldLog(World()).warn("[Server] Dropping '{}': not an Action Command", message.command.command);
		return;
	}
	commands->queue.ReceiveAction(message.command);
}

PlayerCommands* Server::QueueOf(const Connection& connection) const {
	const flecs::entity avatar = replication_->Find(connection.avatar);
	return avatar ? avatar.try_get_mut<PlayerCommands>() : nullptr;
}

void Server::Join(const ConnectionId id, Connection& connection, const Hello& hello) {
	if (hello.protocolVersion != kProtocolVersion) {
		Refuse(
			id,
			connection,
			std::format(
				"protocol version mismatch: the Server speaks version {} and the Client version {}, so one of them "
				"needs updating",
				kProtocolVersion,
				hello.protocolVersion
			)
		);
		return;
	}
	const auto avatar = spawner_->Spawn();
	if (!avatar) {
		Refuse(id, connection, avatar.error());
		return;
	}
	flecs::world& world = World();
	connection.username = hello.username.empty() ? GuestName() : hello.username;
	connection.avatar = replication_->Spawn(*avatar, avatar::kAvatarPrefab);
	connection.welcomed = true;
	avatar->set<PlayerCommands>({CommandQueue(world.get<CommandConfig>().queueCapacity)});
	engine::ecs::WorldLog(world).info(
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
	// The Clients already playing learn of the new Avatar.
	const auto spawn = EncodeMessage(replication_->SpawnMessage(connection.avatar));
	for (const auto& [otherId, other] : connections_) {
		if (otherId != id && other.welcomed) {
			other.transport->Send(otherId, Lane::Reliable, spawn);
		}
	}
}

void Server::Refuse(const ConnectionId id, Connection& connection, const std::string& reason) {
	engine::ecs::WorldLog(World()).info("[Server] Rejected a Client: {}", reason);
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
		engine::ecs::WorldLog(World()).info("[Server] {} left", connection->second.username);
		if (const flecs::entity avatar = replication_->Find(connection->second.avatar)) {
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
			return entry.second.welcomed && entry.second.username == name;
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
	for (auto& [id, connection] : connections_) {
		if (connection.welcomed) {
			SendSnapshot(id, connection, tick, current);
		}
	}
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
