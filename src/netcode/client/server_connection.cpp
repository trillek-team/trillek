#include "netcode/client/server_connection.hpp"

#include <utility>
#include <variant>

#include "engine/engine.hpp"
#include "movement/client/avatar_input_module.hpp"
#include "netcode/client/netcode_client_module.hpp"
#include "netcode/encoding.hpp"

namespace trillek::netcode {

namespace {

// Snapshot updates a newer one has made stale, so a Client that runs no Tick for a while holds only the newest send.
void DropOlderSnapshots(std::vector<Message>& pending, const std::uint64_t serverTick) {
	std::erase_if(pending, [serverTick](const Message& message) {
		const auto* update = std::get_if<SnapshotUpdate>(&message);
		return update != nullptr && update->serverTick < serverTick;
	});
}

} // namespace

ServerConnection::ServerConnection(flecs::world& world, std::unique_ptr<Transport> transport, JoinRequest request) :
		world(world), transport(std::move(transport)), request(std::move(request)) {
	// The apply side can only write what this world replicates, so it learns the set once every Module is in.
	auto& components = world.get_mut<ReplicatedEntities>().components;
	for (const auto& [id, name] : FindReplicatedComponents<Snapshot>(world)) {
		components[name] = id;
	}

	const auto connected = this->transport->Connect(this->request.address);
	if (!connected) {
		state = JoinState::Disconnected;
		reason = connected.error();
		engine::ecs::WorldLog(world).error("[Netcode] Can't connect to the Server: {}", reason);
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
				state = JoinState::Disconnected;
				reason = disconnected->reason;
				engine::ecs::WorldLog(world).warn("[Netcode] Disconnected: {}", reason);
			}
		}
		else if (const auto* received = std::get_if<Received>(&event)) {
			const auto message = DecodeMessage(received->payload);
			if (!message) {
				engine::ecs::WorldLog(world).warn("[Netcode] Dropping a message: {}", message.error());
				continue;
			}
			Handle(*message);
		}
	}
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
			engine::ecs::WorldLog(world).info(
				"[Netcode] Joined as {} (Avatar {}, Server Tick {})",
				welcome->username,
				welcome->avatar.value,
				welcome->serverTick
			);
		}
		return;
	}
	if (const auto* reject = std::get_if<Reject>(&message)) {
		state = JoinState::Rejected;
		reason = reject->reason;
		engine::ecs::WorldLog(world).warn("[Netcode] Rejected: {}", reason);
		return;
	}
	if (std::holds_alternative<Hello>(message) || state != JoinState::Joined) {
		return;
	}
	auto& pending = world.get_mut<ReceivedReplication>().pending;
	if (const auto* update = std::get_if<SnapshotUpdate>(&message)) {
		DropOlderSnapshots(pending, update->serverTick);
	}
	pending.push_back(message);
}

} // namespace trillek::netcode
