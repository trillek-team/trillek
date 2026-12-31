#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <flecs.h>

#include "netcode/messages.hpp"
#include "netcode/transport.hpp"

namespace trillek::netcode {

// How a Client asks to join.
struct JoinRequest {
	// Empty asks the Server to assign one, as offline play does.
	std::string username;
	// What the transport connects to. The Integrated Server's pair ignores it.
	std::string address;
	// The build's own, unless a test wants to be refused.
	std::uint32_t protocolVersion{kProtocolVersion};
};

// Starts `world`'s per-connection state over: empties ReplicatedEntities, ReceivedReplication, SnapshotHistory,
// OutgoingCommands, the PlaybackClock and the last Focus Command sent, and removes Welcome, ConnectionLost and every
// OwnAvatarStateTaken. It leaves the entities a connection replicated; EndSession destroys those.
void ResetConnectionState(flecs::world& world);

// Where a Client stands with its Server.
enum class JoinState : std::uint8_t {
	// Connecting, or connected and waiting for the Server's answer to Hello.
	Joining,
	// Welcomed: the world's Welcome singleton says as whom, and Replication flows.
	Joined,
	// The Server answered Reject. Reason() and the world's ConnectionLost say why.
	Rejected,
	// The connection couldn't be made, or was lost. Reason() and the world's ConnectionLost say why.
	Disconnected,
};

// A Client's connection to its Server, whichever kind: the Integrated Server through its pair, or one across a
// network. It connects on the transport it is given, says Hello, and from then on hands the Client's world what the
// Server sends, and sends the Server the world's Commands. The world needs NetcodeClientModule imported and must
// outlive this. Destroying it leaves the Server.
//
// Constructing it starts what is numbered or received per connection over (ResetConnectionState), so state a
// Session left behind never leaks into the next.
//
// Single-threaded: call Poll() once per Frame before the world's Frame runs, and Flush() once after it, from the
// thread that owns the world.
class ServerConnection {
public:
	ServerConnection(flecs::world& world, std::unique_ptr<Transport> transport, JoinRequest request);
	~ServerConnection();

	ServerConnection(const ServerConnection&) = delete;
	ServerConnection& operator=(const ServerConnection&) = delete;

	// Polls the transport. The handshake is answered at once: Welcome sets the world's Welcome singleton. Replication
	// messages are only buffered, in the world's ReceivedReplication, for the next Tick to apply; anything arriving
	// before Welcome is dropped. Offline (the world's SessionPlayMode), it also queues Pause when the world has paused
	// (scene::Paused) since the last Poll and Resume when it has resumed, so the Integrated Server stops and starts with
	// it. Hosting and Connecting it sends neither (ADR 0010), and neither does a world with no SessionPlayMode.
	void Poll();

	// Sends what the Frame queued in OutgoingCommands, once joined. Action Commands go on the reliable lane. Then one
	// unreliable message carries the newest CommandConfig::redundancy Input Commands the Server hasn't said it
	// applied, or as many of them as the transport's largest unreliable message holds, and the acknowledgement.
	void Flush();

	[[nodiscard]] JoinState State() const { return state; }

	// Why the Client was rejected or disconnected; empty otherwise.
	[[nodiscard]] const std::string& Reason() const { return reason; }

	// The Client's own Avatar, or a null entity until its spawn has been applied.
	[[nodiscard]] flecs::entity OwnAvatar() const;

private:
	void Handle(const Message& message);
	// Ends the join: the Client is rejected or disconnected, for `why`, which the world's ConnectionLost says.
	void Lose(JoinState lost, std::string why);
	void QueuePauseChange();

	flecs::world& world;
	std::unique_ptr<Transport> transport;
	JoinRequest request;
	ConnectionId connection{};
	JoinState state = JoinState::Joining;
	std::string reason;
	// Whether the last Pause or Resume sent was Pause.
	bool pauseSent = false;
};

} // namespace trillek::netcode
