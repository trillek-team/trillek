#include "netcode/client/server_connection.hpp"

#include <utility>
#include <variant>

#include "computers/client/focus_module.hpp"
#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/client/own_avatar_state.hpp"
#include "netcode/client/playback_clock.hpp"
#include "netcode/commands.hpp"
#include "netcode/encoding.hpp"

namespace trillek::netcode {

void ResetConnectionState(flecs::world& world) {
	// Numbering and what was received start over with each connection.
	world.set<ReplicatedEntities>({});
	world.set<ReceivedReplication>({});
	world.set<SnapshotHistory>({});
	world.set<OutgoingCommands>({});
	if (world.has<PlaybackClock>()) {
		world.set<PlaybackClock>({});
	}
	// So the new Server's first answer to a Focus Command is never held against one sent to the last.
	if (world.has<computers::LastFocusCommand>()) {
		world.set<computers::LastFocusCommand>({});
	}
	world.remove<Welcome>();
	world.remove<ConnectionLost>();
	world.remove_all<OwnAvatarStateTaken>();
}

ServerConnection::ServerConnection(flecs::world& world, std::unique_ptr<Transport> transport, JoinRequest request) :
		world(world), transport(std::move(transport)), request(std::move(request)) {
	ResetConnectionState(world);
	// The apply side can only write what this world replicates, so it learns the set once every Module is in.
	auto& components = world.get_mut<ReplicatedEntities>().components;
	for (const flecs::id_t mode : {world.component<Snapshot>().id(), world.component<Stream>().id()}) {
		for (const auto& [id, name] : FindReplicatedComponents(world, mode)) {
			components[name] = id;
		}
	}

	const auto connected = this->transport->Connect(this->request.address);
	if (!connected) {
		engine::ecs::Log(world).error("[Netcode] Can't connect to the Server: {}", connected.error());
		Lose(JoinState::Disconnected, connected.error());
		return;
	}
	connection = *connected;
}

ServerConnection::~ServerConnection() {
	if (state == JoinState::Joining || state == JoinState::Joined) {
		transport->Disconnect(connection, "the Client left");
	}
}

void ServerConnection::Poll() {
	QueuePauseChange();
	for (const auto& event : transport->Poll()) {
		if (std::holds_alternative<Connected>(event)) {
			transport->Send(
				connection,
				Lane::Reliable,
				EncodeMessage(Hello{.username = request.username, .protocolVersion = request.protocolVersion})
			);
		}
		else if (const auto* disconnected = std::get_if<Disconnected>(&event)) {
			// A Reject already said why; the close that follows it adds nothing.
			if (state != JoinState::Rejected) {
				engine::ecs::Log(world).warn("[Netcode] Disconnected: {}", disconnected->reason);
				Lose(JoinState::Disconnected, disconnected->reason);
			}
		}
		else if (const auto* received = std::get_if<Received>(&event)) {
			const auto message = DecodeMessage(received->payload);
			if (!message) {
				engine::ecs::Log(world).warn("[Netcode] Dropping a message: {}", message.error());
				continue;
			}
			Handle(*message);
		}
	}
}

void ServerConnection::QueuePauseChange() {
	// Online the Pause menu pauses only the Player's own input (ADR 0010), so Hosting and Connecting never send either.
	const auto* playMode = world.try_get<SessionPlayMode>();
	if (playMode == nullptr || playMode->mode != PlayMode::Offline) {
		return;
	}
	const bool paused = world.has<engine::scene::Paused>();
	if (state != JoinState::Joined || paused == pauseSent) {
		return;
	}
	// Before the Frame, the Tick counter is the number of the first Tick the change affects: the first not run, or the
	// first run again.
	const std::uint64_t tick = world.get<engine::fixed_step::FixedStepState>().tick;
	if (paused) {
		QueueActionCommand(world, tick, Pause{});
	}
	else {
		QueueActionCommand(world, tick, Resume{});
	}
	pauseSent = paused;
}

flecs::entity ServerConnection::OwnAvatar() const {
	flecs::entity avatar;
	world.query_builder().with<movement::OwnAvatar>().build().each([&](const flecs::entity entity) {
		avatar = entity;
	});
	return avatar;
}

void ServerConnection::Handle(const Message& message) {
	if (const auto* welcome = std::get_if<Welcome>(&message)) {
		if (state == JoinState::Joining) {
			state = JoinState::Joined;
			world.set<Welcome>(*welcome);
			engine::ecs::Log(world).info(
				"[Netcode] Joined as {} (Avatar {}, Server Tick {})",
				welcome->username,
				welcome->avatar.value,
				welcome->serverTick
			);
		}
		return;
	}
	if (const auto* reject = std::get_if<Reject>(&message)) {
		engine::ecs::Log(world).warn("[Netcode] Rejected: {}", reject->reason);
		Lose(JoinState::Rejected, reject->reason);
		return;
	}
	if (std::holds_alternative<Hello>(message) || state != JoinState::Joined) {
		return;
	}
	world.get_mut<ReceivedReplication>().pending.push_back(message);
}

void ServerConnection::Lose(const JoinState lost, std::string why) {
	state = lost;
	reason = std::move(why);
	world.set<ConnectionLost>({reason});
}

void ServerConnection::Flush() {
	if (state != JoinState::Joined) {
		return;
	}
	auto& outgoing = world.get_mut<OutgoingCommands>();
	const auto& history = world.get<SnapshotHistory>();

	for (const auto& action : std::exchange(outgoing.actions, {})) {
		transport->Send(connection, Lane::Reliable, EncodeMessage(ActionCommand{action}));
	}

	if (history.lastInputCommand) {
		std::erase_if(outgoing.inputs, [&](const StampedCommand& command) {
			return command.tick <= *history.lastInputCommand;
		});
	}
	// Older ones would be dropped by the Server's queue anyway.
	const std::size_t redundancy = world.get<CommandConfig>().redundancy;
	while (outgoing.inputs.size() > redundancy) {
		outgoing.inputs.pop_front();
	}
	InputCommands message{
		.acknowledged = history.newestServerTick,
		.commands = {outgoing.inputs.begin(), outgoing.inputs.end()},
	};
	auto payload = EncodeMessage(message);
	// The oldest go first: the Server has most likely had them already.
	while (payload.size() > transport->LargestUnreliableMessage() && message.commands.size() > 1) {
		message.commands.erase(message.commands.begin());
		payload = EncodeMessage(message);
	}
	transport->Send(connection, Lane::Unreliable, payload);
}

} // namespace trillek::netcode
